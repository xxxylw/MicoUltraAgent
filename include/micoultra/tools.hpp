#pragma once

#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

/// Small read-only functions. Handlers read a fresh snapshot and must not block.
struct ToolSpec {
    std::string name, description;
    nlohmann::json parameters;
    std::function<bool(const nlohmann::json&)> validate;
    std::function<nlohmann::json(const nlohmann::json&, const nlohmann::json&)> read;
};
/// Definitions and execution share one registry; add future tools here.
const std::vector<ToolSpec>& Tools();
/// Publish only registered and enabled functions, with their argument schemas.
nlohmann::json ToolSchemas(const std::vector<std::string>& enabled);
/// Validate a complete call before reading state; return bounded structured errors.
nlohmann::json ExecuteTool(const std::vector<std::string>& enabled, const std::string& name,
                           const std::string& arguments, const nlohmann::json& snapshot);
}  // namespace flexiv::micoultra
