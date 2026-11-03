#include "micoultra/model_client.hpp"

#include <array>
#include <chrono>
#include <set>
#include <stdexcept>
#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>
#include <openssl/ssl.h>

namespace flexiv::micoultra {
namespace net = boost::asio;
namespace beast = boost::beast;
namespace http = beast::http;
using tcp = net::ip::tcp;
using Error = boost::system::error_code;

struct ModelClient::Request : std::enable_shared_from_this<Request> {
    tcp::resolver resolver;
    beast::ssl_stream<beast::tcp_stream> stream;
    net::steady_timer deadline;
    beast::flat_buffer input{65536};
    http::request<http::string_body> request;
    http::response_parser<http::buffer_body> response;
    std::array<char, 8192> bytes{};
    Handler handler;
    std::string host, port = "443", target, pending, data;
    bool stopped = false, finished = false, finish_seen = false;
    std::size_t total_text = 0, total_wire = 0;
    const std::chrono::steady_clock::time_point started_at = std::chrono::steady_clock::now();
    bool event_seen = false, reasoning_seen = false, content_seen = false, tool_seen = false;

    void Timing(const char* milestone) {
        handler("timing", nlohmann::json{{"milestone", milestone}, {"request_ms",
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - started_at).count()}}.dump());
    }
    nlohmann::json calls = nlohmann::json::array();
    bool tools_enabled = false, tool_finish = false;

    Request(net::io_context& io, net::ssl::context& tls, const Config& config,
            const nlohmann::json& messages, Handler callback, const nlohmann::json& tools, bool allow_tools)
        : resolver(io), stream(io, tls), deadline(io), handler(std::move(callback)) {
        auto url = config.llm_base_url.substr(8);
        const auto slash = url.find('/');
        auto authority = url.substr(0, slash);
        target = slash == std::string::npos ? "" : url.substr(slash);
        while (!target.empty() && target.back() == '/') target.pop_back();
        target += "/chat/completions";
        const auto colon = authority.find(':');
        host = authority.substr(0, colon);
        if (colon != std::string::npos) port = authority.substr(colon + 1);
        if (host.empty() || port.empty()) throw std::invalid_argument("invalid LLM endpoint");
        request = {http::verb::post, target, 11};
        request.set(http::field::host, authority);
        request.set(http::field::authorization, "Bearer " + config.llm_api_key);
        request.set(http::field::content_type, "application/json");
        request.set(http::field::accept, "text/event-stream");
        request.keep_alive(false);
        auto body = nlohmann::json{{"model", config.llm_model}, {"messages", messages},
            {"stream", true}, {"stream_options", {{"include_usage", true}}}};
        if (config.llm_enable_thinking.has_value()) body["enable_thinking"] = *config.llm_enable_thinking;
        tools_enabled = allow_tools && !tools.empty();
        if (!tools.empty()) body["tools"] = tools;
        body["tool_choice"] = tools_enabled ? "auto" : "none";
        request.body() = body.dump();
        request.prepare_payload();
        response.body_limit(2 * 1024 * 1024);
        response.header_limit(16384);
        stream.set_verify_mode(net::ssl::verify_peer);
        stream.set_verify_callback(net::ssl::host_name_verification(host));
        if (!SSL_set_tlsext_host_name(stream.native_handle(), host.c_str()))
            throw std::runtime_error("cannot set TLS hostname");
        deadline.expires_after(std::chrono::milliseconds(config.llm_timeout_ms));
    }

    void Close() {
        stopped = true;
        resolver.cancel();
        deadline.cancel();
        Error ignored;
        beast::get_lowest_layer(stream).socket().cancel(ignored);
        beast::get_lowest_layer(stream).socket().close(ignored);
    }

    void Fail(const std::string& reason) {
        if (stopped) return;
        Close();
        handler("error", reason);
    }

    void Start() {
        auto self = shared_from_this();
        deadline.async_wait([self](Error e) { if (!e) self->Fail("model_timeout"); });
        resolver.async_resolve(host, port, [self](Error e, tcp::resolver::results_type results) {
            if (self->stopped) return;
            if (e) { self->Fail("model_dns_failed"); return; }
            beast::get_lowest_layer(self->stream).async_connect(results, [self](Error error, const tcp::endpoint&) {
                if (self->stopped) return;
                if (error) { self->Fail("model_connect_failed"); return; }
                self->stream.async_handshake(net::ssl::stream_base::client, [self](Error handshake_error) {
                    if (self->stopped) return;
                    if (handshake_error) { self->Fail("model_tls_failed"); return; }
                    http::async_write(self->stream, self->request, [self](Error write_error, std::size_t) {
                        if (self->stopped) return;
                        if (write_error) { self->Fail("model_write_failed"); return; }
                        self->Header();
                    });
                });
            });
        });
    }

    void Header() {
        auto self = shared_from_this();
        http::async_read_header(stream, input, response, [self](Error e, std::size_t) {
            if (self->stopped) return;
            if (e) { self->Fail("model_header_failed"); return; }
            if (self->response.get().result_int() != 200) { self->Fail("model_http_" + std::to_string(self->response.get().result_int())); return; }
            self->Timing("headers");
            const auto content_type = self->response.get()[http::field::content_type];
            if (content_type.find("text/event-stream") == beast::string_view::npos) {
                self->Fail("model_expected_sse"); return;
            }
            self->Read();
        });
    }

    void Event() {
        if (data.empty()) return;
        if (data.back() == '\n') data.pop_back();
        if (data == "[DONE]") {
            if (!finish_seen) throw std::runtime_error("missing finish");
            if (tool_finish != !calls.empty()) throw std::runtime_error("tool finish mismatch");
            std::set<std::string> ids;
            for (const auto& call : calls) {
                const auto id = call.at("id").get<std::string>();
                if (id.empty() || id.size() > 256 || !ids.insert(id).second ||
                    call.at("function").at("name").get<std::string>().empty())
                    throw std::runtime_error("invalid tool identity");
            }
            finished = true;
            return;
        }
        const auto value = nlohmann::json::parse(data);
        data.clear();
        if (value.contains("error")) throw std::runtime_error("model error");
        const auto& choices = value.at("choices");
        if (!choices.is_array()) throw std::runtime_error("invalid choices");
        if (choices.empty()) return;
        if (choices.size() != 1 || choices[0].value("index", 0) != 0)
            throw std::runtime_error("unexpected choices");
        const auto& choice = choices[0];
        const auto& delta = choice.at("delta");
        if (!event_seen) { event_seen = true; Timing("first_event"); }
        if (!reasoning_seen && delta.contains("reasoning_content") && delta.at("reasoning_content").is_string() &&
            !delta.at("reasoning_content").get_ref<const std::string&>().empty()) {
            reasoning_seen = true; Timing("first_reasoning");
        }
        if (delta.contains("function_call")) throw std::runtime_error("legacy functions unsupported");
        if (delta.contains("tool_calls")) {
            if (!tools_enabled || finish_seen || !delta.at("tool_calls").is_array())
                throw std::runtime_error("unexpected tools");
            if (!delta.at("tool_calls").empty() && total_text != 0)
                throw std::runtime_error("mixed text and tools");
            for (const auto& fragment : delta.at("tool_calls")) {
                if (!fragment.at("index").is_number_integer()) throw std::runtime_error("invalid tool index");
                const auto index = fragment.at("index").get<int>();
                if (index < 0 || index >= 8) throw std::runtime_error("tool count limit");
                while (calls.size() <= static_cast<std::size_t>(index))
                    calls.push_back({{"id", ""}, {"type", "function"}, {"function", {{"name", ""}, {"arguments", ""}}}});
                if (!tool_seen) { tool_seen = true; Timing("first_tool_fragment"); }
                auto& call = calls.at(static_cast<std::size_t>(index));
                if (fragment.contains("type") && fragment.at("type") != "function") throw std::runtime_error("invalid tool type");
                if (fragment.contains("id")) call["id"] = call.at("id").get<std::string>() + fragment.at("id").get<std::string>();
                if (fragment.contains("function")) for (const auto* key : {"name", "arguments"}) {
                    const auto& function = fragment.at("function");
                    if (function.contains(key)) call["function"][key] = call.at("function").at(key).get<std::string>() + function.at(key).get<std::string>();
                }
                if (call.dump().size() > 8192) throw std::runtime_error("tool argument limit");
            }
        }
        if (delta.contains("content") && !delta.at("content").is_null()) {
            const auto text = delta.at("content").get<std::string>();
            if (finish_seen && !text.empty()) throw std::runtime_error("text after finish");
            if (!calls.empty() && !text.empty()) throw std::runtime_error("mixed text and tools");
            total_text += text.size();
            if (total_text > 32768) throw std::runtime_error("answer limit");
            if (!text.empty()) {
                if (!content_seen) { content_seen = true; Timing("first_content"); }
                handler("delta", text);
            }
        }
        if (choice.contains("finish_reason") && !choice.at("finish_reason").is_null()) {
            const auto reason = choice.at("finish_reason").get<std::string>();
            if (finish_seen || (reason != "stop" && reason != "tool_calls")) throw std::runtime_error("incomplete answer");
            tool_finish = reason == "tool_calls";
            finish_seen = true;
        }
    }

    void Feed(std::string_view chunk) {
        total_wire += chunk.size();
        if (total_wire > 2 * 1024 * 1024) throw std::runtime_error("stream limit");
        pending.append(chunk);
        std::size_t pos;
        while (!stopped && !finished && (pos = pending.find('\n')) != std::string::npos) {
            auto line = pending.substr(0, pos);
            pending.erase(0, pos + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) Event();
            else if (line.starts_with("data:")) {
                auto start = line.size() > 5 && line[5] == ' ' ? 6U : 5U;
                data += line.substr(start) + '\n';
            }
            if (data.size() > 65536) throw std::runtime_error("event limit");
        }
        if (pending.size() > 65536) throw std::runtime_error("line limit");
    }

    void Read() {
        response.get().body().data = bytes.data();
        response.get().body().size = bytes.size();
        auto self = shared_from_this();
        http::async_read_some(stream, input, response, [self](Error e, std::size_t) {
            if (self->stopped) return;
            try {
                self->Feed(std::string_view(self->bytes.data(), self->bytes.size() - self->response.get().body().size));
            } catch (const std::exception&) { self->Fail("model_invalid_stream"); return; }
            if (self->stopped) return;
            if (self->finished) { self->Close(); self->handler(self->tool_finish ? "tools" : "done", self->tool_finish ? self->calls.dump() : ""); return; }
            if (e && e != http::error::need_buffer) { self->Fail("model_stream_truncated"); return; }
            if (self->response.is_done()) { self->Fail("model_missing_done"); return; }
            self->Read();
        });
    }
};

ModelClient::ModelClient(net::io_context& io, const Config& config)
    : io_(io), config_(config), tls_(net::ssl::context::tls_client) {
    tls_.set_default_verify_paths();
    if (!config.llm_ca_file.empty()) tls_.load_verify_file(config.llm_ca_file);
}
ModelClient::~ModelClient() { Cancel(); }
void ModelClient::Cancel() { if (request_) request_->Close(); request_.reset(); }
void ModelClient::Generate(const nlohmann::json& messages, Handler handler, const nlohmann::json& tools, bool allow_tools) {
    Cancel();
    request_ = std::make_shared<Request>(io_, tls_, config_, messages, std::move(handler), tools, allow_tools);
    request_->Start();
}

}  // namespace flexiv::micoultra
