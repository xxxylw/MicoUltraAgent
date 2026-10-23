#include "micoultra/runtime.hpp"
#include "micoultra/io_context_runner.hpp"

#include <chrono>
#include <csignal>
#include <memory>
#include <utility>

#include <boost/asio.hpp>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

namespace flexiv::micoultra {

int run(const Config& config, std::optional<int> run_for_ms) {
    // Use JSON Lines and a steady clock for elapsed time.
    auto sink = std::make_shared<spdlog::sinks::stderr_color_sink_mt>();
    sink->set_color_mode(spdlog::color_mode::never);
    auto logger = std::make_shared<spdlog::logger>("runtime", sink);
    logger->set_pattern("%v");
    logger->set_level(spdlog::level::from_str(config.log_level));
    const auto started = std::chrono::steady_clock::now();
    // Add common fields to each runtime event.
    auto log = [&](const char* event, nlohmann::json fields = nlohmann::json::object()) {
        fields["event"] = event;
        fields["level"] = "info";
        fields["elapsed_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started).count();
        logger->info("{}", fields.dump());
    };
    // Keep the context alive while signals and timers use it.
    IoContextRunner runner;
    auto& io = runner.Context();
    boost::asio::signal_set signals(io, SIGINT, SIGTERM);
    boost::asio::steady_timer timer(io);
    bool stopping = false;
    // Handle competing stop requests once, on the I/O thread.
    auto stop = [&](const char* reason, int signal) {
        if (stopping) return;
        stopping = true;
        log("runtime.stopping", {{"reason", reason}, {"signal", signal}});
        // Cancel operations before releasing the guard so callbacks can drain.
        signals.cancel();
        timer.cancel();
        runner.ReleaseWork();
    };
    // Register signals before starting the worker.
    signals.async_wait([&](const boost::system::error_code& error, int signal) {
        if (!error) stop("signal", signal);
    });
    // With no duration, wait for a shutdown signal.
    if (run_for_ms) {
        timer.expires_after(std::chrono::milliseconds(*run_for_ms));
        timer.async_wait([&](const boost::system::error_code& error) {
            if (!error) stop("duration", 0);
        });
    }
    log("runtime.started", {{"stage", 1}, {"board_connected", false}, {"config", describe(config)}});
    // Run callbacks on the worker; keep lifecycle control on the owner thread.
    runner.Start();
    // Keep captured objects alive until callbacks finish.
    runner.Join();
    log("runtime.stopped");
    logger->flush();
    return 0;
}

}  // namespace flexiv::micoultra
