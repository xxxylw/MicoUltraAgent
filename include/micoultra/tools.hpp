#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

struct FaceFrame;
struct ToolContext;
/// Separate safe diagnostic metadata from model-only content, including multimodal blocks.
struct ToolResult {
    nlohmann::json result = nlohmann::json::object();
    nlohmann::json content;
};
using ToolCompletion = std::function<void(ToolResult)>;
using ToolHandler = std::function<void(const nlohmann::json&, ToolContext, ToolCompletion)>;

/// Generic definition: business behavior belongs to the handler and injected capabilities.
struct ToolSpec {
    std::string name, description;
    nlohmann::json parameters;
    std::function<bool(const nlohmann::json&)> validate;
    ToolHandler execute;
    std::function<bool(const ToolContext&)> available;
};

/// Describe fresh face observations without inferring identity.
nlohmann::json FaceSnapshot(const FaceFrame* frame, bool connected, std::uint64_t epoch,
                           std::chrono::steady_clock::time_point now);
const std::vector<ToolSpec>& Tools();
nlohmann::json ToolSchemas(const std::vector<std::string>& enabled);
/// Filter by generic availability predicates; no tool-name switches in the caller.
std::vector<std::string> AvailableTools(const std::vector<std::string>& enabled, const ToolContext& context,
                                      const std::vector<ToolSpec>& registry = Tools());
/// Validate before dispatch. Handlers must return quickly and complete on the owning executor.
/// Completion may be deferred; duplicate and cancelled completions cannot publish a new result.
void ExecuteTool(const std::vector<std::string>& enabled, const std::string& name,
                 const std::string& arguments, ToolContext context, ToolCompletion complete,
                 const std::vector<ToolSpec>& registry = Tools());
}  // namespace flexiv::micoultra
