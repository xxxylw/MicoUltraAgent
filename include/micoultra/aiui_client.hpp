#pragma once

#include <cstdint>
#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <variant>
#include <vector>

#include <boost/asio/io_context.hpp>
#include <nlohmann/json.hpp>

#include "micoultra/config.hpp"

namespace flexiv::micoultra {

struct ConnectionEvent {
    std::string channel;
    std::uint64_t epoch;
    bool ready;
    std::string reason;
};

struct AsrResult {
    std::uint64_t epoch;
    std::string session_id;
    std::string stream_id;
    std::string text;
    bool final;
    std::string final_reason;
};

struct FaceObservation {
    int track_id;
    int x, y, width, height;
    bool wakeup;
    int quality;
    double center_x, center_y;
    double offset_x_px, offset_y_px;
    double offset_x_normalized, offset_y_normalized;
};

struct FaceFrame {
    std::uint64_t epoch;
    std::int64_t frame_index;
    int image_width, image_height;
    std::vector<FaceObservation> faces;
    std::chrono::steady_clock::time_point received_at = std::chrono::steady_clock::now();
};

struct ImageFrame {
    std::uint64_t epoch;
    int width, height, format;
    std::vector<std::uint8_t> bytes;
    std::chrono::steady_clock::time_point received_at = std::chrono::steady_clock::now();
};

struct TtsEvent {
    std::string phase;
    int error;
    std::uint16_t command_id;
};

struct PlaybackEvent {
    std::uint64_t epoch;
    int status;
};

struct CommandAckEvent {
    std::uint64_t epoch;
    std::uint16_t command_id;
};

/// AIUI interaction state, never a direct player-idle observation.
struct EngineStateEvent {
    std::uint64_t epoch;
    int state;
};

struct VadEvent {
    std::string status;
    std::string face_id;
};

struct Diagnostic {
    std::string name;
    nlohmann::json fields;
};

using AiuiEvent = std::variant<ConnectionEvent, AsrResult, FaceFrame, ImageFrame,
                               TtsEvent, PlaybackEvent, CommandAckEvent, EngineStateEvent, VadEvent, Diagnostic>;

/// Own board connections; call methods on the I/O thread or before it starts.
/// Callbacks run on that thread and must not block. Keep the client until I/O drains.
class AiuiClient {
  public:
    using EventHandler = std::function<void(const AiuiEvent&)>;
    /// Create a client using the shared context and a short event callback.
    AiuiClient(boost::asio::io_context& io, Config config, EventHandler handler);
    /// Release client state after Stop and after cancellation callbacks drain.
    ~AiuiClient();
    /// Keep one owner of this client.
    AiuiClient(const AiuiClient&) = delete;
    /// Prevent shared ownership through copying.
    AiuiClient& operator=(const AiuiClient&) = delete;
    /// Start control and optional face connections; repeated calls are ignored.
    void Start();
    /// Cancel both connections and timers without sending new board commands.
    void Stop();
    /// Submit one text request when ready; throw if unavailable or full.
    std::uint16_t Speak(const std::string& text);
    /// Submit a stop request when ready; throw if unavailable or full.
    std::uint16_t StopSpeech();
    /// Recreate the vendor AIUI engine, discarding old speech and capture sessions.
    std::uint16_t ResetSpeechEngine();
    /// Query interaction state after reset; this is not an isSpeaking query.
    std::uint16_t QueryEngineState();
    /// Return counters without resetting them; use only on the I/O thread.
    nlohmann::json Statistics() const;

  private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace flexiv::micoultra
