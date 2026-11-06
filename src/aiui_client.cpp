#include "micoultra/aiui_client.hpp"
#include "aiui/channel.hpp"

#include <stdexcept>
#include <utility>

namespace flexiv::micoultra {

class AiuiClient::Impl {
  public:
    Impl(boost::asio::io_context& io, Config config, EventHandler handler)
        : config_(std::move(config)), handler_(std::move(handler)), assembler_(config_.asr_text_idle_ms), asr_timer_(io) {
        auto state = [this](ConnectionEvent event) {
            if (event.channel == "control") { asr_timer_.cancel(); assembler_.Reset(); }
            else { width_ = height_ = 0; format_ = -1; }
            handler_(event);
        };
        auto report = [this](Diagnostic event) { handler_(event); };
        control_ = std::make_shared<detail::Channel>(io, config_, false,
            [this](std::uint64_t epoch, detail::Frame&& frame) { OnControl(epoch, frame); }, state, report,
            [this](CommandAckEvent event) { handler_(event); });
        video_ = std::make_shared<detail::Channel>(io, config_, true,
            [this](std::uint64_t epoch, detail::Frame&& frame) { OnVideo(epoch, std::move(frame)); }, state, report);
    }

    void ScheduleAsrDeadline() {
        asr_timer_.cancel();
        const auto next = assembler_.NextDeadline();
        if (!next) return;
        asr_timer_.expires_at(*next);
        asr_timer_.async_wait([this](const boost::system::error_code& error) {
            if (error) return;
            for (const auto& result : assembler_.Expire(detail::AsrAssembler::Clock::now())) {
                ++asr_events_;
                handler_(result);
            }
            ScheduleAsrDeadline();
        });
    }

    void OnControl(std::uint64_t epoch, const detail::Frame& frame) {
        if (frame.type != 4) return;
        std::vector<AiuiEvent> events;
        auto emit = [&](AiuiEvent event) { events.push_back(std::move(event)); };
        try {
            auto parse = [&] {
                auto data = detail::DecodeJson(frame.payload);
                const auto type = data.value("type", std::string{});
                if (type == "tts_event") {
                    const auto& content = data.at("content");
                    const int event = content.at("eventType").get<int>();
                    if (event != 0 && event != 1) {
                        emit(Diagnostic{"tts.unknown_event", {{"event_type", event}}});
                        return;
                    }
                    emit(TtsEvent{event == 0 ? "synthesis_started" : "synthesis_ended",
                                      content.value("error", 0), 0});
                } else if (type == "aiui_event") {
                    const auto& content = data.at("content");
                    const auto event = content.at("eventType").get<int>();
                    if (event == 15) emit(PlaybackEvent{epoch, content.value("arg1", 0)});
                    if (event == 3) emit(EngineStateEvent{epoch, content.at("arg1").get<int>()});
                    if (event != 1) {
                        emit(Diagnostic{"board.event", {{"event_type", event}, {"epoch", epoch},
                            {"arg1", content.value("arg1", 0)}, {"arg2", content.value("arg2", 0)}}});
                        return;
                    }
                    auto info = content.at("info");
                    if (info.is_string()) info = nlohmann::json::parse(info.get<std::string>());
                    for (const auto& part : info.at("data")) {
                        const auto& params = part.at("params");
                        const auto sub = params.value("sub", std::string{});
                        if (sub == "iat") {
                            auto result = assembler_.Accept(epoch, content.at("result"));
                            if (result) { ++asr_events_; emit(*result); }
                            ScheduleAsrDeadline();
                        } else if (sub == "vad") {
                            const auto as_string = [](const nlohmann::json& value) {
                                return value.is_string() ? value.get<std::string>() : value.dump();
                            };
                            emit(VadEvent{as_string(params.value("status", nlohmann::json(""))),
                                              as_string(params.value("faceId", nlohmann::json("")))});
                        } else {
                            const auto result = content.value("result", nlohmann::json{}).dump(-1, ' ', true);
                            emit(Diagnostic{"board.result", {{"epoch", epoch}, {"sub", sub},
                                {"result_bytes", result.size()},
                                {"result_preview", result.substr(0, 4096)},
                                {"truncated", result.size() > 4096}}});
                        }
                    }
                }
            };
            parse();
        } catch (const std::exception&) {
            ++parse_errors_;
            emit(Diagnostic{"protocol.payload_error", {{"channel", "control"}, {"epoch", epoch}}});
        }
        for (const auto& event : events) handler_(event);
    }

    void OnVideo(std::uint64_t epoch, detail::Frame&& frame) {
        std::vector<AiuiEvent> events;
        auto emit = [&](AiuiEvent event) { events.push_back(std::move(event)); };
        try {
            if (frame.type == 7) {
                const auto data = detail::DecodeJson(frame.payload);
                const auto w = data.at("width").get<int>(), h = data.at("height").get<int>();
                const auto format = data.at("format").get<int>();
                if (w <= 0 || h <= 0 || w > 8192 || h > 8192 || (format != 0 && format != 1))
                    throw std::runtime_error("invalid image format");
                width_ = w; height_ = h; format_ = format;
                emit(Diagnostic{"faces.format", {{"width", w}, {"height", h}, {"format", format}}});
            } else if (frame.type == 9 || frame.type == 11) {
                auto faces = detail::ParseFaces(epoch, width_, height_, detail::DecodeJson(frame.payload));
                ++face_events_;
                emit(std::move(faces));
            } else if (frame.type == 8 && config_.receive_images) {
                emit(ImageFrame{epoch, width_, height_, format_, std::move(frame.payload)});
            }
        } catch (const std::exception&) {
            ++parse_errors_;
            emit(Diagnostic{"protocol.payload_error", {{"channel", "faces"}, {"epoch", epoch}}});
        }
        for (const auto& event : events) handler_(event);
    }

    Config config_;
    EventHandler handler_;
    std::shared_ptr<detail::Channel> control_, video_;
    detail::AsrAssembler assembler_;
    boost::asio::steady_timer asr_timer_;
    int width_ = 0, height_ = 0, format_ = -1;
    std::uint64_t asr_events_ = 0, face_events_ = 0, parse_errors_ = 0;
};

AiuiClient::AiuiClient(boost::asio::io_context& io, Config config, EventHandler handler)
    : impl_(std::make_unique<Impl>(io, std::move(config), std::move(handler))) {}
AiuiClient::~AiuiClient() = default;

void AiuiClient::Start() {
    impl_->control_->Start();
    if (impl_->config_.faces_enabled) impl_->video_->Start();
}

void AiuiClient::Stop() {
    impl_->asr_timer_.cancel();
    impl_->control_->Stop();
    impl_->video_->Stop();
    impl_->assembler_.Reset();
}

std::uint16_t AiuiClient::Speak(const std::string& text) {
    if (text.empty() || text.size() > 16000) throw std::invalid_argument("TTS text must contain 1..16000 bytes");
    nlohmann::json parameters{{"speed", std::to_string(impl_->config_.tts_speed)},
        {"volume", std::to_string(impl_->config_.tts_volume)}};
    if (!impl_->config_.tts_vcn.empty()) parameters["vcn"] = impl_->config_.tts_vcn;
    auto id = impl_->control_->Command({{"type", "tts"},
        {"content", {{"action", "start"}, {"text", text}, {"parameters", std::move(parameters)}}}});
    impl_->handler_(TtsEvent{"submitted", 0, id});
    return id;
}

std::uint16_t AiuiClient::StopSpeech() {
    auto id = impl_->control_->Command({{"type", "tts"}, {"content", {{"action", "stop"}}}});
    impl_->handler_(TtsEvent{"stop_submitted", 0, id});
    return id;
}

nlohmann::json AiuiClient::Statistics() const {
    return {{"control", impl_->control_->Statistics()}, {"faces", impl_->video_->Statistics()},
        {"asr_events", impl_->asr_events_}, {"face_events", impl_->face_events_}, {"parse_errors", impl_->parse_errors_}};
}

std::uint16_t AiuiClient::ResetSpeechEngine() {
    return impl_->control_->Command({{"type", "aiui_msg"},
        {"content", {{"msg_type", 4}, {"arg1", 0}, {"arg2", 0}, {"params", ""}}}});
}

std::uint16_t AiuiClient::QueryEngineState() {
    return impl_->control_->Command({{"type", "aiui_msg"},
        {"content", {{"msg_type", 1}, {"arg1", 0}, {"arg2", 0}, {"params", ""}}}});
}

}  // namespace flexiv::micoultra
