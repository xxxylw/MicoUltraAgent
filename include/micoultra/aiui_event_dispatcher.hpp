#pragma once

#include <exception>
#include <functional>
#include <stdexcept>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

#include "micoultra/aiui_client.hpp"

namespace flexiv::micoultra {
namespace detail {
template<class Event> struct EventSubscribers;
template<class... Types> struct EventSubscribers<std::variant<Types...>> {
    using Lists = std::tuple<std::vector<std::function<void(const Types&)>>...>;
};
}  // namespace detail

/// Broadcast on one I/O thread. Register before the first Dispatch.
/// Subscribers and captured objects must live until I/O drains; callbacks must not block.
class AiuiEventDispatcher {
  public:
    /// Register a concrete AiuiEvent type in delivery order; late registration throws.
    template<class T, class Handler> void Subscribe(Handler&& handler) {
        if (started_) throw std::logic_error("event subscriptions are already frozen");
        std::get<std::vector<std::function<void(const T&)>>>(subscribers_)
            .emplace_back(std::forward<Handler>(handler));
    }

    /// Borrow the event for synchronous delivery; do not retain references.
    /// Nested dispatch throws. Notify remaining subscribers before rethrowing the first failure.
    void Dispatch(const AiuiEvent& event) {
        if (dispatching_) throw std::logic_error("nested event dispatch is not allowed; post commands instead");
        started_ = true;
        dispatching_ = true;
        std::exception_ptr failure;
        std::visit([&](const auto& value) {
            using T = std::decay_t<decltype(value)>;
            for (const auto& handler : std::get<std::vector<std::function<void(const T&)>>>(subscribers_)) {
                try { handler(value); }
                catch (...) { if (!failure) failure = std::current_exception(); }
            }
        }, event);
        dispatching_ = false;
        if (failure) std::rethrow_exception(failure);
    }

  private:
    detail::EventSubscribers<AiuiEvent>::Lists subscribers_;
    bool started_ = false;
    bool dispatching_ = false;
};

}  // namespace flexiv::micoultra
