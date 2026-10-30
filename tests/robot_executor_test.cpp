#include "micoultra/robot_executor.hpp"
#include "micoultra/config.hpp"
#include <atomic>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <thread>
using namespace flexiv::micoultra;
using namespace std::chrono_literals;
void Check(bool condition, const char* reason) { if (!condition) throw std::runtime_error(reason); }
struct Control {
    std::mutex mutex;
    MotionObservation observation;
    std::atomic<int> starts{0}, prepares{0}, stops{0};
    std::atomic<bool> ready{true}, fail_stop{false}, hold_stop{false}, fail_start{false};
    bool stale = false;
    Control() {
        observation.connected = true; observation.busy = observation.moving = observation.fault = false;
        observation.state = "idle"; observation.epoch = 1;
    }
    void Motion(bool busy, bool moving, std::string state = "running") {
        std::lock_guard lock(mutex); observation.busy = busy; observation.moving = moving; observation.state = std::move(state);
    }
};
class FakeAdapter final : public MotionAdapter {
    std::shared_ptr<Control> c_;
  public:
    explicit FakeAdapter(std::shared_ptr<Control> c) : c_(std::move(c)) {}
    MotionObservation Read() override {
        std::lock_guard lock(c_->mutex);
        auto s = c_->observation;
        s.sampled = std::chrono::steady_clock::now() - (c_->stale ? 2s : 0s); return s;
    }
    std::vector<std::string> Targets() override { return {"demo"}; }
    void Prepare() override { ++c_->prepares; }
    bool Ready() override { return c_->ready; }
    void Start(const std::string&, const std::string&) override {
        ++c_->starts;
        if (c_->fail_start) throw std::runtime_error("start_transport_lost");
        c_->Motion(true, true);
    }
    void Stop() override {
        ++c_->stops;
        if (c_->fail_stop) throw std::runtime_error("stop_transport_lost");
        if (!c_->hold_stop) c_->Motion(false, false, "cancelled");
    }
};
struct Fixture {
    boost::asio::io_context io;
    Config cfg;
    std::shared_ptr<Control> r = std::make_shared<Control>(), a = std::make_shared<Control>();
    std::vector<nlohmann::json> events;
    std::unique_ptr<RobotExecutor> executor;
    Fixture() {
        cfg.robot_mode = "simulated"; cfg.robot_poll_ms = 20; cfg.robot_stale_ms = 500;
        cfg.robot_timeout_ms = 1000; cfg.robot_plans = cfg.amr_stations = {"demo"};
        executor = std::make_unique<RobotExecutor>(io, cfg, std::make_unique<FakeAdapter>(r),
            std::make_unique<FakeAdapter>(a), [&](auto event) { events.push_back(std::move(event)); });
        executor->Start();
        Wait([&] { return executor->Snapshot()["rdk"]["connected"] == true; });
    }
    template<class Predicate> void Wait(Predicate predicate) {
        const auto end = std::chrono::steady_clock::now() + 2s;
        while (std::chrono::steady_clock::now() < end) {
            io.restart(); io.poll(); if (predicate()) return; std::this_thread::sleep_for(2ms);
        }
        throw std::runtime_error("condition timed out: " + executor->Snapshot().dump());
    }
    MotionRequest Request(std::string id = "task-1", MotionKind kind = MotionKind::Plan) {
        auto s = executor->Snapshot();
        return {std::move(id), "demo", kind, s["rdk"]["epoch"], s["amr"]["epoch"]};
    }
    void Settle() { const auto end = std::chrono::steady_clock::now() + 70ms; while (std::chrono::steady_clock::now() < end) { io.restart(); io.poll(); std::this_thread::sleep_for(2ms); } }
};
int main() {
    {
        Fixture f;
        Check(f.executor->Submit(f.Request())["ok"], "plan must be accepted");
        Check(!f.executor->Submit(f.Request("task-2", MotionKind::Navigation))["ok"].get<bool>(), "navigation raced reservation");
        f.Wait([&] { return f.r->starts == 1; });
        f.r->Motion(false, true, "succeeded"); f.Settle();
        Check(f.executor->Snapshot()["motion_reserved"], "terminal code ignored physical motion");
        f.r->Motion(false, false, "succeeded");
        f.Wait([&] { return !f.executor->Snapshot()["motion_reserved"].get<bool>(); });
        Check(f.executor->Snapshot()["task"]["state"] == "succeeded", "completion missing");
        Check(f.executor->Submit(f.Request())["error"] == "duplicate_task_id", "duplicate task replayed");
        Check(f.executor->Submit(f.Request("task-3", MotionKind::Navigation))["ok"], "stationary arm must allow navigation without pose input");
        f.Wait([&] { return f.a->starts == 1; });
    }
    {
        Fixture f;
        f.a->Motion(true, false); f.Settle();
        Check(!f.executor->Submit(f.Request())["ok"].get<bool>(), "paused navigation allowed plan");
        f.a->Motion(false, true, "idle"); f.Settle();
        Check(!f.executor->Submit(f.Request())["ok"].get<bool>(), "base speed ignored");
        f.a->Motion(false, false, "idle"); f.r->Motion(false, true, "idle"); f.Settle();
        Check(!f.executor->Submit(f.Request("nav", MotionKind::Navigation))["ok"].get<bool>(), "arm speed ignored");
        Check(f.r->starts == 0 && f.a->starts == 0, "rejected motion reached adapter");
    }
    {
        Fixture f; f.r->ready = false;
        Check(f.executor->Submit(f.Request())["ok"], "prepare reservation rejected");
        f.Wait([&] { return f.r->prepares > 0; });
        f.executor->RequestStop(); f.r->ready = true;
        f.Wait([&] { return f.executor->Snapshot()["task"]["state"] == "cancelled"; });
        Check(f.r->starts == 0, "cancelled preparation later started");
    }
    {
        Fixture f; f.r->hold_stop = true;
        f.executor->Submit(f.Request()); f.Wait([&] { return f.r->starts == 1; });
        f.executor->RequestStop(); f.Wait([&] { return f.r->stops > 0; }); f.Settle();
        Check(!f.executor->Submit(f.Request("nav", MotionKind::Navigation))["ok"].get<bool>(), "stop acceptance released moving arm");
        f.r->Motion(false, false, "cancelled");
        f.Wait([&] { return !f.executor->Snapshot()["motion_reserved"].get<bool>(); });
    }
    {
        Fixture f;
        { std::lock_guard lock(f.r->mutex); f.r->stale = true; }
        f.Settle();
        Check(!f.executor->Submit(f.Request("nav", MotionKind::Navigation))["ok"].get<bool>(), "stale arm allowed motion");
        { std::lock_guard lock(f.r->mutex); f.r->stale = false; }
        f.Settle(); auto request = f.Request(); ++request.amr_epoch;
        Check(!f.executor->Submit(request)["ok"].get<bool>(), "connection changed after confirmation");
        request = f.Request(); request.target = "not-allowed";
        Check(!f.executor->Submit(request)["ok"].get<bool>(), "unknown target accepted");
    }
    {
        Fixture f; f.r->fail_start = true; f.r->fail_stop = true;
        f.executor->Submit(f.Request());
        f.Wait([&] { return f.r->stops > 0; });
        Check(f.r->starts == 1, "start retried");
        Check(!f.executor->Submit(f.Request("nav", MotionKind::Navigation))["ok"].get<bool>(), "unconfirmed stop released lock");
        // A later explicit stop plus fresh stationary observations reconciles the lock.
        f.r->fail_stop = false; f.executor->RequestStop();
        f.Wait([&] { return !f.executor->Snapshot()["motion_reserved"].get<bool>(); });
    }
    {
        Fixture f; f.executor->RequestStop();
        f.Wait([&] { return f.executor->Snapshot()["task"].is_object() && f.executor->Snapshot()["task"]["state"] == "cancelled"; });
    }
    {
        Fixture f;
        f.executor->Submit(f.Request("nav", MotionKind::Navigation));
        f.Wait([&] { return f.a->starts == 1; });
        f.r->Motion(true, true); // An external controller moves the arm during our navigation.
        f.Wait([&] { return f.r->stops > 0 && f.a->stops > 0; });
        Check(f.r->starts == 0, "executor started arm while navigating");
    }
    {
        Fixture f;
        // Change the physical side without delivering another cache update to I/O.
        f.a->Motion(true, true);
        Check(f.executor->Submit(f.Request())["ok"], "fixture cache was unexpectedly refreshed");
        f.Wait([&] { return f.executor->Snapshot()["task"]["state"] == "failed"; });
        Check(f.r->starts == 0, "worker failed to revalidate before SDK dispatch");
    }
    std::cout << "Motion reservation, velocities, preparation cancellation, freshness and stop tests passed\n";
}
