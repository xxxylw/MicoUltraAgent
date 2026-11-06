#pragma once

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <boost/asio/io_context.hpp>
#include <nlohmann/json.hpp>
#include "micoultra/config.hpp"

namespace flexiv::micoultra {

/// Semantic presentation only; all calls use the shared I/O executor.
struct GazeTarget {
    double x = 0, y = 0;
    bool operator==(const GazeTarget&) const = default;
};
struct Presentation {
    std::string state = "error";
    std::string reason = "awaiting_board";
    std::string turn_id = "0";
    std::optional<GazeTarget> gaze = std::nullopt;
};

/// Serve latest presentation snapshots to RK clients; owns no dialogue decisions.
class DisplayClient {
  public:
    using Sink = std::function<void(const char*, nlohmann::json)>;
    DisplayClient(boost::asio::io_context& io, const Config& config, Sink sink);
    ~DisplayClient();
    /// Bind the configured endpoint; throws on bind failure, never retries silently.
    void Start();
    /// Replace the current snapshot, keeping only the newest unsent value per client.
    void Publish(Presentation presentation);
    /// Cancel accept, sockets and timers before releasing the I/O work guard.
    void Stop();
  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace flexiv::micoultra
