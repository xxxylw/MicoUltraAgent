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
