#include "micoultra/config.hpp"

#include <algorithm>
#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string_view>

#include <boost/asio/ip/address.hpp>

namespace flexiv::micoultra {
namespace {

int integer(std::string_view value, std::string_view field, int min, int max) {
    int result{};
    auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), result);
    if (error != std::errc{} || end != value.data() + value.size() ||
        result < min || result > max) {
        throw std::invalid_argument(std::string(field) + " must be an integer in [" +
                                    std::to_string(min) + ", " + std::to_string(max) + "]");
    }
    return result;
}

void require_keys(const nlohmann::json& value, std::initializer_list<std::string_view> keys,
                  std::string_view name) {
    if (!value.is_object()) {
        throw std::invalid_argument(std::string(name) + " must be an object");
    }
    for (const auto& [key, unused] : value.items()) {
        (void)unused;
        if (std::find(keys.begin(), keys.end(), key) == keys.end()) {
            throw std::invalid_argument("unknown config field: " + std::string(name) + "." + key);
        }
    }
}

void read_config(const std::string& path, Config& config) {
    std::ifstream input(path);
    if (!input) {
        throw std::invalid_argument("cannot open config file");
    }
    nlohmann::json data;
    try {
        data = nlohmann::json::parse(input);
    } catch (const nlohmann::json::exception&) {
        throw std::invalid_argument("invalid JSON config");
    }
    // Reject unknown keys before reading each config section.
    require_keys(data, {"board", "timeouts", "logging"}, "config");
    try {
        if (data.contains("board")) {
            const auto& board = data.at("board");
            require_keys(board, {"host", "port"}, "board");
            if (board.contains("host")) config.board_host = board.at("host").get<std::string>();
            if (board.contains("port")) {
                config.board_port = static_cast<std::uint16_t>(
                    integer(board.at("port").dump(), "board.port", 1, 65535));
            }
        }
        if (data.contains("timeouts")) {
            const auto& timeouts = data.at("timeouts");
            require_keys(timeouts, {"connect_ms", "ack_ms"}, "timeouts");
            if (timeouts.contains("connect_ms")) {
                config.connect_timeout_ms = integer(timeouts.at("connect_ms").dump(),
                                                     "timeouts.connect_ms", 1, 60000);
            }
            if (timeouts.contains("ack_ms")) {
                config.ack_timeout_ms = integer(timeouts.at("ack_ms").dump(),
                                                 "timeouts.ack_ms", 1, 60000);
            }
        }
        if (data.contains("logging")) {
            const auto& logging = data.at("logging");
            require_keys(logging, {"level"}, "logging");
            if (logging.contains("level")) config.log_level = logging.at("level").get<std::string>();
        }
    } catch (const nlohmann::json::exception&) {
        // Do not echo config values, which may contain secrets.
        throw std::invalid_argument("invalid config value type");
    }
}

void validate(const Config& config) {
    boost::system::error_code error;
    const auto address = boost::asio::ip::make_address(config.board_host, error);
    if (error || address.is_unspecified() || address.is_multicast()) {
        throw std::invalid_argument("board.host must be a unicast IPv4 or IPv6 address");
    }
    const std::vector<std::string> levels{"trace", "debug", "info", "warn", "error", "critical", "off"};
    if (std::find(levels.begin(), levels.end(), config.log_level) == levels.end()) {
        throw std::invalid_argument("logging.level must be trace/debug/info/warn/error/critical/off");
    }
}

}  // namespace

Options parse_options(const std::vector<std::string>& arguments) {
    Options result;
    // Help works without a config file or hardware.
    if (std::find(arguments.begin(), arguments.end(), "--help") != arguments.end() ||
        std::find(arguments.begin(), arguments.end(), "-h") != arguments.end()) {
        result.help = true;
        return result;
    }
    // Save CLI overrides so option order does not affect precedence.
    std::optional<std::string> config_path;
    std::vector<std::pair<std::string, std::string>> overrides;
    for (std::size_t i = 0; i < arguments.size(); ++i) {
        const auto& key = arguments[i];
        if (key == "--check-config") {
            result.check_config = true;
            continue;
        }
        if (key != "--config" && key != "--host" && key != "--port" &&
            key != "--connect-timeout-ms" && key != "--ack-timeout-ms" &&
            key != "--log-level" && key != "--run-for-ms") {
            throw std::invalid_argument("unknown option (see --help)");
        }
        if (++i == arguments.size()) {
            throw std::invalid_argument("missing value for " + key);
        }
        if (key == "--config") {
            if (config_path) throw std::invalid_argument("--config may be specified once");
            config_path = arguments[i];
        } else {
            overrides.emplace_back(key, arguments[i]);
        }
    }
    // Apply file values first, then CLI overrides.
    if (config_path) read_config(*config_path, result.config);
    for (const auto& [key, value] : overrides) {
        if (key == "--host") result.config.board_host = value;
        else if (key == "--port") {
            result.config.board_port = static_cast<std::uint16_t>(integer(value, key, 1, 65535));
        } else if (key == "--connect-timeout-ms") {
            result.config.connect_timeout_ms = integer(value, key, 1, 60000);
        } else if (key == "--ack-timeout-ms") {
            result.config.ack_timeout_ms = integer(value, key, 1, 60000);
        } else if (key == "--log-level") result.config.log_level = value;
        else if (key == "--run-for-ms") result.run_for_ms = integer(value, key, 1, 86400000);
    }
    validate(result.config);
    return result;
}

nlohmann::json describe(const Config& config) {
    return {{"board", {{"host", config.board_host}, {"port", config.board_port}}},
            {"timeouts", {{"connect_ms", config.connect_timeout_ms}, {"ack_ms", config.ack_timeout_ms}}},
            {"logging", {{"level", config.log_level}}}};
}

std::string usage() {
    return R"(MICOUltraAgent 0.1.0 — stage 1 runtime (no board connection yet)
Usage: micoultra-agent [options]
  --help, -h                 Show help
  --config PATH              Explicit JSON file (defaults otherwise)
  --host ADDRESS             Board IPv4/IPv6 address (default 10.42.0.50)
  --port N                   Board port (default 19199)
  --connect-timeout-ms N      Connect timeout, 1..60000 (default 3000)
  --ack-timeout-ms N          ACK timeout, 1..60000 (default 300)
  --log-level LEVEL          trace/debug/info/warn/error/critical/off
  --check-config             Validate and print effective config; exit
  --run-for-ms N             Stop after 1..86400000 ms; otherwise wait for signal
CLI overrides the config file regardless of option order.
SIGINT/SIGTERM trigger orderly shutdown. Logs are JSON Lines on stderr.
)";
}

}  // namespace flexiv::micoultra
