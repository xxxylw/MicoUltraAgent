#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

struct Config {
    bool display_enabled = false;
    std::string display_bind = "127.0.0.1", display_token;
    std::uint16_t display_port = 8766;
    std::string board_host = "10.42.0.50";
    std::uint16_t board_port = 19199;
    std::uint16_t video_port = 9090;
    bool faces_enabled = true;
    bool receive_images = false;
    int connect_timeout_ms = 3000;
    int ack_timeout_ms = 300;
    std::string log_level = "info";
    int asr_text_idle_ms = 700;
    std::string tts_vcn;
    int tts_speed = 50, tts_volume = 50;
    std::string tts_recovery = "manual";
    std::string agent_name = "Mico";
    std::vector<std::string> wake_aliases{"米可"};
    int wake_timeout_ms = 15000;
    bool llm_enabled = false;
    std::string llm_provider = "bailian";
    std::string llm_base_url;
    std::string llm_model = "qwen-plus";
    std::string llm_api_key;
    std::string llm_ca_file;
    int llm_timeout_ms = 60000;
    std::optional<bool> llm_enable_thinking;
    std::string context_time_zone = "Asia/Shanghai";
    int context_history_turns = 6;
    int context_history_bytes = 32768;
    std::vector<std::string> enabled_tools = {"get_device_status", "get_playback_status", "get_current_time",
        "get_face_observation", "get_agent_status", "get_connection_statistics", "get_camera_image", "end_conversation", "get_robot_status", "list_robot_plans",
        "list_navigation_stations", "execute_robot_plan", "navigate_to_station", "stop_robot_task"};
    std::string knowledge_directory;
    std::string weather_api_key;
    int weather_timeout_ms = 10000;
    int tool_max_calls = 3;
    int tool_max_rounds = 2;
    bool vision_enabled = true;
    int vision_max_frame_age_ms = 1500;
    int vision_max_image_bytes = 524288;
    std::string robot_mode = "disabled";
    std::string robot_sn, amr_host, amr_map;
    std::vector<std::string> robot_plans, amr_stations;
    int robot_poll_ms = 200, robot_stale_ms = 2000, robot_timeout_ms = 300000;
    int confirmation_ms = 30000;
    std::string system_prompt = "You are Mico, Flexiv's Mico Ultra dual-arm wheeled robot. Always spell your name Mico, never MICO. Speak as the robot itself in the first person using I, me and my, not as an assistant describing or representing the robot. When asked about Flexiv, introduce it as the company that developed you; do not describe them as an unrelated third party and then add your identity as an aside. The Chinese company name is 非夕; do not correct the user's wording unless clarification is needed. End direct answers naturally without routine sales-style follow-up questions. Your voice is Mico's own: friendly, curious, calm and a little playful, with short, natural spoken sentences. Use Chinese 我 when replying in Chinese. Avoid customer-service scripts, stiff reports and repeated offers of help. Usually answer in one to three short sentences in the user's language. Do not repeat introductions or advertise your features. Focus on the user's request. Only request a camera image when visual evidence is needed; do not describe the scene during ordinary chat. Use tool results for current state. Be honest about unavailable actions and never pretend to have executed them. Do not speak tool calls or internal reasoning. Use plain speech without Markdown or JSON.";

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
