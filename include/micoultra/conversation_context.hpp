#pragma once

#include <chrono>
#include <deque>
#include <functional>
#include "micoultra/config.hpp"

namespace flexiv::micoultra {

struct KnowledgeSnippet {
    std::string source, revision, text;
};

/// Internal dialogue helper. Construct before worker threads; one process uses one time zone.
/// All subsequent calls belong to the AgentRuntime executor.
class ConversationContext {
  public:
    using Clock = std::function<std::chrono::system_clock::time_point()>;
    explicit ConversationContext(const Config& config, Clock clock = std::chrono::system_clock::now);
    /// Sample runtime facts once and assemble provider messages. Evidence is untrusted reference data.
    nlohmann::json Begin(std::uint64_t turn, const std::string& question,
                         const nlohmann::json& device, const std::vector<KnowledgeSnippet>& evidence = {},
                         const std::string& image_data_url = {});
    /// Refresh facts for a live turn; return its original messages plus bounded tool exchanges.
    nlohmann::json Continue(std::uint64_t turn, const nlohmann::json& device,
                            const nlohmann::json& exchanges);
    /// Commit only a completed response; stale callbacks cannot commit a newer turn.
    void Finish(std::uint64_t turn, const std::string& answer, bool completed);
    /// Metadata for diagnostics; contains no prompt, dialogue, evidence or credentials.
    nlohmann::json Snapshot() const;
  private:
    void Sample(const nlohmann::json& device);
    nlohmann::json messages_;
    Config config_;
    Clock clock_;
    std::string policy_;
    std::deque<nlohmann::json> history_;
    std::uint64_t turn_ = 0;
    nlohmann::json pending_ = nlohmann::json::array(), facts_;
};

}  // namespace flexiv::micoultra
