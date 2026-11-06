#include "aiui/channel.hpp"

#include <algorithm>
#include <exception>
#include <stdexcept>
#include <zlib.h>

namespace flexiv::micoultra::detail {
using boost::asio::ip::tcp;
using Error = boost::system::error_code;
namespace {
const Bytes kAckPayload{0xa5, 0, 0, 0};
constexpr std::size_t kMaxWrites = 128;
constexpr std::size_t kMaxPending = 32;
}

Channel::Channel(boost::asio::io_context& io, Config config, bool video,
                 FrameHandler frames, StateHandler states, ReportHandler reports, AckHandler acks)
    : io_(io), config_(std::move(config)), video_(video), frames_(std::move(frames)),
      states_(std::move(states)), reports_(std::move(reports)), acks_(std::move(acks)), retry_timer_(io) {}

bool Channel::Current(const std::shared_ptr<Connection>& connection) const {
    return !stopped_ && current_ == connection;
}

void Channel::Start() {
    if (!stopped_) return;
    stopped_ = false;
    Connect();
}

void Channel::Connect() {
    if (stopped_) return;
    auto connection = std::make_shared<Connection>(io_, video_, config_.receive_images, ++generation_);
    current_ = connection;
    auto self = shared_from_this();
    connection->connect_timer.expires_after(std::chrono::milliseconds(config_.connect_timeout_ms));
    connection->connect_timer.async_wait([self, connection](const Error& error) {
        if (!error && self->Current(connection)) self->Disconnect(connection, "connect_timeout");
    });
    const auto endpoint = tcp::endpoint(boost::asio::ip::make_address(config_.board_host),
        video_ ? config_.video_port : config_.board_port);
    connection->socket.async_connect(endpoint, [self, connection](const Error& error) {
        if (!self->Current(connection)) return;
        connection->connect_timer.cancel();
        if (error) { self->Disconnect(connection, "connect_failed"); return; }
        connection->socket.set_option(tcp::no_delay(true));
        connection->socket.set_option(boost::asio::socket_base::keep_alive(true));
        self->Read(connection);
        if (self->video_) {
            connection->ready = true;
            self->backoff_ms_ = 200;
            self->states_({"faces", connection->epoch, true, "connected"});
        } else {
            auto pending = std::make_shared<Pending>(self->io_);
            pending->bytes = EncodeFrame(false, 1, 1, kAckPayload);
            connection->pending.emplace(1, pending);
            self->max_pending_ = std::max(self->max_pending_, connection->pending.size());
            self->SendPending(connection, 1, pending);
        }
    });
}

void Channel::Read(const std::shared_ptr<Connection>& connection) {
    if (!Current(connection)) return;
    auto self = shared_from_this();
    connection->socket.async_read_some(boost::asio::buffer(connection->read_buffer),
        [self, connection](const Error& error, std::size_t count) {
            if (!self->Current(connection)) return;
            if (error) { self->Disconnect(connection, "read_failed"); return; }
            const auto started = std::chrono::steady_clock::now();
            self->bytes_count_ += count;
            std::exception_ptr delivery_failure;
            try {
                connection->decoder.Feed(std::span(connection->read_buffer.data(), count),
                    [self, connection, &delivery_failure](Frame&& frame) {
                        if (!self->Current(connection) || delivery_failure) return;
                        try { self->Receive(connection, std::move(frame)); }
                        catch (...) { delivery_failure = std::current_exception(); }
                    }, [self] { ++self->bad_checksums_; });
            } catch (const std::exception&) {
                if (delivery_failure) std::rethrow_exception(delivery_failure);
                self->Disconnect(connection, "invalid_frame");
                return;
            }
            // Application failures must not be reported as malformed wire data.
            if (delivery_failure) std::rethrow_exception(delivery_failure);
            self->max_read_callback_ms_ = std::max(self->max_read_callback_ms_,
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count());
            if (!self->Current(connection)) return;
            connection->fragment_timer.cancel();
            if (connection->decoder.Partial()) {
                connection->fragment_timer.expires_after(std::chrono::seconds(5));
                connection->fragment_timer.async_wait([self, connection](const Error& timer_error) {
                    if (!timer_error && self->Current(connection)) self->Disconnect(connection, "fragment_timeout");
                });
            }
            self->Read(connection);
        });
}

void Channel::Receive(const std::shared_ptr<Connection>& connection, Frame&& frame) {
    ++frames_count_;
    if (frame.type == 255) {
        if (frame.payload != kAckPayload) return;
        auto found = connection->pending.find(frame.id);
        if (found == connection->pending.end()) return;
        found->second->timer.cancel();
        connection->pending.erase(found);
        if (frame.id == 1) {
            connection->ready = true;
            backoff_ms_ = 200;
            states_({"control", connection->epoch, true, "handshake_ack"});
        } else {
            reports_({"command.ack", {{"id", frame.id}, {"epoch", connection->epoch}}});
            if (acks_) acks_({connection->epoch, frame.id});
        }
        return;
    }
    // ACK before decompression, event handlers or duplicate checks.
    Queue(connection, EncodeFrame(video_, 255, frame.id, kAckPayload));
    if (!Current(connection)) return;
    if (video_ && frame.type == 8) {
        if (!config_.receive_images) {
            image_bytes_skipped_ += frame.payload_size;
            ++image_frames_skipped_;
        }
        frames_(connection->epoch, std::move(frame));
        return;
    }
    auto fingerprint = crc32(0, frame.payload.data(), static_cast<uInt>(frame.payload.size()));
    auto key = std::to_string(frame.type) + ":" + std::to_string(frame.id) + ":" + std::to_string(fingerprint);
    if (connection->seen.contains(key)) { ++duplicates_; return; }
    connection->seen.insert(key);
    connection->seen_order.push_back(key);
    if (connection->seen_order.size() > 1024) {
        connection->seen.erase(connection->seen_order.front());
        connection->seen_order.pop_front();
    }
    if (frame.type != 1) frames_(connection->epoch, std::move(frame));
}

void Channel::Queue(const std::shared_ptr<Connection>& connection, Bytes bytes) {
    if (!Current(connection)) return;
    if (connection->writes.size() >= kMaxWrites) {
        Disconnect(connection, "write_queue_full");
        return;
    }
    const bool idle = connection->writes.empty();
    connection->writes.push_back(std::make_shared<Bytes>(std::move(bytes)));
    max_write_queue_ = std::max(max_write_queue_, connection->writes.size());
    if (idle) Write(connection);
}

void Channel::Write(const std::shared_ptr<Connection>& connection) {
    if (!Current(connection) || connection->writes.empty()) return;
    auto self = shared_from_this();
    auto bytes = connection->writes.front();
    boost::asio::async_write(connection->socket, boost::asio::buffer(*bytes),
        [self, connection, bytes](const Error& error, std::size_t) {
            if (!self->Current(connection)) return;
            if (error) { self->Disconnect(connection, "write_failed"); return; }
            connection->writes.pop_front();
            self->Write(connection);
        });
}

void Channel::SendPending(const std::shared_ptr<Connection>& connection, std::uint16_t id,
                          const std::shared_ptr<Pending>& pending) {
    if (!Current(connection)) return;
    ++pending->attempts;
    if (pending->attempts > 1) ++retries_;
    Queue(connection, pending->bytes);
    if (!Current(connection)) return;
    auto self = shared_from_this();
    pending->timer.expires_after(std::chrono::milliseconds(config_.ack_timeout_ms));
    pending->timer.async_wait([self, connection, id, pending](const Error& error) {
        if (error || !self->Current(connection)) return;
        auto found = connection->pending.find(id);
        if (found == connection->pending.end() || found->second != pending) return;
        if (pending->attempts >= 4) {
            self->Disconnect(connection, id == 1 ? "handshake_timeout" : "command_ack_timeout");
        } else self->SendPending(connection, id, pending);
    });
}

std::uint16_t Channel::Command(const nlohmann::json& command) {
    auto connection = current_;
    if (video_ || !connection || !Current(connection) || !connection->ready)
        throw std::runtime_error("control channel not ready");
    if (connection->pending.size() >= kMaxPending) throw std::runtime_error("command queue full");
    if (connection->writes.size() >= kMaxWrites) throw std::runtime_error("write queue full");
    const auto text = command.dump();
    if (text.size() > 60000) throw std::runtime_error("command too large");
    auto pending = std::make_shared<Pending>(io_);
    std::uint16_t id;
    do {
        id = connection->next_id++;
        if (connection->next_id < 2) connection->next_id = 2;
    } while (id < 2 || connection->pending.contains(id));
    pending->bytes = EncodeFrame(false, 5, id,
        std::span(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()));
    connection->pending.emplace(id, pending);
    max_pending_ = std::max(max_pending_, connection->pending.size());
    SendPending(connection, id, pending);
    return id;
}

void Channel::Close(const std::shared_ptr<Connection>& connection) {
    Error ignored;
    connection->connect_timer.cancel();
    connection->fragment_timer.cancel();
    for (auto& [id, pending] : connection->pending) { (void)id; pending->timer.cancel(); }
    connection->pending.clear();
    connection->socket.cancel(ignored);
    connection->socket.close(ignored);
    connection->writes.clear();
}

void Channel::Disconnect(const std::shared_ptr<Connection>& connection, const std::string& reason) {
    if (!Current(connection)) return;
    current_.reset();
    Close(connection);
    states_({video_ ? "faces" : "control", connection->epoch, false, reason});
    if (stopped_) return;
    auto self = shared_from_this();
    retry_timer_.expires_after(std::chrono::milliseconds(backoff_ms_));
    backoff_ms_ = std::min(backoff_ms_ * 2, 5000);
    retry_timer_.async_wait([self](const Error& error) { if (!error) self->Connect(); });
}

void Channel::Stop() {
    if (stopped_) return;
    stopped_ = true;
    retry_timer_.cancel();
    auto connection = std::exchange(current_, {});
    if (connection) Close(connection);
}

nlohmann::json Channel::Statistics() const {
    return {{"frames", frames_count_}, {"bytes", bytes_count_}, {"duplicates", duplicates_},
        {"bad_checksums", bad_checksums_}, {"image_bytes_skipped", image_bytes_skipped_},
        {"image_frames_skipped", image_frames_skipped_}, {"retries", retries_},
        {"max_read_callback_ms", max_read_callback_ms_}, {"generation", generation_},
        {"max_write_queue", max_write_queue_}, {"max_pending_requests", max_pending_}};
}

}  // namespace flexiv::micoultra::detail
