#include "weather.hpp"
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
namespace {
std::string Encode(const std::string& value) {
    static constexpr char hex[] = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : value) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') out += static_cast<char>(c);
        else { out += '%'; out += hex[c >> 4]; out += hex[c & 15]; }
    }
    return out;
}
nlohmann::json Select(const nlohmann::json& value, std::initializer_list<const char*> keys) {
    auto out = nlohmann::json::object();
    for (auto key : keys) out[key] = value.at(key);
    return out;
}
struct Request : std::enable_shared_from_this<Request> {
    net::ssl::context tls{net::ssl::context::tls_client};
    tcp::resolver resolver;
    beast::ssl_stream<beast::tcp_stream> stream;
    net::steady_timer deadline, cancellation;
    beast::flat_buffer buffer{16384};
    http::request<http::empty_body> request;
    http::response_parser<http::string_body> response;
    std::function<bool()> current;
    ToolCompletion complete;
    bool done = false, forecast;
    Request(net::io_context& io, const Config& config, const nlohmann::json& args,
            std::function<bool()> valid, ToolCompletion callback)
        : resolver(io), stream(io, tls), deadline(io), cancellation(io), current(std::move(valid)),
          complete(std::move(callback)), forecast(args.at("mode") == "forecast") {
        tls.set_default_verify_paths();
        stream.set_verify_mode(net::ssl::verify_peer);
        stream.set_verify_callback(net::ssl::host_name_verification("api.weatherapi.com"));
        if (!SSL_set_tlsext_host_name(stream.native_handle(), "api.weatherapi.com")) throw std::runtime_error("weather TLS setup failed");
        std::string target = std::string("/v1/") + (forecast ? "forecast.json" : "current.json") + "?key=" + Encode(config.weather_api_key)
            + "&q=" + Encode(args.at("location").get<std::string>()) + "&lang=zh&aqi=no&alerts=no";
        if (forecast) target += "&days=" + std::to_string(args.value("days", 3));
        request = {http::verb::get, target, 11};
        request.set(http::field::host, "api.weatherapi.com");
        request.set(http::field::accept, "application/json");
        request.keep_alive(false);
        response.body_limit(512 * 1024);
        response.header_limit(16384);
        deadline.expires_after(std::chrono::milliseconds(config.weather_timeout_ms));
    }
    void Finish(ToolResult result) {
        if (done) return;
        done = true;
        resolver.cancel(); deadline.cancel(); cancellation.cancel();
        Error ignored;
        beast::get_lowest_layer(stream).socket().cancel(ignored);
        beast::get_lowest_layer(stream).socket().close(ignored);
        complete(std::move(result));
    }
    void Fail(const std::string& reason) { Finish({{{"ok", false}, {"error", reason}}, {}}); }
    void CheckCancellation() {
        auto self = shared_from_this();
        cancellation.expires_after(std::chrono::milliseconds(100));
        cancellation.async_wait([self](Error e) {
            if (e || self->done) return;
            if (self->current && !self->current()) self->Fail("tool_cancelled");
            else self->CheckCancellation();
        });
    }
    void Start() {
        auto self = shared_from_this();
        if (current && !current()) { Fail("tool_cancelled"); return; }
        CheckCancellation();
        deadline.async_wait([self](Error e) { if (!e) self->Fail("weather_timeout"); });
        resolver.async_resolve("api.weatherapi.com", "443", [self](Error e, tcp::resolver::results_type endpoints) {
            if (self->done) return;
            if (e) { self->Fail("weather_dns_failed"); return; }
            beast::get_lowest_layer(self->stream).async_connect(endpoints, [self](Error ec, const tcp::endpoint&) {
                if (self->done) return;
                if (ec) { self->Fail("weather_connect_failed"); return; }
                self->stream.async_handshake(net::ssl::stream_base::client, [self](Error err) {
                    if (self->done) return;
                    if (err) { self->Fail("weather_tls_failed"); return; }
                    http::async_write(self->stream, self->request, [self](Error error, std::size_t) {
                        if (self->done) return;
                        if (error) { self->Fail("weather_write_failed"); return; }
                        http::async_read(self->stream, self->buffer, self->response, [self](Error read_error, std::size_t) {
                            if (self->done) return;
                            if (read_error) { self->Fail("weather_read_failed"); return; }
                            self->Result();
                        });
                    });
                });
            });
        });
    }
    void Result() {
        try {
            auto body = nlohmann::json::parse(response.get().body());
            if (body.contains("error")) {
                const int code = body.at("error").at("code").get<int>();
                Fail(code == 1006 ? "weather_location_not_found" : code == 2006 || code == 1002 ? "weather_auth_failed" :
                     code == 2007 ? "weather_quota_exceeded" : code == 2009 ? "weather_plan_unavailable" : "weather_provider_error");
                return;
            }
            if (response.get().result_int() != 200) { Fail("weather_http_" + std::to_string(response.get().result_int())); return; }
            auto facts = WeatherFacts(body, forecast);
            if (facts.dump().size() > 7000) { Fail("weather_response_limit"); return; }
            Finish({{{"ok", true}, {"data", std::move(facts)}}, {}});
        } catch (const std::exception&) { Fail("weather_invalid_response"); }
    }
};
}
nlohmann::json WeatherFacts(const nlohmann::json& body, bool forecast) {
    auto out = nlohmann::json{{"provider", "WeatherAPI.com"},
        {"location", Select(body.at("location"), {"name", "region", "country", "lat", "lon", "tz_id", "localtime"})},
        {"current", Select(body.at("current"), {"last_updated", "temp_c", "feelslike_c", "humidity", "wind_kph", "wind_dir", "precip_mm", "uv"})}};
    out["current"]["condition"] = body.at("current").at("condition").at("text");
    if (forecast) {
        out["forecast"] = nlohmann::json::array();
        const auto& days = body.at("forecast").at("forecastday");
        if (!days.is_array() || days.empty() || days.size() > 3) throw std::runtime_error("invalid forecast");
        for (const auto& item : days) {
            auto day = Select(item.at("day"), {"maxtemp_c", "mintemp_c", "maxwind_kph", "totalprecip_mm", "daily_chance_of_rain"});
            day["date"] = item.at("date");
            day["condition"] = item.at("day").at("condition").at("text");
            out["forecast"].push_back(std::move(day));
        }
    }
    return out;
}
void QueryWeather(net::io_context& io, const Config& config, const nlohmann::json& args,
                  std::function<bool()> current, ToolCompletion complete) {
    try { std::make_shared<Request>(io, config, args, std::move(current), complete)->Start(); }
    catch (const std::exception&) { complete({{{"ok", false}, {"error", "weather_setup_failed"}}, {}}); }
}
}
