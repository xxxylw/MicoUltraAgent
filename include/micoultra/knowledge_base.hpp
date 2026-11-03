#pragma once

#include <atomic>
#include <memory>
#include <string>
#include <vector>
#include <boost/asio/io_context.hpp>
#include <boost/asio/thread_pool.hpp>
#include "micoultra/tools.hpp"

namespace flexiv::micoultra {
/// Load a bounded Markdown corpus at startup. Immutable searches never read disk.
class KnowledgeBase {
  public:
    explicit KnowledgeBase(const std::string& directory);
    ~KnowledgeBase();
    /// Return up to three sourced passages; no match is an empty array.
    nlohmann::json Search(const std::string& query) const;
    /// Run on one bounded worker, return on io, and reject cancelled or excess requests.
    void SearchAsync(boost::asio::io_context& io, const std::string& query,
                     std::function<bool()> current, ToolCompletion complete);
    std::size_t Size() const;
  private:
    struct Index;
    std::shared_ptr<const Index> index_;
    std::shared_ptr<std::atomic<unsigned>> pending_;
    boost::asio::thread_pool worker_{1};
};
}
