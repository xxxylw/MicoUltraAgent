#pragma once

#include "micoultra/tools.hpp"

namespace flexiv::micoultra {
enum class MotionKind;

/// Request-scoped capabilities, copied by asynchronous handlers. Invoke on the owning executor.
/// Missing capabilities make related tools unavailable. Never retain a borrowed runtime pointer.
struct ToolContext {
    std::string observed_at;
    std::function<bool()> current;
    std::function<nlohmann::json()> snapshot;
    std::function<void()> before_query;
    std::function<ToolResult()> camera_image;
    std::function<void(const std::string&, ToolCompletion)> search_knowledge;
    std::function<void(const nlohmann::json&, ToolCompletion)> weather;
    std::function<nlohmann::json()> end_conversation;
    struct {
        std::function<nlohmann::json()> snapshot;
        std::function<nlohmann::json(MotionKind, const std::string&)> request_motion;
        std::function<nlohmann::json()> stop;
    } robot;
};
}  // namespace flexiv::micoultra
