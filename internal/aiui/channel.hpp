#pragma once

#include <array>
#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <boost/asio.hpp>
#include "protocol.hpp"

namespace flexiv::micoultra::detail {

/// One independently reconnecting channel. All calls run on the shared I/O thread.
class Channel : public std::enable_shared_from_this<Channel> {
  public:
    using FrameHandler = std::function<void(std::uint64_t, Frame&&)>;
    using StateHandler = std::function<void(ConnectionEvent)>;
    using ReportHandler = std::function<void(Diagnostic)>;
    using AckHandler = std::function<void(CommandAckEvent)>;
    /// Bind one control or face channel to the shared context.
    Channel(boost::asio::io_context& io, Config config, bool video,
            FrameHandler frames, StateHandler states, ReportHandler reports, AckHandler acks = {});
    /// Connect once; failed connections retry with bounded backoff.
    void Start();
    /// Cancel operations, clear pending requests and prevent reconnect.
    void Stop();
    /// Send a JSON command after handshake and return its wire ID.
    std::uint16_t Command(const nlohmann::json& command);
    /// Return lifetime counters on the I/O thread.
    nlohmann::json Statistics() const;

  private:
    struct Pending {
        Bytes bytes;
        boost::asio::steady_timer timer;
        int attempts = 0;
        /// Create one command deadline on the channel context.
        explicit Pending(boost::asio::io_context& io) : timer(io) {}
    };
    struct Connection {
        boost::asio::ip::tcp::socket socket;
        boost::asio::steady_timer connect_timer, fragment_timer;
        FrameDecoder decoder;
        std::array<std::uint8_t, 16384> read_buffer{};
        std::deque<std::shared_ptr<Bytes>> writes;
        std::unordered_map<std::uint16_t, std::shared_ptr<Pending>> pending;
        std::deque<std::string> seen_order;
        std::unordered_set<std::string> seen;
        std::uint64_t epoch;
        std::uint16_t next_id = 2;
        bool ready = false;
        /// Keep buffers and timers scoped to one connection generation.
        Connection(boost::asio::io_context& io, bool video, bool images, std::uint64_t generation)
            : socket(io), connect_timer(io), fragment_timer(io), decoder(video, images), epoch(generation) {}
    };
    /// Create a fresh generation and start connecting.
    void Connect();
    /// Read a bounded chunk and yield back to the event loop.
    void Read(const std::shared_ptr<Connection>& connection);
    /// ACK a valid frame before reporting its payload to business code.
    void Receive(const std::shared_ptr<Connection>& connection, Frame&& frame);
    /// Append one owned buffer to the serialized write queue.
    void Queue(const std::shared_ptr<Connection>& connection, Bytes bytes);
    /// Start the next write and keep its buffer alive until completion.
    void Write(const std::shared_ptr<Connection>& connection);
    /// Send/retry one request using the same message ID.
    void SendPending(const std::shared_ptr<Connection>& connection, std::uint16_t id,
                     const std::shared_ptr<Pending>& pending);
    /// Check whether a callback still belongs to the active generation.
    bool Current(const std::shared_ptr<Connection>& connection) const;
    /// Close one generation and optionally schedule a reconnect.
    void Disconnect(const std::shared_ptr<Connection>& connection, const std::string& reason);
    /// Cancel socket and all generation-owned timers.
    void Close(const std::shared_ptr<Connection>& connection);

    boost::asio::io_context& io_;
    Config config_;
    bool video_, stopped_ = true;
    FrameHandler frames_;
    StateHandler states_;
    ReportHandler reports_;
    AckHandler acks_;
    boost::asio::steady_timer retry_timer_;
    std::shared_ptr<Connection> current_;
    std::uint64_t generation_ = 0;
    int backoff_ms_ = 200;
    std::uint64_t frames_count_ = 0, bytes_count_ = 0, duplicates_ = 0, bad_checksums_ = 0;
    std::uint64_t image_bytes_skipped_ = 0, image_frames_skipped_ = 0, retries_ = 0;
    double max_read_callback_ms_ = 0;
    std::size_t max_write_queue_ = 0, max_pending_ = 0;
};

}  // namespace flexiv::micoultra::detail
