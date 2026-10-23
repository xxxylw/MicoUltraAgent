#pragma once

#include <exception>
#include <optional>
#include <thread>

#include <boost/asio/executor_work_guard.hpp>
#include <boost/asio/io_context.hpp>

namespace flexiv::micoultra {

/// Own one single-use I/O thread.
/// Post work after Start. Cancel operations on the worker, call ReleaseWork,
/// then Join on the owner. Keep operation owners alive until Join returns.
class IoContextRunner {
  public:
    /// Create the context and work guard without starting a thread.
    IoContextRunner();
    /// Stop and join as a fallback. Destroy only on the owner thread.
    ~IoContextRunner();
    /// Keep a single owner of the context and thread.
    IoContextRunner(const IoContextRunner&) = delete;
    /// Prevent shared thread ownership.
    IoContextRunner& operator=(const IoContextRunner&) = delete;
    /// Keep the object address stable for callbacks.
    IoContextRunner(IoContextRunner&&) = delete;
    /// Keep context ownership stable.
    IoContextRunner& operator=(IoContextRunner&&) = delete;

    /// Return the context used to schedule I/O work.
    boost::asio::io_context& Context();
    /// Start once on the owner thread; throw on repeated calls.
    void Start();
    /// Release the guard on the I/O thread so pending work can drain.
    void ReleaseWork();
    /// Join on the owner thread and rethrow worker failures.
    void Join();

  private:
    using WorkGuard = boost::asio::executor_work_guard<
        boost::asio::io_context::executor_type>;
    boost::asio::io_context io_;
    std::optional<WorkGuard> work_;
    std::thread thread_;
    std::exception_ptr exception_;
    bool started_ = false;
};

}  // namespace flexiv::micoultra
