#pragma once

#include <chrono>
#include <functional>
#include <string>

#include "micoultra/aiui_event_dispatcher.hpp"

namespace flexiv::micoultra::detail {

/// Format board events and limit only diagnostic output, never business delivery.
class AiuiEventLogger {
  public:
    using Clock = std::chrono::steady_clock;
    using Sink = std::function<void(const char*, nlohmann::json)>;
    using Now = std::function<Clock::time_point()>;
    /// Borrow a short synchronous sink; the optional clock supports deterministic replay.
    explicit AiuiEventLogger(Sink sink, Now now = [] { return Clock::now(); }, bool limit_output = true);
    /// Register once before dispatch starts; this logger must outlive all dispatches.
    void SubscribeTo(AiuiEventDispatcher& dispatcher);

  private:
    /// Send one formatted event, applying only the relevant log throttle.
    void Log(const ConnectionEvent& event);
    void Log(const AsrResult& event);
    void Log(const FaceFrame& event);
    void Log(const ImageFrame& event);
    void Log(const TtsEvent& event);
    void Log(const PlaybackEvent& value);
    void Log(const VadEvent& event);
    void Log(const Diagnostic& event);
    Sink sink_;
    Now now_;
    Clock::time_point last_faces_, last_image_;
    bool last_faces_empty_ = true;
    bool limit_output_;
};

}  // namespace flexiv::micoultra::detail
