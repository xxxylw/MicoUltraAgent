#include "micoultra/tool_context.hpp"
#include "micoultra/robot_executor.hpp"
#include "micoultra/aiui_client.hpp"
#include <stdexcept>
using namespace flexiv::micoultra;
void Check(bool value) { if (!value) throw std::runtime_error("tool assertion failed"); }
nlohmann::json ExecuteTool(const std::vector<std::string>& enabled, const std::string& name,
                          const std::string& args, const nlohmann::json& facts) {
    ToolContext context;
    context.observed_at = facts.value("observed_at", "");
    context.snapshot = [facts] { return facts; };
    context.end_conversation = [] { return nlohmann::json{{"status", "scheduled"}, {"after", "farewell_playback_completed"}}; };
    context.robot.request_motion = [](MotionKind, const std::string& target) { return nlohmann::json{{"ok", true}, {"data", {{"target", target}}}}; };
    nlohmann::json result;
    flexiv::micoultra::ExecuteTool(enabled, name, args, context, [&](ToolResult value) { result = std::move(value.result); });
    return result;
}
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
    const auto now = std::chrono::steady_clock::now();
    FaceFrame frame{7, 42, 100, 80, {}, now};
    Check(FaceSnapshot(nullptr, true, 7, now)["face_count"].is_null());
    Check(FaceSnapshot(&frame, true, 7, now)["face_count"] == 0);
    frame.faces.push_back({3, 10, 20, 20, 20, true, 2, 20, 30, -30, -10, -.6, -.25});
    auto fresh = FaceSnapshot(&frame, true, 7, now);
    Check(fresh["status"] == "available" && fresh["face_count"] == 1);
    Check(fresh["faces"][0]["track_id"] == 3 && fresh["faces"][0]["offset_normalized"][0] == -.6);
    auto stale = FaceSnapshot(&frame, true, 7, now + std::chrono::milliseconds(501));
    Check(stale["status"] == "stale" && stale["face_count"].is_null() && stale["faces"].empty());
    Check(FaceSnapshot(&frame, true, 8, now)["status"] == "unavailable");
    Check(FaceSnapshot(&frame, false, 7, now)["reason"] == "video_disconnected");
    Check(FaceSnapshot(&frame, true, 7, now - std::chrono::milliseconds(1))["status"] == "stale");
    frame.faces.resize(32, frame.faces[0]);
    auto many = FaceSnapshot(&frame, true, 7, now);
    Check(many["face_count"] == 32 && many["faces"].size() == 8 && many["truncated"] == true);
    Check(ToolSchemas({}).empty());
    Check(ToolSchemas(enabled).size() == 1);
    const std::vector<std::string> exit_tool{"end_conversation"};
    auto farewell = ExecuteTool(exit_tool, "end_conversation", "{}", facts);
    Check(farewell["ok"] == true && farewell["data"]["status"] == "scheduled");
    Check(farewell["data"]["after"] == "farewell_playback_completed");
    Check(ExecuteTool(exit_tool, "end_conversation", "{\"extra\":1}", facts)["error"] == "invalid_arguments");
    Check(ExecuteTool({}, "end_conversation", "{}", facts)["error"] == "unknown_or_disabled_tool");
    auto motion = ExecuteTool({"execute_robot_plan"}, "execute_robot_plan", "{\"target\":\"demo\"}", facts);
    Check(motion["ok"] == true && motion["data"]["target"] == "demo");
    Check(ExecuteTool({"execute_robot_plan"}, "execute_robot_plan", "{\"target\":\"demo\",\"confirmed\":true}", facts)["error"] == "invalid_arguments");
    Check(ExecuteTool({"navigate_to_station"}, "navigate_to_station", "{\"target\":\"\"}", facts)["error"] == "invalid_arguments");

    // A new deferred tool needs only a registration, with no runtime dispatch changes.
    ToolCompletion pending;
    bool current = true;
    int completions = 0;
    ToolResult delivered;
    ToolContext context;
    context.current = [&] { return current; };
    const std::vector<ToolSpec> custom{{"custom_deferred", "test", nlohmann::json::object(),
        [](const auto& args) { return args.is_object() && args.empty(); },
        [&](const auto&, ToolContext, ToolCompletion complete) { pending = std::move(complete); }, {}}};
    auto complete = [&](ToolResult value) { ++completions; delivered = std::move(value); };
    flexiv::micoultra::ExecuteTool({"custom_deferred"}, "custom_deferred", "{}", context, complete, custom);
    Check(completions == 0 && bool(pending));
    pending({{{"ok", true}}, nlohmann::json::array({{{"type", "text"}, {"text", "model only"}}})});
    pending({{{"ok", false}}, {}});
    Check(completions == 1 && delivered.result["ok"] == true && delivered.content.is_array());
    Check(delivered.result.dump().find("model only") == std::string::npos);
    flexiv::micoultra::ExecuteTool({"custom_deferred"}, "custom_deferred", "{}", context, complete, custom);
    current = false;
    pending({{{"ok", true}}, {}});
    Check(completions == 2 && delivered.result["error"] == "tool_cancelled");
    current = true;
    flexiv::micoultra::ExecuteTool({"custom_deferred"}, "custom_deferred", "{\"extra\":1}", context, complete, custom);
    Check(completions == 3 && delivered.result["error"] == "invalid_arguments");
    auto throwing = custom;
    throwing[0].execute = [](const auto&, ToolContext, ToolCompletion) { throw std::runtime_error("failure"); };
    flexiv::micoultra::ExecuteTool({"custom_deferred"}, "custom_deferred", "{}", context, complete, throwing);
    Check(delivered.result["error"] == "tool_failed");
    throwing[0].available = [](const auto&) { return false; };
    Check(AvailableTools({"custom_deferred"}, context, throwing).empty());
    flexiv::micoultra::ExecuteTool({"custom_deferred"}, "custom_deferred", "{}", context, complete, throwing);
    Check(delivered.result["error"] == "tool_unavailable");

}
