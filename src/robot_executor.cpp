#include "micoultra/robot_executor.hpp"
#include "micoultra/config.hpp"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <deque>
#include <unordered_set>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <thread>
#include <boost/asio/post.hpp>

namespace flexiv::micoultra {
namespace {
using Clock = std::chrono::steady_clock;
class SimAdapter final : public MotionAdapter {
    MotionObservation state_;
    std::vector<std::string> targets_;
    Clock::time_point end_{};
  public:
    explicit SimAdapter(std::vector<std::string> targets) : targets_(std::move(targets)) {
        state_.connected = true; state_.busy = state_.moving = state_.fault = false;
        state_.state = "idle"; state_.epoch = 1;
    }
    MotionObservation Read() override {
        if (state_.busy && Clock::now() >= end_) {
            state_.busy = state_.moving = false; state_.state = "succeeded";
        }
        state_.sampled = Clock::now(); return state_;
    }
    std::vector<std::string> Targets() override { return targets_; }
    void Prepare() override {}
    bool Ready() override { return true; }
    void Start(const std::string& target, const std::string&) override {
        state_.target = target; state_.state = "running";
        state_.busy = state_.moving = true; end_ = Clock::now() + std::chrono::seconds(2);
    }
    void Stop() override { state_.busy = state_.moving = false; state_.state = "cancelled"; }
};
bool Fresh(const MotionObservation& s, int limit) {
    const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - s.sampled).count();
    return s.connected && !s.fault && s.state != "unknown" && age >= 0 && age <= limit;
}
bool Idle(const MotionObservation& s, int limit) { return Fresh(s, limit) && !s.busy && !s.moving; }
nlohmann::json Describe(const MotionObservation& s, int limit) {
    const auto age = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - s.sampled).count();
    return {{"connected", s.connected}, {"busy", s.busy}, {"moving", s.moving}, {"fault", s.fault},
        {"state", s.state}, {"target", s.target}, {"epoch", s.epoch}, {"fresh", Fresh(s, limit)},
        {"age_ms", s.sampled == Clock::time_point{} ? nlohmann::json(nullptr) : nlohmann::json(age)}, {"error", s.error}};
}
}

struct RobotExecutor::Impl : std::enable_shared_from_this<Impl> {
    boost::asio::io_context& io;
    Config cfg;
    Sink sink;
    std::unique_ptr<MotionAdapter> rdk, amr;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable cv;
    std::atomic<bool> exiting{false}, stop{false};
    std::atomic<std::uint64_t> revision{0};
    std::optional<MotionRequest> command;
    MotionObservation cached_rdk, cached_amr;
    std::vector<std::string> plans, stations;
    nlohmann::json task = nullptr;
    bool reserved = false;
    std::deque<std::string> seen_order;
    std::unordered_set<std::string> seen;
    Impl(boost::asio::io_context& context, const Config& config,
         std::unique_ptr<MotionAdapter> r, std::unique_ptr<MotionAdapter> a, Sink output)
        : io(context), cfg(config), sink(std::move(output)), rdk(std::move(r)), amr(std::move(a)) {}

    void Publish(MotionObservation r, MotionObservation a, std::vector<std::string> p,
                 std::vector<std::string> s, const nlohmann::json& current, bool held, std::uint64_t version) {
        auto weak = weak_from_this();
        boost::asio::post(io, [weak, r, a, p = std::move(p), s = std::move(s), current, held, version] {
            if (auto self = weak.lock(); self && !self->exiting) {
                self->cached_rdk = r; self->cached_amr = a;
                self->plans = p; self->stations = s;
                // A newly reserved command may not have been consumed by the worker yet.
                const bool pending = !self->task.is_null() && self->reserved && self->task.value("state", "") == "accepted";
                if (version == self->revision && (!pending || (!current.is_null() && current.value("task_id", "") == self->task.value("task_id", "")))) {
                    const bool changed = self->task != current;
                    self->task = current; self->reserved = held;
                    if (changed && !current.is_null()) self->sink(current);
                }
            }
        });
    }
    static MotionObservation Read(MotionAdapter& adapter) {
        try { return adapter.Read(); }
        catch (const std::exception& e) { MotionObservation s; s.error = std::string(e.what()).substr(0, 256); return s; }
    }
    std::vector<std::string> Allowed(MotionAdapter& adapter, const MotionObservation& obs,
                                     const std::vector<std::string>& allow) {
        if (!Fresh(obs, cfg.robot_stale_ms)) return {};
        try {
            auto actual = adapter.Targets(); std::vector<std::string> result;
            for (const auto& name : actual)
                if (std::find(allow.begin(), allow.end(), name) != allow.end()) result.push_back(name);
            return result;
        } catch (const std::exception&) { return {}; }
    }
    void Run() {
        std::optional<MotionRequest> active;
        nlohmann::json current = nullptr;
        bool dispatched = false, stopping = false, unknown = false, seen_running = false;
        auto deadline = Clock::now();
        while (!exiting) {
            std::uint64_t version;
            {
                std::lock_guard lock(mutex);
                version = revision;
                if (command) {
                    active = std::move(command); command.reset();
                    current = {{"event", "robot.task"}, {"task_id", active->task_id},
                        {"kind", active->kind == MotionKind::Plan ? "plan" : "navigation"},
                        {"target", active->target}, {"mode", cfg.robot_mode}, {"state", "preparing"}, {"reason", ""}};
                    dispatched = stopping = unknown = seen_running = false;
                    deadline = Clock::now() + std::chrono::milliseconds(cfg.robot_timeout_ms);
                }
            }
            auto r = Read(*rdk), a = Read(*amr);
            auto p = Allowed(*rdk, r, cfg.robot_plans), s = Allowed(*amr, a, cfg.amr_stations);
            const bool stop_requested = stop.exchange(false);
            if (stop_requested) {
                stopping = true; unknown = false;
                try { rdk->Stop(); } catch (const std::exception&) { unknown = true; }
                try { amr->Stop(); } catch (const std::exception&) { unknown = true; }
                if (!active) current = {{"event", "robot.task"}, {"task_id", "stop-" + std::to_string(version)}, {"mode", cfg.robot_mode}, {"state", "stopping"}};
                current["state"] = unknown ? "unknown" : "stopping";
                current["reason"] = unknown ? "stop_failed" : "stop_requested";
                // Stop acceptance does not prove physical rest; read again on the next iteration.
            } else if (stopping) {
                if (!unknown && Idle(r, cfg.robot_stale_ms) && Idle(a, cfg.robot_stale_ms)) {
                    current["state"] = "cancelled"; current["reason"] = "stationary_confirmed";
                    active.reset(); stopping = unknown = false;
                }
            } else if (active && !unknown) {
                auto& device = active->kind == MotionKind::Plan ? *rdk : *amr;
                const auto& own = active->kind == MotionKind::Plan ? r : a;
                const auto& other = active->kind == MotionKind::Plan ? a : r;
                const auto& targets = active->kind == MotionKind::Plan ? p : s;
                if (!Fresh(r, cfg.robot_stale_ms) || !Fresh(a, cfg.robot_stale_ms) ||
                    r.epoch != active->rdk_epoch || a.epoch != active->amr_epoch || !Idle(other, cfg.robot_stale_ms)) {
                    if (dispatched) {
                        unknown = true; current["state"] = "unknown"; current["reason"] = "interlock_lost";
                        stop = true;
                    } else { current["state"] = "failed"; current["reason"] = "interlock_rejected"; active.reset(); }
                } else if (Clock::now() >= deadline) {
                    current["state"] = "unknown"; current["reason"] = "task_timeout";
                    unknown = true; stop = true;
                } else if (!dispatched) {
                    if (!Idle(own, cfg.robot_stale_ms) || std::find(targets.begin(), targets.end(), active->target) == targets.end()) {
                        current["state"] = "failed"; current["reason"] = "target_or_device_unavailable"; active.reset();
                    } else {
                        try {
                            device.Prepare();
                            if (!stop && !exiting && device.Ready()) {
                                // Recheck both actual devices after preparation, before dispatch.
                                r = Read(*rdk); a = Read(*amr);
                                if (!Idle(r, cfg.robot_stale_ms) || !Idle(a, cfg.robot_stale_ms) ||
                                    r.epoch != active->rdk_epoch || a.epoch != active->amr_epoch)
                                    throw std::runtime_error("interlock_changed_before_dispatch");
                                if (!stop && !exiting) {
                                    dispatched = true; device.Start(active->target, active->task_id);
                                    current["state"] = "accepted_by_device";
                                }
                            }
                        } catch (const std::exception& e) {
                            current["reason"] = std::string(e.what()).substr(0, 256);
                            // Preparation can partly reach the controller even if its call throws.
                            unknown = true; current["state"] = "unknown"; stop = true;
                        }
                    }
                } else {
                    seen_running = seen_running || own.busy || own.moving || own.state == "running";
                    if (own.state == "failed" || own.state == "cancelled") {
                        current["state"] = own.state;
                        if (Idle(own, cfg.robot_stale_ms)) active.reset(); else { unknown = true; stop = true; }
                    } else if (own.state == "succeeded" && Idle(own, cfg.robot_stale_ms)) {
                        current["state"] = "succeeded"; active.reset();
                    } else if (seen_running && Idle(own, cfg.robot_stale_ms)) {
                        // Idle alone is not proof of successful completion.
                        current["state"] = "unknown"; current["reason"] = "completion_not_proven"; unknown = true;
                    } else if (seen_running) current["state"] = "running";
                }
            }
            Publish(r, a, std::move(p), std::move(s), current, active.has_value() || stopping || unknown, version);
            std::unique_lock lock(mutex);
            cv.wait_for(lock, std::chrono::milliseconds(cfg.robot_poll_ms), [&] { return exiting || stop || command.has_value(); });
        }
        // Never restart on shutdown; issue independent best-effort stops for an owned task.
        if (active || stopping || unknown) {
            try { rdk->Stop(); } catch (const std::exception&) {}
            try { amr->Stop(); } catch (const std::exception&) {}
        }
    }
};

RobotExecutor::RobotExecutor(boost::asio::io_context& io, const Config& cfg, Sink sink)
    : RobotExecutor(io, cfg,
        cfg.robot_mode == "simulated" ? std::unique_ptr<MotionAdapter>(std::make_unique<SimAdapter>(cfg.robot_plans)) : MakeRdkAdapter(cfg),
        cfg.robot_mode == "simulated" ? std::unique_ptr<MotionAdapter>(std::make_unique<SimAdapter>(cfg.amr_stations)) : MakeAmrAdapter(cfg), std::move(sink)) {}
RobotExecutor::RobotExecutor(boost::asio::io_context& io, const Config& cfg,
    std::unique_ptr<MotionAdapter> r, std::unique_ptr<MotionAdapter> a, Sink sink)
    : impl_(std::make_shared<Impl>(io, cfg, std::move(r), std::move(a), std::move(sink))) {}
RobotExecutor::~RobotExecutor() { Shutdown(); if (impl_->worker.joinable()) impl_->worker.join(); }
void RobotExecutor::Start() {
    if (impl_->worker.joinable()) throw std::logic_error("executor already started");
    impl_->worker = std::thread([self = impl_] { self->Run(); });
}
nlohmann::json RobotExecutor::Snapshot() const {
    return {{"mode", impl_->cfg.robot_mode}, {"rdk", Describe(impl_->cached_rdk, impl_->cfg.robot_stale_ms)},
        {"amr", Describe(impl_->cached_amr, impl_->cfg.robot_stale_ms)}, {"motion_reserved", impl_->reserved},
        {"plans", impl_->plans}, {"stations", impl_->stations}, {"task", impl_->task}};
}
nlohmann::json RobotExecutor::Submit(const MotionRequest& req) {
    if (impl_->exiting || impl_->reserved) return {{"ok", false}, {"error", "motion_busy"}};
    if (impl_->seen.contains(req.task_id)) return {{"ok", false}, {"error", "duplicate_task_id"}};
    if (req.task_id.empty() || req.target.empty()) return {{"ok", false}, {"error", "invalid_request"}};
    const auto& names = req.kind == MotionKind::Plan ? impl_->plans : impl_->stations;
    if (std::find(names.begin(), names.end(), req.target) == names.end()) return {{"ok", false}, {"error", "target_not_allowed"}};
    if (!Idle(impl_->cached_rdk, impl_->cfg.robot_stale_ms) || !Idle(impl_->cached_amr, impl_->cfg.robot_stale_ms) ||
        req.rdk_epoch != impl_->cached_rdk.epoch || req.amr_epoch != impl_->cached_amr.epoch)
        return {{"ok", false}, {"error", "interlock_rejected"}};
    impl_->reserved = true;
    impl_->seen.insert(req.task_id); impl_->seen_order.push_back(req.task_id);
    if (impl_->seen_order.size() > 256) { impl_->seen.erase(impl_->seen_order.front()); impl_->seen_order.pop_front(); }
    impl_->task = {{"event", "robot.task"}, {"task_id", req.task_id}, {"target", req.target},
        {"kind", req.kind == MotionKind::Plan ? "plan" : "navigation"}, {"mode", impl_->cfg.robot_mode}, {"state", "accepted"}, {"reason", ""}};
    { std::lock_guard lock(impl_->mutex); ++impl_->revision; impl_->command = req; }
    impl_->cv.notify_one(); impl_->sink(impl_->task);
    return {{"ok", true}, {"task_id", req.task_id}, {"mode", impl_->cfg.robot_mode}, {"state", "accepted"}};
}
nlohmann::json RobotExecutor::RequestStop() {
    if (impl_->exiting) return {{"ok", false}, {"error", "executor_stopped"}};
    impl_->reserved = true; ++impl_->revision; impl_->stop = true; impl_->cv.notify_one();
    return {{"ok", true}, {"mode", impl_->cfg.robot_mode}, {"state", "stop_requested"}};
}
void RobotExecutor::Shutdown() { impl_->exiting = true; impl_->cv.notify_one(); }
}  // namespace flexiv::micoultra
