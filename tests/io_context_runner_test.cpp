#include "micoultra/io_context_runner.hpp"

#include <chrono>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

#include <boost/asio/post.hpp>
#include <boost/asio/steady_timer.hpp>

namespace {
void require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
}

int main() {
    try {
        // Join must wait for the timer cancellation callback.
        {
            flexiv::micoultra::IoContextRunner runner;
            boost::asio::steady_timer timer(runner.Context());
            std::promise<std::thread::id> callback_thread;
            auto callback = callback_thread.get_future();
            bool cancelled = false;
            timer.expires_after(std::chrono::hours(1));
            timer.async_wait([&](const boost::system::error_code& error) {
                cancelled = error == boost::asio::error::operation_aborted;
            });
            runner.Start();
            // The guard keeps the worker alive until this task is posted.
            boost::asio::post(runner.Context(), [&] {
                callback_thread.set_value(std::this_thread::get_id());
                timer.cancel();
                runner.ReleaseWork();
            });
            require(callback.wait_for(std::chrono::seconds(2)) == std::future_status::ready,
                    "callback did not run");
            require(callback.get() != std::this_thread::get_id(), "I/O ran on caller thread");
            runner.Join();
            runner.Join();
            require(cancelled, "cancellation handler was not drained before Join");
            bool rejected = false;
            try { runner.Start(); } catch (const std::logic_error&) { rejected = true; }
            require(rejected, "single-use runner accepted restart");
        }
        // Deliver handler failures to the owner thread.
        {
            flexiv::micoultra::IoContextRunner runner;
            boost::asio::post(runner.Context(), [] { throw std::runtime_error("handler failure"); });
            runner.Start();
            bool reported = false;
            try { runner.Join(); } catch (const std::runtime_error& error) {
                reported = std::string(error.what()) == "handler failure";
            }
            require(reported, "worker exception was not delivered to owner");
        }
        // Reject guard release on the owner and self-join on the worker.
        {
            flexiv::micoultra::IoContextRunner runner;
            bool rejected = false;
            try { runner.ReleaseWork(); } catch (const std::logic_error&) { rejected = true; }
            require(rejected, "owner thread released I/O work guard");
            std::promise<bool> self_join;
            auto result = self_join.get_future();
            boost::asio::post(runner.Context(), [&] {
                bool blocked = false;
                try { runner.Join(); } catch (const std::logic_error&) { blocked = true; }
                self_join.set_value(blocked);
                runner.ReleaseWork();
            });
            runner.Start();
            require(result.wait_for(std::chrono::seconds(2)) == std::future_status::ready,
                    "self-join check did not finish");
            require(result.get(), "self-join was not rejected");
            runner.Join();
        }
        std::cout << "I/O ownership, drain, exceptions and lifecycle checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
