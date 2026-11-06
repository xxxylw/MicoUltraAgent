#include "micoultra/display_client.hpp"

#include <boost/asio.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket.hpp>
#include <boost/uuid/random_generator.hpp>
#include <boost/uuid/uuid_io.hpp>
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace flexiv::micoultra {
namespace {
namespace beast = boost::beast;
namespace websocket = beast::websocket;
namespace http = beast::http;
using tcp = boost::asio::ip::tcp;
using Json = nlohmann::json;
const std::vector<std::string> states{"idle", "listening", "thinking", "speaking", "working", "error"};
}

struct DisplayClient::Impl : std::enable_shared_from_this<Impl> {
    struct Session : std::enable_shared_from_this<Session> {
        websocket::stream<beast::tcp_stream> socket;
        beast::flat_buffer buffer{8192};
        http::request_parser<http::empty_body> request;
        std::weak_ptr<Impl> owner;
        std::shared_ptr<std::string> pending, writing;
        std::uint64_t sent = 0, acknowledged = 0;
        std::chrono::steady_clock::time_point last_ack = std::chrono::steady_clock::now();
        bool ready = false, closed = false;
        Session(tcp::socket connection, std::shared_ptr<Impl> server)
            : socket(std::move(connection)), owner(server) {
            request.header_limit(4096); request.body_limit(0);
        }
        void Close() {
            if (closed) return;
            if (ready) {
                if (const auto server = owner.lock()) server->sink("display.disconnected", {{"last_applied_sequence", acknowledged}});
            }
            closed = true; ready = false; pending.reset();
            boost::system::error_code ignored;
            beast::get_lowest_layer(socket).socket().cancel(ignored);
            beast::get_lowest_layer(socket).socket().close(ignored);
        }
        void Start() {
            beast::get_lowest_layer(socket).expires_after(std::chrono::seconds(3));
            http::async_read(socket.next_layer(), buffer, request,
                [self = shared_from_this()](beast::error_code ec, std::size_t) {
                    const auto server = self->owner.lock();
                    if (ec || !server || server->stopped || self->closed) { self->Close(); return; }
                    const auto& req = self->request.get();
                    const std::string target(req.target());
                    const auto expected = std::string("/presentation") +
                        (server->config.display_token.empty() ? "" : "?token=" + server->config.display_token);
                    if (target != expected || req.method() != http::verb::get || !websocket::is_upgrade(req)) {
                        self->Close(); return;
                    }
                    beast::get_lowest_layer(self->socket).expires_never();
                    auto timeout = websocket::stream_base::timeout::suggested(beast::role_type::server);
                    timeout.idle_timeout = std::chrono::seconds(8); timeout.keep_alive_pings = true;
                    self->socket.set_option(timeout);
                    self->socket.read_message_max(2048);
                    self->socket.async_accept(req, [self](beast::error_code error) {
                        const auto live = self->owner.lock();
                        if (error || !live || live->stopped || self->closed) { self->Close(); return; }
                        self->ready = true;
                        live->sink("display.connected", Json::object());
                        self->Send(live->snapshot);
                        self->Read();
                    });
                });
        }
        void Read() {
            socket.async_read(buffer, [self = shared_from_this()](beast::error_code ec, std::size_t) {
                const auto server = self->owner.lock();
                if (ec || !server || server->stopped || self->closed) { self->Close(); return; }
                auto ack = Json::parse(beast::buffers_to_string(self->buffer.data()), nullptr, false);
                self->buffer.consume(self->buffer.size());
                if (!self->socket.got_text() || !ack.is_object() ||
                    ack.value("type", Json{}) != "presentation.applied" || ack.value("version", Json{}) != 1 ||
                    ack.value("runtime_epoch", Json{}) != server->epoch ||
                    ack.value("theme", Json{}) != "mico-face-v1" || !ack.contains("sequence") ||
                    !ack["sequence"].is_number_unsigned()) { self->Close(); return; }
                const auto sequence = ack["sequence"].get<std::uint64_t>();
                if (sequence <= self->acknowledged || sequence > self->sent) { self->Close(); return; }
                self->acknowledged = sequence;
                self->last_ack = std::chrono::steady_clock::now();
                server->sink("display.applied", {{"sequence", sequence}, {"runtime_epoch", server->epoch}});
                self->Read();
            });
        }
        void Send(const Json& value) {
            if (!ready || closed) return;
            pending = std::make_shared<std::string>(value.dump());
            if (!writing) Write();
        }
        void Write() {
            if (closed || !pending) return;
            writing = std::move(pending);
            sent = Json::parse(*writing).at("sequence").get<std::uint64_t>();
            socket.text(true);
            socket.async_write(boost::asio::buffer(*writing),
                [self = shared_from_this()](beast::error_code ec, std::size_t) {
                    self->writing.reset();
                    if (ec || self->closed) { self->Close(); return; }
                    self->Write();
                });
        }
    };
    Config config;
    Sink sink;
    tcp::acceptor acceptor;
    boost::asio::steady_timer heartbeat;
    std::vector<std::shared_ptr<Session>> sessions;
    Presentation current;
    Json snapshot;
    std::string epoch = boost::uuids::to_string(boost::uuids::random_generator()());
    std::uint64_t sequence = 0;
    bool started = false, stopped = false;
    Impl(boost::asio::io_context& io, const Config& cfg, Sink handler)
        : config(cfg), sink(std::move(handler)), acceptor(io), heartbeat(io) {}
    void Broadcast() {
        if (++sequence > 9007199254740991ULL) throw std::overflow_error("display sequence exhausted");
        snapshot = {{"type", "presentation.set"}, {"version", 1}, {"runtime_epoch", epoch},
            {"sequence", sequence}, {"turn_id", current.turn_id}, {"state", current.state},
            {"reason", current.reason}, {"ttl_ms", 4000}, {"theme", "mico-face-v1"}, {"gaze", current.gaze ? Json{{"x", current.gaze->x}, {"y", current.gaze->y}} : Json(nullptr)}};
        sessions.erase(std::remove_if(sessions.begin(), sessions.end(),
            [](const auto& session) { return session->closed; }), sessions.end());
        for (const auto& session : sessions) {
            if (session->ready && std::chrono::steady_clock::now() - session->last_ack > std::chrono::seconds(8)) session->Close();
            else session->Send(snapshot);
        }
    }
    void Accept() {
        acceptor.async_accept([self = shared_from_this()](beast::error_code ec, tcp::socket connection) {
            if (self->stopped) return;
            self->sessions.erase(std::remove_if(self->sessions.begin(), self->sessions.end(),
                [](const auto& s) { return s->closed; }), self->sessions.end());
            if (!ec && self->sessions.size() < 4) {
                auto session = std::make_shared<Session>(std::move(connection), self);
                self->sessions.push_back(session); session->Start();
            }
            if (ec && ec != boost::asio::error::operation_aborted) {
                self->sink("display.accept_failed", {{"error", ec.message()}});
                self->Stop(); return;
            }
            if (!self->stopped) self->Accept();
        });
    }
    void Tick() {
        heartbeat.expires_after(std::chrono::seconds(1));
        heartbeat.async_wait([self = shared_from_this()](beast::error_code ec) {
            if (ec || self->stopped) return;
            self->Broadcast(); self->Tick();
        });
    }
    void Start() {
        if (started || stopped) return;
        const tcp::endpoint endpoint(boost::asio::ip::make_address(config.display_bind), config.display_port);
        acceptor.open(endpoint.protocol());
        acceptor.set_option(tcp::acceptor::reuse_address(true));
        acceptor.bind(endpoint); acceptor.listen(4);
        started = true; Broadcast(); Accept(); Tick();
        sink("display.listening", {{"bind", config.display_bind}, {"port", config.display_port}});
    }
    void Stop() {
        if (stopped) return;
        stopped = true;
        heartbeat.cancel();
        boost::system::error_code ignored;
        acceptor.cancel(ignored); acceptor.close(ignored);
        for (const auto& session : sessions) session->Close();
        sessions.clear();
    }
};
DisplayClient::DisplayClient(boost::asio::io_context& io, const Config& config, Sink sink)
    : impl_(std::make_shared<Impl>(io, config, std::move(sink))) {}
DisplayClient::~DisplayClient() { impl_->Stop(); }
void DisplayClient::Start() { impl_->Start(); }
void DisplayClient::Stop() { impl_->Stop(); }
void DisplayClient::Publish(Presentation value) {
    if (impl_->stopped) return;
    if (std::find(states.begin(), states.end(), value.state) == states.end() ||
        value.reason.size() > 128 || value.turn_id.size() > 64)
        throw std::invalid_argument("invalid presentation");
    if (value.gaze && (!std::isfinite(value.gaze->x) || !std::isfinite(value.gaze->y) ||
        std::abs(value.gaze->x) > 1 || std::abs(value.gaze->y) > 1))
        throw std::invalid_argument("invalid presentation gaze");
    const bool changed = impl_->current.gaze != value.gaze || impl_->current.state != value.state || impl_->current.reason != value.reason ||
        impl_->current.turn_id != value.turn_id;
    impl_->current = std::move(value);
    if (impl_->started && changed) impl_->Broadcast();
}
}  // namespace flexiv::micoultra
