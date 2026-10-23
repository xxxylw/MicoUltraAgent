#include "micoultra/io_context_runner.hpp"

#include <stdexcept>

namespace flexiv::micoultra {

IoContextRunner::IoContextRunner() : work_(boost::asio::make_work_guard(io_)) {}

IoContextRunner::~IoContextRunner() {
    // Emergency fallback: stop() may skip pending cancellation callbacks.
    io_.stop();
    if (thread_.joinable()) thread_.join();
}

boost::asio::io_context& IoContextRunner::Context() {
    return io_;
}

void IoContextRunner::Start() {
    if (started_) throw std::logic_error("IoContextRunner is single-use");
    thread_ = std::thread([this] {
        try {
            io_.run();
        } catch (...) {
            // Save worker failures and rethrow them after Join.
            exception_ = std::current_exception();
            io_.stop();
        }
    });
    started_ = true;
}

void IoContextRunner::ReleaseWork() {
    if (!io_.get_executor().running_in_this_thread()) {
        throw std::logic_error("ReleaseWork must run on the I/O thread");
    }
    work_.reset();
}

void IoContextRunner::Join() {
    // Check the executor before touching thread_ to prevent self-join.
    if (io_.get_executor().running_in_this_thread()) {
        throw std::logic_error("cannot join the I/O thread from itself");
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    if (exception_) std::rethrow_exception(exception_);
}

}  // namespace flexiv::micoultra
