#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>
#include <boost/asio/io_context.hpp>
#include <nlohmann/json.hpp>

namespace flexiv::micoultra {

struct Config;
enum class MotionKind { Plan, Navigation };

/// One complete device observation. Unknown, stale or busy observations prohibit new motion.
struct MotionObservation {
    bool connected = false, busy = true, moving = true, fault = true;
    std::string state = "unknown", target, error;
    std::uint64_t epoch = 0;
    std::chrono::steady_clock::time_point sampled{};
};

/// Internal SDK seam. All methods run on one executor worker; no concurrent SDK access.
class MotionAdapter {
  public:
    virtual ~MotionAdapter() = default;
    virtual MotionObservation Read() = 0;
    virtual std::vector<std::string> Targets() = 0;
    virtual void Prepare() = 0;
    virtual bool Ready() = 0;
    virtual void Start(const std::string& target, const std::string& task_id) = 0;
    virtual void Stop() = 0;
};

struct MotionRequest {
    std::string task_id, target;
    MotionKind kind = MotionKind::Plan;
    std::uint64_t rdk_epoch = 0, amr_epoch = 0;
};

/// Own SDK adapters, a single motion reservation and a bounded command slot.
/// Public methods run on the shared I/O thread. SDK work never runs there.
class RobotExecutor {
  public:
    using Sink = std::function<void(nlohmann::json)>;
    RobotExecutor(boost::asio::io_context& io, const Config& config, Sink sink);
    RobotExecutor(boost::asio::io_context& io, const Config& config,
                  std::unique_ptr<MotionAdapter> rdk, std::unique_ptr<MotionAdapter> amr, Sink sink);
    ~RobotExecutor();
    /// Start read-only polling. No enabling, control seizure or motion on startup.
    void Start();
    /// Return cached status and allowed targets with freshness metadata.
    nlohmann::json Snapshot() const;
    /// Atomically reserve both devices, revalidate on worker, and never retry a motion command.
    nlohmann::json Submit(const MotionRequest& request);
    /// Invalidate a pending start immediately; the worker requests stop before other work.
    nlohmann::json RequestStop();
    /// Signal worker exit without blocking the I/O thread; destructor joins after I/O shutdown.
    void Shutdown();
  private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

std::unique_ptr<MotionAdapter> MakeRdkAdapter(const Config& config);
std::unique_ptr<MotionAdapter> MakeAmrAdapter(const Config& config);
}  // namespace flexiv::micoultra
