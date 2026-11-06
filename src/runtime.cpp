#include "micoultra/runtime.hpp"
#include "micoultra/display_client.hpp"
#include "micoultra/knowledge_base.hpp"
#include "micoultra/model_client.hpp"
#include "micoultra/agent_runtime.hpp"
#include "micoultra/aiui_client.hpp"
#include "micoultra/io_context_runner.hpp"
#include "micoultra/aiui_event_dispatcher.hpp"
#include "aiui_event_logger.hpp"
#include "web/stdio_bridge.hpp"

#include <chrono>
#include <csignal>
#include <memory>
#include <utility>

#include <boost/asio.hpp>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace flexiv::micoultra {

int run(const Options& options) {
    const auto& config = options.config;
    auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    sink->set_color_mode(spdlog::color_mode::never);
    auto logger = std::make_shared<spdlog::logger>("runtime", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::from_str(config.log_level));
    const auto started = std::chrono::steady_clock::now();
    auto log = [&](const char* event, nlohmann::json fields = nlohmann::json::object()) {
        fields["event"] = event;
        fields["level"] = "info";
        fields["elapsed_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        logger->info("{}", fields.dump());
    };
    IoContextRunner runner;
    auto& io = runner.Context();
    boost::asio::signal_set signals(io, SIGINT, SIGTERM);
    boost::asio::steady_timer timer(io), metrics_timer(io);
    bool stopping = false, command_attempted = false;
    std::unique_ptr<AiuiClient> client;
    std::unique_ptr<ModelClient> model;
    std::unique_ptr<RobotExecutor> robot;
    std::unique_ptr<KnowledgeBase> knowledge;
    std::unique_ptr<AgentRuntime> agent;
    std::unique_ptr<DisplayClient> display;
    if (config.display_enabled) {
        display = std::make_unique<DisplayClient>(io, config, log);
        if (options.offline) display->Publish({"idle", "offline_preview", "0"});
        try { display->Start(); }
        catch (const std::exception& error) {
            log("display.unavailable", {{"error", error.what()}});
            display.reset();
        }
    }
    double max_loop_lag_ms = 0;
    AiuiEventDispatcher dispatcher;
    detail::AiuiEventLogger event_logger(log);
    event_logger.SubscribeTo(dispatcher);
    std::uint64_t control_epoch = 0;
    bool control_ready = false;
    dispatcher.Subscribe<ConnectionEvent>([&](const ConnectionEvent& event) {
        if (event.channel == "control") {
            control_epoch = event.epoch;
            control_ready = event.ready;
        }
        if (event.channel != "control" || !event.ready || command_attempted) return;
        command_attempted = true;
        const auto epoch = event.epoch;
        // Speak emits a submitted event synchronously; defer it until dispatch completes.
        boost::asio::post(io, [&, epoch] {
            if (stopping || !client || control_epoch != epoch || !control_ready) return;
            if (options.tts) client->Speak(*options.tts);
            else if (options.stop_tts) client->StopSpeech();
        });
    });
    std::unique_ptr<detail::StdioBridge> web_bridge;
    if (options.web_stdio) {
        web_bridge = std::make_unique<detail::StdioBridge>(io, [&](const nlohmann::json& command) {
            const auto action = command.at("action").get<std::string>();
            if (stopping || !client || !control_ready) throw std::runtime_error("board unavailable");
            if (agent && (config.llm_enabled || action == "confirm_idle"))
                return agent->Command(action, command.value("text", std::string{}));
            std::uint16_t id;
            if (action == "speak") id = client->Speak(command.at("text").get<std::string>());
            else if (action == "stop") id = client->StopSpeech();
            else throw std::invalid_argument("unknown web command");
            return nlohmann::json{{"command_id", id}};
        });
        web_bridge->Start(dispatcher);
    }
    auto event_handler = [&](const AiuiEvent& event) { dispatcher.Dispatch(event); };
    if (!options.offline) client = std::make_unique<AiuiClient>(io, config, event_handler);
    if (client) {
        if (config.robot_mode != "disabled") {
            robot = std::make_unique<RobotExecutor>(io, config, [&](nlohmann::json task) {
                if (stopping) return;
                if (agent) agent->OnRobotTask(task);
                dispatcher.Dispatch(Diagnostic{"robot.task", std::move(task)});
            });
            robot->Start();
        }
        if (!config.knowledge_directory.empty()) {
            knowledge = std::make_unique<KnowledgeBase>(config.knowledge_directory);
            log("knowledge.loaded", {{"documents", knowledge->Size()}});
        }
        model = std::make_unique<ModelClient>(io, config);
        agent = std::make_unique<AgentRuntime>(io, config, *client, *model,
            [&](const char* name, nlohmann::json fields) { dispatcher.Dispatch(Diagnostic{name, std::move(fields)}); }, robot.get(), knowledge.get(),
            [&](Presentation value) { if (display) display->Publish(std::move(value)); });
        dispatcher.Subscribe<AsrResult>([&](const AsrResult& e) {
            const auto image = e.final ? agent->QuestionImage() : nullptr;
            boost::asio::post(io, [&, e, image] { if (!stopping) agent->OnAsr(e, image); });
        });
        dispatcher.Subscribe<ConnectionEvent>([&](const ConnectionEvent& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnConnection(e); });
        });
        dispatcher.Subscribe<PlaybackEvent>([&](const PlaybackEvent& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnPlayback(e); });
        });
        dispatcher.Subscribe<CommandAckEvent>([&](const CommandAckEvent& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnCommandAck(e); });
        });
        dispatcher.Subscribe<EngineStateEvent>([&](const EngineStateEvent& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnEngineState(e); });
        });
        dispatcher.Subscribe<ImageFrame>([&](const ImageFrame& e) {
            if (!stopping) agent->OnImage(e);
        });
        dispatcher.Subscribe<FaceFrame>([&](const FaceFrame& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnFaces(e); });
        });
        dispatcher.Subscribe<TtsEvent>([&](const TtsEvent& e) {
            boost::asio::post(io, [&, e] { if (!stopping) agent->OnTts(e); });
        });
    }
    auto stop = [&](const char* reason, int signal) {
        if (stopping) return;
        stopping = true;
        log("runtime.stopping", {{"reason", reason}, {"signal", signal}});
        if (agent) agent->Stop();
        if (display) display->Stop();
        if (robot) robot->Shutdown();
        if (web_bridge) web_bridge->Stop();
        signals.cancel();
        timer.cancel();
        metrics_timer.cancel();
        if (client) {
            client->Stop();
            log("board.statistics", client->Statistics());
        }
        runner.ReleaseWork();
    };
    signals.async_wait([&](const boost::system::error_code& error, int signal) {
        if (!error) stop("signal", signal);
    });
    if (options.run_for_ms) {
        timer.expires_after(std::chrono::milliseconds(*options.run_for_ms));
        timer.async_wait([&](const boost::system::error_code& error) {
            if (!error) stop("duration", 0);
        });
    }
    std::function<void()> schedule_metrics;
    schedule_metrics = [&] {
        if (stopping || !client) return;
        const auto expected = std::chrono::steady_clock::now() + std::chrono::seconds(1);
        metrics_timer.expires_at(expected);
        metrics_timer.async_wait([&, expected](const boost::system::error_code& error) {
            if (error || stopping) return;
            const auto lag = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - expected).count();
            max_loop_lag_ms = std::max(max_loop_lag_ms, lag);
            log("runtime.metrics", {{"loop_lag_ms", lag}, {"max_loop_lag_ms", max_loop_lag_ms}});
            schedule_metrics();
        });
    };
    log("runtime.started", {{"stage", 2}, {"board_connected", false},
        {"offline", options.offline}, {"config", describe(config)}});
    boost::asio::post(io, [&] {
        if (stopping || !client) return;
        client->Start();
        schedule_metrics();
    });
    runner.Start();
    runner.Join();
    log("runtime.stopped");
    logger->flush();
    return 0;
}

}  // namespace flexiv::micoultra
