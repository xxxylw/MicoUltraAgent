#include "micoultra/tools.hpp"

#include <algorithm>
#include <stdexcept>

namespace flexiv::micoultra {
namespace {
ToolSpec ReadOnly(std::string name, std::string description,
                  std::function<nlohmann::json(const nlohmann::json&)> read) {
    return {std::move(name), std::move(description),
        {{"type", "object"}, {"properties", nlohmann::json::object()},
         {"required", nlohmann::json::array()}, {"additionalProperties", false}},
        [](const auto& args) { return args.is_object() && args.empty(); },
        [read = std::move(read)](const auto&, const auto& snapshot) { return read(snapshot); }};
}
}
const std::vector<ToolSpec>& Tools() {
    static const std::vector<ToolSpec> tools{
        ReadOnly("get_device_status", "Read current host-visible voice/video connections. Does not control hardware.",
         [](const auto& s) { return s.at("device"); }),
        ReadOnly("get_playback_status", "Read host playback tracking. Unknown is not confirmed silence or completion.",
         [](const auto& s) { return nlohmann::json{{"playback", s.at("device").at("playback")},
             {"requires_idle_confirmation", s.at("device").at("requires_idle_confirmation")}}; }),
        ReadOnly("get_current_time", "Read host date, time, weekday and configured time zone.",
         [](const auto& s) { auto result = s; result.erase("device"); return result; })
    };
    return tools;
}
nlohmann::json ToolSchemas(const std::vector<std::string>& enabled) {
    auto result = nlohmann::json::array();
    for (const auto& name : enabled) {
        const auto& tools = Tools();
        const auto it = std::find_if(tools.begin(), tools.end(), [&](const auto& t) { return t.name == name; });
        if (it == tools.end()) throw std::invalid_argument("unknown enabled tool: " + name);
        result.push_back({{"type", "function"}, {"function", {{"name", name}, {"description", it->description},
            {"parameters", it->parameters}}}});
    }
    return result;
}
nlohmann::json ExecuteTool(const std::vector<std::string>& enabled, const std::string& name,
                          const std::string& arguments, const nlohmann::json& snapshot) {
    auto result = nlohmann::json{{"ok", false}, {"source", "host_runtime"},
        {"observed_at", snapshot.at("observed_at")}};
    if (std::find(enabled.begin(), enabled.end(), name) == enabled.end()) {
        result["error"] = "unknown_or_disabled_tool"; return result;
    }
    const auto args = nlohmann::json::parse(arguments, nullptr, false);
    for (const auto& tool : Tools()) if (tool.name == name) {
        try {
            if (args.is_discarded() || !tool.validate(args)) { result["error"] = "invalid_arguments"; return result; }
            const auto data = tool.read(args, snapshot);
            if (data.dump().size() > 8192) { result["error"] = "tool_result_limit"; return result; }
            result["data"] = data;
            result["ok"] = true;
        } catch (const std::exception&) { result["error"] = "tool_failed"; }
        return result;
    }
    result["error"] = "unknown_or_disabled_tool";
    return result;
}
}  // namespace flexiv::micoultra
