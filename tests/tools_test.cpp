#include "micoultra/tools.hpp"
#include <stdexcept>
using namespace flexiv::micoultra;
void Check(bool value) { if (!value) throw std::runtime_error("tool assertion failed"); }
int main() {
    const std::vector<std::string> enabled{"get_playback_status"};
    const nlohmann::json facts{{"observed_at", "2026-10-29T00:00:00Z"},
        {"device", {{"playback", "unknown"}, {"requires_idle_confirmation", true}}}};
    auto result = ExecuteTool(enabled, "get_playback_status", "{}", facts);
    Check(result["ok"] == true && result["data"]["playback"] == "unknown");
    for (const auto* invalid : {"", "{", "[]", "null", "true", "{\"unexpected\":1}"})
        Check(ExecuteTool(enabled, "get_playback_status", invalid, facts)["error"] == "invalid_arguments");
    Check(ExecuteTool(enabled, "get_current_time", "{}", facts)["error"] == "unknown_or_disabled_tool");
    Check(ExecuteTool(enabled, "get_playback_status", "{}", {{"observed_at", "now"}})["error"] == "tool_failed");
    Check(ToolSchemas({}).empty());
    Check(ToolSchemas(enabled).size() == 1);
}
