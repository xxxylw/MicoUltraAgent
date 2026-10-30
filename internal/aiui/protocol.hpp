#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#include <deque>

#include <nlohmann/json.hpp>
#include "micoultra/aiui_client.hpp"

namespace flexiv::micoultra::detail {

using Bytes = std::vector<std::uint8_t>;
struct Frame {
    std::uint8_t type;
    std::uint16_t id;
    std::size_t payload_size;
    Bytes payload;
};

/// Encode either control or video framing, including the channel checksum.
Bytes EncodeFrame(bool video, std::uint8_t type, std::uint16_t id,
                  std::span<const std::uint8_t> payload);
/// Decode UTF-8 JSON or bounded GZIP JSON; throw on invalid or oversized data.
nlohmann::json DecodeJson(const Bytes& payload);

class FrameDecoder {
  public:
    /// Choose framing and whether image payloads are retained.
    FrameDecoder(bool video, bool images);
    /// Consume a bounded network chunk and report valid frames in order.
    void Feed(std::span<const std::uint8_t> bytes,
              const std::function<void(Frame&&)>& on_frame,
              const std::function<void()>& on_bad_checksum);
    /// Report whether a partial frame is waiting for more data.
    bool Partial() const;

  private:
    /// Clear only the frame being assembled.
    void Reset();
    bool video_, images_;
    Bytes header_, payload_;
    std::size_t remaining_ = 0, length_ = 0;
    std::uint16_t id_ = 0;
    std::uint8_t type_ = 0, checksum_ = 0;
    bool body_ = false, keep_ = true;
};

class AsrAssembler {
  public:
    using Clock = std::chrono::steady_clock;
    explicit AsrAssembler(int text_idle_ms = 700) : text_idle_ms_(text_idle_ms) {}
    /// Merge one iat result into a bounded session and emit Partial/Final once.
    std::optional<AsrResult> Accept(std::uint64_t epoch, const nlohmann::json& result,
                                    Clock::time_point now = Clock::now());
    /// Finalize sessions with no accepted ASR update for the configured interval.
    std::vector<AsrResult> Expire(Clock::time_point now);
    /// Return the earliest pending text-inactivity deadline.
    std::optional<Clock::time_point> NextDeadline() const;
    /// Discard all sessions on connection change.
    void Reset();
  private:
    struct Session {
        std::map<int, std::string> parts;
        std::unordered_set<int> replaced;
        std::uint64_t touched = 0;
        Clock::time_point deadline;
        AsrResult latest;
    };
    /// Remember completed sessions so late board results cannot emit again.
    void Complete(const std::string& key);
    std::unordered_map<std::string, Session> active_;
    std::unordered_set<std::string> complete_;
    std::deque<std::string> complete_order_;
    std::uint64_t tick_ = 0;
    int text_idle_ms_;
};

/// Validate face metadata and compute image-space errors, not motor angles.
FaceFrame ParseFaces(std::uint64_t epoch, int width, int height,
                     const nlohmann::json& data);

}  // namespace flexiv::micoultra::detail
