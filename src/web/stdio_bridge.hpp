#pragma once

#include <deque>
#include <functional>
#include <memory>
#include <utility>
#include <boost/asio.hpp>
#include "aiui_event_logger.hpp"

namespace flexiv::micoultra::detail {

/// Optional local web IPC subscriber. Use only on the shared I/O thread.
class StdioBridge {
  public:
    using CommandHandler = std::function<nlohmann::json(const nlohmann::json&)>;
    /// Own duplicate stdin/stdout descriptors; commands never open a board connection.
    StdioBridge(boost::asio::io_context& io, CommandHandler commands);
    /// Register before dispatch starts, then begin reading bounded JSON commands.
    void Start(AiuiEventDispatcher& dispatcher);
    /// Cancel pipe operations before draining the context; pending output is discarded.
    void Stop();
  private:
    void Read();
    void Send(const char* name, nlohmann::json fields);
    void Packet(nlohmann::json fields, const std::vector<std::uint8_t>* image = nullptr);
    void Write();
    boost::asio::posix::stream_descriptor input_, output_;
    boost::asio::streambuf input_buffer_{32768};
    CommandHandler commands_;
    AiuiEventLogger serializer_;
    std::deque<std::shared_ptr<std::string>> writes_;
    std::size_t queued_bytes_ = 0;
    std::chrono::steady_clock::time_point started_, last_image_;
    bool stopped_ = true;
};

}  // namespace flexiv::micoultra::detail
