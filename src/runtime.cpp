#include "micoultra/runtime.hpp"
#include "micoultra/aiui_client.hpp"
#include "micoultra/io_context_runner.hpp"

#include <chrono>
#include <csignal>
#include <memory>
#include <type_traits>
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
    auto last_faces = started - std::chrono::seconds(1);
    auto last_image = last_faces;
    double max_loop_lag_ms = 0;
    bool last_faces_empty = true;
    auto event_handler = [&](const AiuiEvent& event) {
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            if constexpr (std::is_same_v<T, ConnectionEvent>) {
                log("board.connection", {{"channel", value.channel}, {"epoch", value.epoch},
                    {"ready", value.ready}, {"reason", value.reason}});
                // One-shot CLI commands are never replayed after reconnect.
                if (value.channel == "control" && value.ready && !command_attempted) {
                    command_attempted = true;
                    try {
                        if (options.tts) client->Speak(*options.tts);
                        else if (options.stop_tts) client->StopSpeech();
                    } catch (const std::exception&) { log("tts.submit_failed"); }
                }
            } else if constexpr (std::is_same_v<T, AsrResult>) {
                nlohmann::json fields{{"epoch", value.epoch}, {"session_id", value.session_id},
                    {"stream_id", value.stream_id}, {"text", value.text}};
                if (value.final) fields["final_reason"] = value.final_reason;
                log(value.final ? "asr.final" : "asr.partial", std::move(fields));
            } else if constexpr (std::is_same_v<T, FaceFrame>) {
                const auto now = std::chrono::steady_clock::now();
                // Business callbacks see every frame; only CLI face logs are rate-limited.
                if (now - last_faces < std::chrono::milliseconds(200) && value.faces.empty() == last_faces_empty) return;
                last_faces = now;
                last_faces_empty = value.faces.empty();
                nlohmann::json faces = nlohmann::json::array();
                for (const auto& face : value.faces) faces.push_back({
                    {"track_id", face.track_id}, {"box", {face.x, face.y, face.width, face.height}},
                    {"wakeup", face.wakeup}, {"quality", face.quality},
                    {"center_px", {face.center_x, face.center_y}},
                    {"offset_px", {face.offset_x_px, face.offset_y_px}},
                    {"offset_normalized", {face.offset_x_normalized, face.offset_y_normalized}}});
                log("faces.frame", {{"epoch", value.epoch}, {"frame_index", value.frame_index},
                    {"image_width", value.image_width}, {"image_height", value.image_height},
                    {"faces", faces}, {"coordinate_space", "image_right_down"}});
            } else if constexpr (std::is_same_v<T, ImageFrame>) {
                const auto now = std::chrono::steady_clock::now();
                if (now - last_image < std::chrono::seconds(1)) return;
                last_image = now;
                log("image.frame", {{"epoch", value.epoch}, {"bytes", value.bytes.size()},
                    {"width", value.width}, {"height", value.height}, {"format", value.format}});
            } else if constexpr (std::is_same_v<T, TtsEvent>) {
                log("tts.event", {{"phase", value.phase}, {"error", value.error}, {"command_id", value.command_id}});
            } else if constexpr (std::is_same_v<T, VadEvent>) {
                log("vad.event", {{"status", value.status}, {"face_id", value.face_id}});
            } else if constexpr (std::is_same_v<T, Diagnostic>) log(value.name.c_str(), value.fields);
        }, event);
    };
    if (!options.offline) client = std::make_unique<AiuiClient>(io, config, event_handler);
    auto stop = [&](const char* reason, int signal) {
        if (stopping) return;
        stopping = true;
        log("runtime.stopping", {{"reason", reason}, {"signal", signal}});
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
