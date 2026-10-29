#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

struct Config {
    std::string board_host = "10.42.0.50";
    std::uint16_t board_port = 19199;
    std::uint16_t video_port = 9090;
    bool faces_enabled = true;
    bool receive_images = false;
    int connect_timeout_ms = 3000;
    int ack_timeout_ms = 300;
    std::string log_level = "info";
    int asr_text_idle_ms = 700;
    std::string agent_name = "Mico";
    std::vector<std::string> wake_aliases;
    int wake_timeout_ms = 15000;
    bool llm_enabled = false;
    std::string llm_provider = "bailian";
    std::string llm_base_url;
    std::string llm_model = "qwen-plus";
    std::string llm_api_key;
    std::string llm_ca_file;
    int llm_timeout_ms = 60000;
    std::string context_time_zone = "Asia/Shanghai";
    int context_history_turns = 6;
    int context_history_bytes = 32768;
    std::vector<std::string> enabled_tools = {"get_device_status", "get_playback_status", "get_current_time",
        "get_face_observation", "get_agent_status", "get_connection_statistics", "get_camera_image"};
    int tool_max_calls = 3;
    int tool_max_rounds = 2;
    bool vision_enabled = false;
    int vision_max_frame_age_ms = 1500;
    int vision_max_image_bytes = 524288;
    std::string system_prompt = "You are a helpful robot assistant. Reply briefly in the user's language. Keep spoken replies free of JSON and Markdown.";

};

struct Options {
    Config config;
    bool help = false;
    bool check_config = false;
    bool offline = false;
    bool stop_tts = false;
    bool web_stdio = false;
    std::optional<std::string> tts;
    std::optional<int> run_for_ms;
};

/// Parse options: defaults < JSON file < CLI overrides.
/// Throw std::invalid_argument for invalid options or config values.
Options parse_options(const std::vector<std::string>& arguments);
/// Return the effective config as JSON.
nlohmann::json describe(const Config& config);
/// Return command-line help.
std::string usage();

}  // namespace flexiv::micoultra
