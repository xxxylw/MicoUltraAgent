#include "micoultra/conversation_context.hpp"
#include <iostream>
#include <stdexcept>
using namespace flexiv::micoultra;
void Check(bool value) { if (!value) throw std::runtime_error("context assertion failed"); }
int main(int argc, char** argv) {
    Config config;
    if (argc > 1) {
        config.context_time_zone = argv[1];
        auto time = std::chrono::system_clock::from_time_t(1793511000); // DST fallback boundary
        ConversationContext context(config, [&] { return time; });
        context.Begin(1, "time", {});
        auto before = context.Snapshot()["runtime_facts"];
        context.Finish(1, "", false);
        time += std::chrono::hours(1);
        context.Begin(2, "time", {});
        auto after = context.Snapshot()["runtime_facts"];
        if (config.context_time_zone == "America/New_York") {
            Check(before["utc_offset"] == "-0400" && after["utc_offset"] == "-0500");
            Check(before["local_time"] == after["local_time"]);
        } else Check(before["utc_offset"] == "+0000");
        return 0;
    }
    config.context_history_turns = 1;
    auto now = std::chrono::system_clock::from_time_t(1793116799); // 2026-10-27 15:59:59 UTC
    ConversationContext context(config, [&] { return now; });
    auto first = context.Begin(1, "hello", {{"playback", "unknown"}}, {{"manual", "v1", "reference"}});
    Check(first.size() == 4 && first[0].is_object() && first[1]["role"] == "system");
    auto facts = context.Snapshot()["runtime_facts"];
    Check(facts["local_date"] == "2026-10-27" && facts["weekday_iso"] == 2);
    Check(facts["device"]["playback"] == "unknown" && first[2]["role"] == "user");
    now += std::chrono::seconds(2);
    auto calls = nlohmann::json::array({{{"role", "assistant"}, {"content", ""},
        {"tool_calls", nlohmann::json::array({{{"id", "one"}, {"type", "function"},
            {"function", {{"name", "get_current_time"}, {"arguments", "{}"}}}}})}},
        {{"role", "tool"}, {"tool_call_id", "one"}, {"content", "snapshot"}}});
    auto continued = context.Continue(1, {{"playback", "idle"}}, calls);
    Check(continued.size() == first.size() + 2 && continued[0] == first[0]);
    Check(continued[3] == first[3] && continued.back()["tool_call_id"] == "one");
    Check(context.Snapshot()["runtime_facts"]["local_date"] == "2026-10-28");
    Check(context.Snapshot()["runtime_facts"]["device"]["playback"] == "idle");
    bool stale_rejected = false;
    try { context.Continue(99, {}, {}); } catch (const std::logic_error&) { stale_rejected = true; }
    Check(stale_rejected);
    context.Finish(1, "reply", true);
    now += std::chrono::seconds(2);
    auto next = context.Begin(2, "today?", {});
    Check(context.Snapshot()["runtime_facts"]["local_date"] == "2026-10-28");
    Check(context.Snapshot()["runtime_facts"]["weekday"] == "星期三");
    Check(next[0] == first[0] && next.size() == 5 && next[2]["content"] == "hello");
    context.Finish(1, "stale", true);
    context.Finish(2, "cancelled", false);
    auto third = context.Begin(3, "new question", {});
    Check(third.size() == 5 && third.dump().find("cancelled") == std::string::npos);
    context.Finish(3, "new answer", true);
    auto fourth = context.Begin(4, "last", {});
    Check(fourth.size() == 5 && fourth[2]["content"] == "new question");
    context.Finish(4, std::string(140000, 'a'), true);
    Check(context.Snapshot()["history_turns"] == 0);
    auto plain = context.Begin(5, "look", {});
    Check(plain.back()["content"] == "look");
    auto visual = nlohmann::json::array({{{"role", "tool"}, {"tool_call_id", "camera"},
        {"content", nlohmann::json::array({{{"type", "text"}, {"text", "snapshot"}},
            {{"type", "image_url"}, {"image_url", {{"url", "data:image/jpeg;base64,/9j/2Q=="}}}}})}}});
    auto pictured = context.Continue(5, {}, visual);
    Check(pictured.back()["content"].is_array());
    Check(pictured.back()["content"][0]["text"] == "snapshot");
    Check(pictured.back()["content"][1]["image_url"]["url"] == "data:image/jpeg;base64,/9j/2Q==");
    bool duplicate_image_rejected = false;
    visual.push_back(visual[0]);
    try { context.Continue(5, {}, visual); } catch (const std::invalid_argument&) { duplicate_image_rejected = true; }
    Check(duplicate_image_rejected);
    Check(context.Snapshot().dump().find("base64") == std::string::npos);
    context.Finish(5, "red", true);
    auto later = context.Begin(6, "next", {});
    Check(later.dump().find("base64") == std::string::npos && later[2]["content"] == "look");
    context.Finish(6, "", false);
    std::cout << "context calendar, history, cancellation and evidence checks passed\n";
}
