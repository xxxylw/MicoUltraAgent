#include "micoultra/robot_executor.hpp"
#include "micoultra/config.hpp"
#include <cmath>
#include <stdexcept>
#ifdef MICO_WITH_RDK
#include <flexiv/rdk/robot.hpp>
#endif
#ifdef MICO_WITH_AMR
#include <flexiv/amr/vendor/seer/seer_amr.h>
#endif

namespace flexiv::micoultra {
namespace {
class UnavailableAdapter final : public MotionAdapter {
    std::string reason_;
  public:
    explicit UnavailableAdapter(std::string reason) : reason_(std::move(reason)) {}
    MotionObservation Read() override { MotionObservation s; s.error = reason_; return s; }
    std::vector<std::string> Targets() override { return {}; }
    void Prepare() override { throw std::runtime_error(reason_); }
    bool Ready() override { return false; }
    void Start(const std::string&, const std::string&) override { throw std::runtime_error(reason_); }
    void Stop() override { throw std::runtime_error(reason_); }
};
#ifdef MICO_WITH_RDK
class RdkAdapter final : public MotionAdapter {
    std::string sn_, target_;
    std::unique_ptr<rdk::Robot> robot_;
    std::uint64_t epoch_ = 0;
    bool preparing_ = false, started_ = false, running_ = false, stopped_ = false;
  public:
    explicit RdkAdapter(const Config& cfg) : sn_(cfg.robot_sn) {}
    MotionObservation Read() override {
        if (!robot_) { robot_ = std::make_unique<rdk::Robot>(sn_, false); ++epoch_; }
        MotionObservation s;
        s.connected = robot_->connected(); s.epoch = epoch_;
        if (!s.connected) { robot_.reset(); return s; }
        s.fault = robot_->fault() || !robot_->estop_released();
        s.busy = robot_->busy();
        const auto states = robot_->states();
        bool have_velocity = false; s.moving = false;
        for (const auto& [group, state] : states) {
            (void)group;
            for (double speed : state.dq) {
                have_velocity = true;
                if (!std::isfinite(speed) || std::abs(speed) > 0.001) s.moving = true;
            }
        }
        if (!have_velocity) s.moving = true;
        running_ = running_ || (started_ && s.busy);
        s.target = target_;
        s.state = s.fault ? "failed" : s.busy ? "running" : stopped_ ? "cancelled" :
            started_ && running_ && robot_->plan_info().assigned_plan_name == target_ ? "succeeded" : "idle";
        s.sampled = std::chrono::steady_clock::now();
        return s;
    }
    std::vector<std::string> Targets() override { return robot_->plan_list(); }
    void Prepare() override {
        if (!preparing_) { preparing_ = true; robot_->ServoOn(); }
    }
    bool Ready() override { return robot_ && robot_->operational(); }
    void Start(const std::string& target, const std::string&) override {
        if (!robot_ || !robot_->connected() || robot_->busy() || robot_->fault())
            throw std::runtime_error("rdk_not_ready");
        robot_->SwitchMode(rdk::Mode::NRT_PLAN_EXECUTION);
        target_ = target; started_ = true; running_ = stopped_ = false;
        // The library waits for startup, not the full program. No continuation after disconnect.
        robot_->ExecutePlan(target, false, true);
        running_ = true; preparing_ = false;
    }
    void Stop() override {
        preparing_ = false;
        if (!robot_ || !robot_->connected()) throw std::runtime_error("rdk_disconnected");
        if (robot_->estop_released()) robot_->Stop();
        stopped_ = true; started_ = running_ = false;
    }
};
#endif
#ifdef MICO_WITH_AMR
class AmrAdapter final : public MotionAdapter {
    Config cfg_;
    std::unique_ptr<amr::seer::SeerAmrClient> client_;
    std::uint64_t epoch_ = 0;
    std::string target_, map_;
    bool started_ = false, running_ = false;
    std::string task_id_;
  public:
    explicit AmrAdapter(const Config& cfg) : cfg_(cfg) {}
    MotionObservation Read() override {
        if (!client_) {
            amr::seer::SeerAmrOptions options; options.host = cfg_.amr_host;
            options.auto_reconnect = false;
            options.time_out.connect_timeout_ms = 1000;
            options.time_out.send_timeout_ms = options.time_out.recv_timeout_ms = 500;
            client_ = std::make_unique<amr::seer::SeerAmrClient>(options); ++epoch_;
        }
        MotionObservation s; s.epoch = epoch_; s.connected = client_->IsConnected();
        if (!s.connected) { client_.reset(); return s; }
        try {
            const auto speed = client_->GetAmrSpeed();
            const auto nav = client_->GetNavigationStatus();
            const auto emergency = client_->GetEmergencyStatus();
            map_ = client_->GetAmrInfo().current_map;
            s.fault = emergency.emergency || emergency.driver_emc || emergency.soft_emc;
            s.moving = !speed.is_stop || !std::isfinite(speed.vx) || !std::isfinite(speed.vy) ||
                !std::isfinite(speed.w) || std::hypot(speed.vx, speed.vy) > 0.001 || std::abs(speed.w) > 0.001;
            // Unknown task codes and paused tasks stay busy.
            s.busy = nav.task_status != 0 && nav.task_status != 4 && nav.task_status != 5 && nav.task_status != 6;
            s.target = nav.target_id;
            running_ = running_ || (started_ && nav.target_id == target_ && nav.task_status == 2);
            bool task_completed = false;
            if (started_ && nav.task_status == 4) {
                const auto task = client_->GetTaskStatus();
                for (const auto& entry : task.task_states)
                    if (entry.task_id == task_id_ && entry.status == 4) task_completed = true;
            }
            const bool matches = started_ && nav.target_id == target_ && (running_ || task_completed);
            s.state = nav.task_status == 5 ? "failed" : nav.task_status == 6 ? "cancelled" :
                nav.task_status == 4 && matches ? "succeeded" : s.busy ? "running" : "idle";
            s.sampled = std::chrono::steady_clock::now(); return s;
        } catch (...) { client_.reset(); throw; }
    }
    // The SDK does not enumerate map stations. These are operator-configured IDs for a pinned map.
    std::vector<std::string> Targets() override { return map_ == cfg_.amr_map ? cfg_.amr_stations : std::vector<std::string>{}; }
    void Prepare() override {}
    bool Ready() override { return client_ && client_->IsConnected() && map_ == cfg_.amr_map; }
    void Start(const std::string& target, const std::string& id) override {
        if (!Ready()) throw std::runtime_error("amr_map_or_connection_changed");
        if (!client_->SeizeControl("mico_agent")) throw std::runtime_error("amr_control_denied");
        amr::seer::SeerPathNaviCommand cmd; cmd.id = target; cmd.task_id = id;
        target_ = target; task_id_ = id; started_ = true; running_ = false;
        if (!client_->ExecuteFixedPathNavigation(cmd)) throw std::runtime_error("amr_navigation_rejected");
    }
    void Stop() override {
        if (!client_ || !client_->IsConnected() || !client_->CancelNavigation())
            throw std::runtime_error("amr_stop_unconfirmed");
        started_ = false;
    }
};
#endif
}
std::unique_ptr<MotionAdapter> MakeRdkAdapter(const Config& cfg) {
#ifdef MICO_WITH_RDK
    return std::make_unique<RdkAdapter>(cfg);
#else
    (void)cfg; return std::make_unique<UnavailableAdapter>("rdk_sdk_not_built");
#endif
}
std::unique_ptr<MotionAdapter> MakeAmrAdapter(const Config& cfg) {
#ifdef MICO_WITH_AMR
    return std::make_unique<AmrAdapter>(cfg);
#else
    (void)cfg; return std::make_unique<UnavailableAdapter>("amr_sdk_not_built");
#endif
}
}  // namespace flexiv::micoultra
