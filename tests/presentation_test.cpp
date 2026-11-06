#include "micoultra/agent_runtime.hpp"
#include <stdexcept>
#include <iostream>
using namespace flexiv::micoultra;
void Check(bool value, const char* why) { if (!value) throw std::runtime_error(why); }
int main() {
    boost::asio::io_context io;
    Config cfg;
    AiuiClient board(io, cfg, [](const AiuiEvent&) {});
    ModelClient model(io, cfg);
    Presentation current;
    AgentRuntime agent(io, cfg, board, model, [](const char*, nlohmann::json) {}, nullptr, nullptr,
        [&](Presentation value) { current = std::move(value); });
    agent.OnConnection({"control",1,true,"test"});
    Check(current.state == "error", "Unknown playback must not look ready");
    agent.Command("confirm_idle", "");
    Check(current.state == "idle", "Confirmed idle was not presented");
    agent.OnRobotTask({{"state","preparing"}});
    Check(current.state == "idle", "Preparation was presented as real work");
    agent.OnRobotTask({{"state","running"}});
    Check(current.state == "working", "Real task start was not presented");
    agent.OnRobotTask({{"state","paused"}});
    Check(current.state == "working", "Paused work lost task ownership");
    agent.OnConnection({"control",1,false,"test"});
    Check(current.state == "error", "Connection fault failed to dominate work");
    agent.OnConnection({"control",2,true,"test"});
    agent.Command("confirm_idle", "");
    Check(current.state == "working", "Reconnect incorrectly cleared ongoing task");
    agent.OnRobotTask({{"state","failed"}});
    agent.Command("confirm_idle", "");
    Check(current.state == "error", "Audio confirmation cleared task error");
    agent.OnRobotTask({{"state","succeeded"}});
    Check(current.state == "idle", "Finished task did not release presentation");
    agent.Stop();
    io.poll();
    std::cout << "Presentation fact precedence passed\n";
}
