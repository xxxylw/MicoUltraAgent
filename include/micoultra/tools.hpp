#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

struct FaceFrame;
/// Describe only fresh observations from the current video connection; no identity inference.
nlohmann::json FaceSnapshot(const FaceFrame* frame, bool connected, std::uint64_t epoch,
                           std::chrono::steady_clock::time_point now);

/// Local functions. Handlers return data; AgentRuntime applies validated dialogue effects.
struct ToolSpec {
    std::string name, description;
    nlohmann::json parameters;
    std::function<bool(const nlohmann::json&)> validate;
    std::function<nlohmann::json(const nlohmann::json&, const nlohmann::json&)> read;
    bool returns_image = false;
    bool ends_conversation = false;
    std::string robot_action;
};
/// Definitions and execution share one registry; add future tools here.
const std::vector<ToolSpec>& Tools();
/// Publish only registered and enabled functions, with their argument schemas.
nlohmann::json ToolSchemas(const std::vector<std::string>& enabled);
/// Validate a complete call before reading state; return bounded structured errors.
nlohmann::json ExecuteTool(const std::vector<std::string>& enabled, const std::string& name,
                           const std::string& arguments, const nlohmann::json& snapshot);
}  // namespace flexiv::micoultra
