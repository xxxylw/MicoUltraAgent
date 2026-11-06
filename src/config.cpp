#include "micoultra/config.hpp"
#include "micoultra/tools.hpp"
#include <set>

#include <algorithm>
#include <charconv>
#include <fstream>
#include <filesystem>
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
    require_keys(data, {"board", "video", "timeouts", "logging", "asr", "tts", "agent", "llm", "context", "tools", "vision", "robot", "weather", "knowledge", "display"}, "config");
    try {
        if (data.contains("display")) {
            const auto& value = data.at("display");
            require_keys(value, {"enabled", "bind", "port", "token"}, "display");
            if (value.contains("enabled")) config.display_enabled = value.at("enabled").get<bool>();
            if (value.contains("bind")) config.display_bind = value.at("bind").get<std::string>();
            if (value.contains("port")) config.display_port = static_cast<std::uint16_t>(integer(value.at("port").dump(), "display.port", 1, 65535));
            if (value.contains("token")) config.display_token = value.at("token").get<std::string>();
        }
        if (data.contains("knowledge")) {
            const auto& value = data.at("knowledge");
            require_keys(value, {"directory"}, "knowledge");
            if (value.contains("directory")) config.knowledge_directory = value.at("directory").get<std::string>();
        }
        if (data.contains("weather")) {
            const auto& value = data.at("weather");
            require_keys(value, {"api_key", "timeout_ms"}, "weather");
            if (value.contains("api_key")) config.weather_api_key = value.at("api_key").get<std::string>();
            if (value.contains("timeout_ms")) config.weather_timeout_ms = integer(value.at("timeout_ms").dump(), "weather.timeout_ms", 1000, 30000);
        }
        if (data.contains("robot")) {
            const auto& value = data.at("robot");
            require_keys(value, {"mode", "rdk_sn", "amr_host", "amr_map", "plans", "stations", "poll_ms", "stale_ms", "task_timeout_ms", "confirmation_ms"}, "robot");
            if (value.contains("mode")) config.robot_mode = value.at("mode").get<std::string>();
            if (value.contains("rdk_sn")) config.robot_sn = value.at("rdk_sn").get<std::string>();
            if (value.contains("amr_host")) config.amr_host = value.at("amr_host").get<std::string>();
            if (value.contains("amr_map")) config.amr_map = value.at("amr_map").get<std::string>();
            if (value.contains("plans")) config.robot_plans = value.at("plans").get<std::vector<std::string>>();
            if (value.contains("stations")) config.amr_stations = value.at("stations").get<std::vector<std::string>>();
            if (value.contains("poll_ms")) config.robot_poll_ms = integer(value.at("poll_ms").dump(), "robot.poll_ms", 20, 2000);
            if (value.contains("stale_ms")) config.robot_stale_ms = integer(value.at("stale_ms").dump(), "robot.stale_ms", 100, 10000);
            if (value.contains("task_timeout_ms")) config.robot_timeout_ms = integer(value.at("task_timeout_ms").dump(), "robot.task_timeout_ms", 1000, 3600000);
            if (value.contains("confirmation_ms")) config.confirmation_ms = integer(value.at("confirmation_ms").dump(), "robot.confirmation_ms", 1000, 120000);
        }
        if (data.contains("board")) {
            const auto& board = data.at("board");
            require_keys(board, {"host", "port"}, "board");
            if (board.contains("host")) config.board_host = board.at("host").get<std::string>();
            if (board.contains("port")) {
                config.board_port = static_cast<std::uint16_t>(
                    integer(board.at("port").dump(), "board.port", 1, 65535));
            }
        }
        if (data.contains("video")) {
            const auto& video = data.at("video");
            require_keys(video, {"port", "enabled", "receive_images"}, "video");
            if (video.contains("port")) config.video_port = static_cast<std::uint16_t>(
                integer(video.at("port").dump(), "video.port", 1, 65535));
            if (video.contains("enabled")) config.faces_enabled = video.at("enabled").get<bool>();
            if (video.contains("receive_images")) config.receive_images = video.at("receive_images").get<bool>();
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
        if (data.contains("tts")) {
            const auto& value = data.at("tts");
            require_keys(value, {"vcn", "speed", "volume", "recovery"}, "tts");
            if (value.contains("recovery")) {
                config.tts_recovery = value.at("recovery").get<std::string>();
                if (config.tts_recovery != "manual" && config.tts_recovery != "reset")
                    throw std::invalid_argument("tts.recovery must be manual or reset");
            }
            if (value.contains("vcn")) config.tts_vcn = value.at("vcn").get<std::string>();
            if (value.contains("speed")) config.tts_speed = integer(value.at("speed").dump(), "tts.speed", 0, 100);
            if (value.contains("volume")) config.tts_volume = integer(value.at("volume").dump(), "tts.volume", 0, 100);
        }
        if (data.contains("asr")) {
            const auto& value = data.at("asr");
            require_keys(value, {"text_idle_ms"}, "asr");
            if (value.contains("text_idle_ms")) config.asr_text_idle_ms = integer(value.at("text_idle_ms").dump(), "asr.text_idle_ms", 100, 5000);
        }
        if (data.contains("agent")) {
            const auto& value = data.at("agent");
            require_keys(value, {"name", "wake_aliases", "wake_timeout_ms", "system_prompt"}, "agent");
            if (value.contains("name")) config.agent_name = value.at("name").get<std::string>();
            if (value.contains("wake_aliases")) config.wake_aliases = value.at("wake_aliases").get<std::vector<std::string>>();
            if (value.contains("system_prompt")) config.system_prompt = value.at("system_prompt").get<std::string>();
            if (value.contains("wake_timeout_ms")) config.wake_timeout_ms = integer(value.at("wake_timeout_ms").dump(), "agent.wake_timeout_ms", 1000, 120000);
        }
        if (data.contains("vision")) {
            const auto& value = data.at("vision");
            require_keys(value, {"enabled", "max_frame_age_ms", "max_image_bytes"}, "vision");
            if (value.contains("enabled")) config.vision_enabled = value.at("enabled").get<bool>();
            if (value.contains("max_frame_age_ms")) config.vision_max_frame_age_ms = integer(value.at("max_frame_age_ms").dump(), "vision.max_frame_age_ms", 100, 5000);
            if (value.contains("max_image_bytes")) config.vision_max_image_bytes = integer(value.at("max_image_bytes").dump(), "vision.max_image_bytes", 1024, 2097152);
        }
        if (data.contains("tools")) {
            const auto& value = data.at("tools");
            require_keys(value, {"enabled", "max_calls_per_turn", "max_rounds_per_turn"}, "tools");
            if (value.contains("enabled")) config.enabled_tools = value.at("enabled").get<std::vector<std::string>>();
            if (value.contains("max_calls_per_turn")) config.tool_max_calls = integer(value.at("max_calls_per_turn").dump(), "tools.max_calls_per_turn", 1, 8);
            if (value.contains("max_rounds_per_turn")) config.tool_max_rounds = integer(value.at("max_rounds_per_turn").dump(), "tools.max_rounds_per_turn", 1, 2);
            if (config.enabled_tools.size() > Tools().size()) throw std::invalid_argument("too many enabled tools");
            std::set<std::string> unique(config.enabled_tools.begin(), config.enabled_tools.end());
            if (unique.size() != config.enabled_tools.size()) throw std::invalid_argument("duplicate enabled tool");
            (void)ToolSchemas(config.enabled_tools);
        }
        if (data.contains("context")) {
            const auto& value = data.at("context");
            require_keys(value, {"time_zone", "history_turns", "history_bytes"}, "context");
            if (value.contains("time_zone")) config.context_time_zone = value.at("time_zone").get<std::string>();
            if (value.contains("history_turns")) config.context_history_turns = integer(value.at("history_turns").dump(), "context.history_turns", 0, 32);
            if (value.contains("history_bytes")) config.context_history_bytes = integer(value.at("history_bytes").dump(), "context.history_bytes", 1024, 131072);
        }
        if (data.contains("llm")) {
            const auto& value = data.at("llm");
            require_keys(value, {"enabled", "provider", "base_url", "model", "api_key", "ca_file", "timeout_ms", "enable_thinking"}, "llm");
            if (value.contains("enable_thinking")) config.llm_enable_thinking = value.at("enable_thinking").get<bool>();
            if (value.contains("enabled")) config.llm_enabled = value.at("enabled").get<bool>();
            if (value.contains("provider")) config.llm_provider = value.at("provider").get<std::string>();
            if (value.contains("base_url")) config.llm_base_url = value.at("base_url").get<std::string>();
            if (value.contains("model")) config.llm_model = value.at("model").get<std::string>();
            if (value.contains("api_key")) config.llm_api_key = value.at("api_key").get<std::string>();
            if (value.contains("ca_file")) config.llm_ca_file = value.at("ca_file").get<std::string>();
            if (value.contains("timeout_ms")) config.llm_timeout_ms = integer(value.at("timeout_ms").dump(), "llm.timeout_ms", 1000, 180000);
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
    boost::system::error_code display_error;
    const auto display_address = boost::asio::ip::make_address(config.display_bind, display_error);
    if (display_error || display_address.is_multicast()) throw std::invalid_argument("display.bind must be a local IP address");
    if (config.display_token.size() > 128 || config.display_token.find_first_not_of(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        throw std::invalid_argument("display.token must be up to 128 URL-safe characters");
    if (config.display_enabled && !display_address.is_loopback() && config.display_token.size() < 16)
        throw std::invalid_argument("non-loopback display requires a token of at least 16 characters");
    if (config.robot_mode != "disabled" && config.robot_mode != "simulated" && config.robot_mode != "native")
        throw std::invalid_argument("robot.mode must be disabled, simulated or native");
    if (config.robot_stale_ms <= config.robot_poll_ms) throw std::invalid_argument("robot.stale_ms must exceed poll_ms");
    for (const auto* list : {&config.robot_plans, &config.amr_stations}) {
        std::set<std::string> unique;
        if (list->size() > 32) throw std::invalid_argument("too many robot targets");
        for (const auto& name : *list)
            if (name.empty() || name.size() > 128 || !unique.insert(name).second)
                throw std::invalid_argument("robot targets must be unique nonempty names of at most 128 bytes");
    }
    if (config.robot_mode == "native") {
        if (config.robot_sn.empty() || config.amr_host.empty() || config.amr_map.empty())
            throw std::invalid_argument("native robot requires rdk_sn, amr_host and amr_map");
#if !defined(MICO_WITH_RDK) || !defined(MICO_WITH_AMR)
        throw std::invalid_argument("native robot requires RDK and AMR SDK build options");
#endif
    }
    if (config.context_time_zone.empty() || config.context_time_zone.front() == '/' ||
        config.context_time_zone.find("..") != std::string::npos ||
        config.context_time_zone.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789/_+-") != std::string::npos ||
        !std::filesystem::is_regular_file(std::filesystem::path("/usr/share/zoneinfo") / config.context_time_zone))
        throw std::invalid_argument("context.time_zone must name an installed IANA time zone");
    boost::system::error_code error;
    const auto address = boost::asio::ip::make_address(config.board_host, error);
    if (error || address.is_unspecified() || address.is_multicast()) {
        throw std::invalid_argument("board.host must be a unicast IPv4 or IPv6 address");
    }
    if (config.receive_images && !config.faces_enabled)
        throw std::invalid_argument("video.receive_images requires video.enabled");
    if (config.tts_vcn.size() > 128 || config.tts_vcn.find_first_not_of(
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-") != std::string::npos)
        throw std::invalid_argument("tts.vcn must be an empty default or a voice ID of up to 128 characters");
    if (config.agent_name.empty() || config.agent_name.size() > 64 || config.system_prompt.size() > 16000)
        throw std::invalid_argument("invalid agent name or prompt length");
    if (config.wake_aliases.size() > 8 || std::any_of(config.wake_aliases.begin(), config.wake_aliases.end(),
        [](const std::string& alias) { return alias.empty() || alias.size() > 64; }))
        throw std::invalid_argument("agent.wake_aliases requires up to 8 names of 1..64 bytes");
    if (config.llm_provider != "bailian" && config.llm_provider != "openai_compatible")
        throw std::invalid_argument("unsupported llm.provider");
    if (config.llm_api_key.size() > 4096 || config.llm_api_key.find_first_of("\r\n") != std::string::npos)
        throw std::invalid_argument("invalid llm.api_key");
    if (config.llm_enabled && (config.llm_api_key.empty() || config.llm_model.empty() ||
        !config.llm_base_url.starts_with("https://") || config.llm_base_url.find_first_of("\r\n?#@{}") != std::string::npos))
        throw std::invalid_argument("enabled LLM requires HTTPS base_url, model and api_key");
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
        if (key == "--web-stdio") { result.web_stdio = true; continue; }
        if (key == "--offline") { result.offline = true; continue; }
        if (key == "--stop-tts") { result.stop_tts = true; continue; }
        if (key == "--listen") continue;
        if (key == "--check-config") {
            result.check_config = true;
            continue;
        }
        if (key != "--config" && key != "--host" && key != "--port" &&
            key != "--connect-timeout-ms" && key != "--ack-timeout-ms" &&
            key != "--log-level" && key != "--run-for-ms" && key != "--video-port" &&
            key != "--faces" && key != "--images" && key != "--tts") {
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
        if (key == "--tts") result.tts = value;
        else if (key == "--video-port") result.config.video_port = static_cast<std::uint16_t>(integer(value, key, 1, 65535));
        else if (key == "--faces" || key == "--images") {
            if (value != "on" && value != "off") throw std::invalid_argument(key + " requires on or off");
            if (key == "--faces") result.config.faces_enabled = value == "on";
            else result.config.receive_images = value == "on";
        }
        else if (key == "--host") result.config.board_host = value;
        else if (key == "--port") {
            result.config.board_port = static_cast<std::uint16_t>(integer(value, key, 1, 65535));
        } else if (key == "--connect-timeout-ms") {
            result.config.connect_timeout_ms = integer(value, key, 1, 60000);
        } else if (key == "--ack-timeout-ms") {
            result.config.ack_timeout_ms = integer(value, key, 1, 60000);
        } else if (key == "--log-level") result.config.log_level = value;
        else if (key == "--run-for-ms") result.run_for_ms = integer(value, key, 1, 86400000);
    }
    if (result.tts && (result.tts->empty() || result.tts->size() > 16000))
        throw std::invalid_argument("--tts requires 1..16000 bytes");
    if ((result.tts && result.stop_tts) || (result.offline && (result.tts || result.stop_tts)))
        throw std::invalid_argument("incompatible command options");
    if (result.web_stdio) {
        if (!result.config.faces_enabled) throw std::invalid_argument("web requires face channel");
        result.config.receive_images = true;
    }
    validate(result.config);
    return result;
}

nlohmann::json describe(const Config& config) {
    return {{"display", {{"enabled", config.display_enabled}, {"bind", config.display_bind}, {"port", config.display_port}, {"token_configured", !config.display_token.empty()}}},
            {"knowledge", {{"directory", config.knowledge_directory}}},
            {"weather", {{"api_key_configured", !config.weather_api_key.empty()}, {"timeout_ms", config.weather_timeout_ms}}},
            {"board", {{"host", config.board_host}, {"port", config.board_port}}},
            {"timeouts", {{"connect_ms", config.connect_timeout_ms}, {"ack_ms", config.ack_timeout_ms}}},
            {"video", {{"port", config.video_port}, {"enabled", config.faces_enabled}, {"receive_images", config.receive_images}}},
            {"logging", {{"level", config.log_level}}},
            {"vision", {{"enabled", config.vision_enabled}, {"max_frame_age_ms", config.vision_max_frame_age_ms},
                {"max_image_bytes", config.vision_max_image_bytes}}},
            {"robot", {{"mode", config.robot_mode}, {"rdk_sn", config.robot_sn}, {"amr_host", config.amr_host},
                {"amr_map", config.amr_map}, {"plans", config.robot_plans}, {"stations", config.amr_stations},
                {"poll_ms", config.robot_poll_ms}, {"stale_ms", config.robot_stale_ms},
                {"task_timeout_ms", config.robot_timeout_ms}, {"confirmation_ms", config.confirmation_ms}}},
            {"tools", {{"enabled", config.enabled_tools}, {"max_calls_per_turn", config.tool_max_calls}, {"max_rounds_per_turn", config.tool_max_rounds}}},
            {"context", {{"time_zone", config.context_time_zone}, {"history_turns", config.context_history_turns}, {"history_bytes", config.context_history_bytes}}},
            {"asr", {{"text_idle_ms", config.asr_text_idle_ms}}},
            {"tts", {{"vcn", config.tts_vcn}, {"speed", config.tts_speed}, {"volume", config.tts_volume}, {"recovery", config.tts_recovery}}},
            {"agent", {{"name", config.agent_name}, {"wake_aliases", config.wake_aliases}, {"wake_timeout_ms", config.wake_timeout_ms}}},
            {"llm", {{"enabled", config.llm_enabled}, {"provider", config.llm_provider},
                {"model", config.llm_model}, {"api_key_configured", !config.llm_api_key.empty()},
                {"enable_thinking", config.llm_enable_thinking ? nlohmann::json(*config.llm_enable_thinking) : nlohmann::json(nullptr)},
                {"timeout_ms", config.llm_timeout_ms}}}};
}

std::string usage() {
    return "MICOUltraAgent " MICO_VERSION R"( - AIUI voice and face client
Usage: micoultra-agent [options]
  --help, -h                 Show help
  --web-stdio                Enable framed local web IPC and JPEG delivery
  --listen                   Listen to voice and enabled face events (default)
  --offline                  Run without opening board connections
  --tts TEXT                 Submit text once after the first handshake
  --stop-tts                 Submit stop once after the first handshake
  --faces on|off             Enable face metadata channel (default on)
  --images on|off            Deliver image bytes locally (default off)
  --video-port N             Face/video port (default 9090)
  --config PATH              Explicit JSON file (defaults otherwise)
  --host ADDRESS             Board IPv4/IPv6 address (default 10.42.0.50)
  --port N                   Board port (default 19199)
  --connect-timeout-ms N      Connect timeout, 1..60000 (default 3000)
  --ack-timeout-ms N          ACK timeout, 1..60000 (default 300)
  --log-level LEVEL          trace/debug/info/warn/error/critical/off
  --check-config             Validate and print effective config; exit
  --run-for-ms N             Stop after 1..86400000 ms; otherwise wait for signal
CLI overrides the config file regardless of option order.
Images off still consumes and ACKs image frames; no remote stream-disable is assumed.
TTS ACK is not synthesis or playback completion. No motor commands are sent.
SIGINT/SIGTERM trigger orderly shutdown. Logs are JSON Lines on stderr.
)";
}

}  // namespace flexiv::micoultra
