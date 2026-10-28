#include "aiui_event_logger.hpp"

#include <utility>

namespace flexiv::micoultra::detail {

AiuiEventLogger::AiuiEventLogger(Sink sink, Now now, bool limit_output)
    : sink_(std::move(sink)), now_(std::move(now)),
      last_faces_(now_() - std::chrono::seconds(1)), last_image_(last_faces_), limit_output_(limit_output) {}

void AiuiEventLogger::SubscribeTo(AiuiEventDispatcher& dispatcher) {
    dispatcher.Subscribe<ConnectionEvent>([this](const ConnectionEvent& event) { Log(event); });
    dispatcher.Subscribe<AsrResult>([this](const AsrResult& event) { Log(event); });
    dispatcher.Subscribe<FaceFrame>([this](const FaceFrame& event) { Log(event); });
    dispatcher.Subscribe<ImageFrame>([this](const ImageFrame& event) { Log(event); });
    dispatcher.Subscribe<TtsEvent>([this](const TtsEvent& event) { Log(event); });
    dispatcher.Subscribe<PlaybackEvent>([this](const PlaybackEvent& event) { Log(event); });
    dispatcher.Subscribe<VadEvent>([this](const VadEvent& event) { Log(event); });
    dispatcher.Subscribe<Diagnostic>([this](const Diagnostic& event) { Log(event); });
}

void AiuiEventLogger::Log(const ConnectionEvent& value) {
    sink_("board.connection", {{"channel", value.channel}, {"epoch", value.epoch},
        {"ready", value.ready}, {"reason", value.reason}});
}

void AiuiEventLogger::Log(const AsrResult& value) {
    nlohmann::json fields{{"epoch", value.epoch}, {"session_id", value.session_id},
        {"stream_id", value.stream_id}, {"text", value.text}};
    if (value.final) fields["final_reason"] = value.final_reason;
    sink_(value.final ? "asr.final" : "asr.partial", std::move(fields));
}

void AiuiEventLogger::Log(const FaceFrame& value) {
    const auto now = now_();
    // Business callbacks see every frame; only CLI face logs are rate-limited.
    if (limit_output_ && now - last_faces_ < std::chrono::milliseconds(200) && value.faces.empty() == last_faces_empty_) return;
    last_faces_ = now;
    last_faces_empty_ = value.faces.empty();
    nlohmann::json faces = nlohmann::json::array();
    for (const auto& face : value.faces) faces.push_back({
        {"track_id", face.track_id}, {"box", {face.x, face.y, face.width, face.height}},
        {"wakeup", face.wakeup}, {"quality", face.quality},
        {"center_px", {face.center_x, face.center_y}},
        {"offset_px", {face.offset_x_px, face.offset_y_px}},
        {"offset_normalized", {face.offset_x_normalized, face.offset_y_normalized}}});
    sink_("faces.frame", {{"epoch", value.epoch}, {"frame_index", value.frame_index},
        {"image_width", value.image_width}, {"image_height", value.image_height},
        {"faces", faces}, {"coordinate_space", "image_right_down"}});
}

void AiuiEventLogger::Log(const ImageFrame& value) {
    const auto now = now_();
    if (limit_output_ && now - last_image_ < std::chrono::seconds(1)) return;
    last_image_ = now;
    sink_("image.frame", {{"epoch", value.epoch}, {"bytes", value.bytes.size()},
        {"width", value.width}, {"height", value.height}, {"format", value.format}});
}

void AiuiEventLogger::Log(const TtsEvent& value) {
    sink_("tts.event", {{"phase", value.phase}, {"error", value.error}, {"command_id", value.command_id}});
}

void AiuiEventLogger::Log(const PlaybackEvent& value) {
    sink_("playback.event", {{"epoch", value.epoch}, {"status", value.status}});
}

void AiuiEventLogger::Log(const VadEvent& value) {
    sink_("vad.event", {{"status", value.status}, {"face_id", value.face_id}});
}

void AiuiEventLogger::Log(const Diagnostic& value) {
    sink_(value.name.c_str(), value.fields);
}

}  // namespace flexiv::micoultra::detail
