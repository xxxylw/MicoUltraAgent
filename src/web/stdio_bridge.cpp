#include "web/stdio_bridge.hpp"

#include <istream>
#include <unistd.h>

namespace flexiv::micoultra::detail {

StdioBridge::StdioBridge(boost::asio::io_context& io, CommandHandler commands)
    : input_(io, dup(STDIN_FILENO)), output_(io, dup(STDOUT_FILENO)), commands_(std::move(commands)),
      serializer_([this](const char* name, nlohmann::json fields) { Send(name, std::move(fields)); },
                  [] { return std::chrono::steady_clock::now(); }, false),
      started_(std::chrono::steady_clock::now()), last_image_(started_ - std::chrono::seconds(1)) {}

void StdioBridge::Start(AiuiEventDispatcher& dispatcher) {
    stopped_ = false;
    serializer_.SubscribeTo(dispatcher);
    dispatcher.Subscribe<ImageFrame>([this](const ImageFrame& image) {
        const auto now = std::chrono::steady_clock::now();
        if (stopped_ || image.format != 1 || !writes_.empty()
            || now - last_image_ < std::chrono::milliseconds(100)) return;
        last_image_ = now;
        Packet({{"event", "image.frame"}, {"epoch", image.epoch}, {"width", image.width},
                {"height", image.height}, {"format", "jpeg"}}, &image.bytes);
    });
    Read();
}

void StdioBridge::Send(const char* name, nlohmann::json fields) {
    if (std::string_view(name) == "image.frame") return;
    fields["event"] = name;
    Packet(std::move(fields));
}

void StdioBridge::Packet(nlohmann::json fields, const std::vector<std::uint8_t>* image) {
    if (stopped_) return;
    fields["elapsed_ms"] = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - started_).count();
    const auto json = fields.dump();
    const auto image_size = image ? image->size() : 0;
    if (writes_.size() >= 128 || queued_bytes_ + json.size() + image_size > 12 * 1024 * 1024) {
        Stop();
        return;
    }
    auto packet = std::make_shared<std::string>();
    for (auto length : {json.size(), image_size}) {
        for (int shift : {24, 16, 8, 0}) packet->push_back(static_cast<char>((length >> shift) & 255));
    }
    packet->append(json);
    if (image) packet->append(reinterpret_cast<const char*>(image->data()), image_size);
    queued_bytes_ += packet->size();
    writes_.push_back(packet);
    if (writes_.size() == 1) Write();
}

void StdioBridge::Write() {
    if (stopped_ || writes_.empty()) return;
    auto packet = writes_.front();
    boost::asio::async_write(output_, boost::asio::buffer(*packet),
        [this, packet](const boost::system::error_code& error, std::size_t) {
            if (stopped_) return;
            if (error) { Stop(); return; }
            queued_bytes_ -= packet->size();
            writes_.pop_front();
            Write();
        });
}

void StdioBridge::Read() {
    boost::asio::async_read_until(input_, input_buffer_, '\n',
        [this](const boost::system::error_code& error, std::size_t) {
            if (stopped_) return;
            if (error) { Stop(); return; }
            std::istream stream(&input_buffer_);
            std::string line;
            std::getline(stream, line);
            nlohmann::json result{{"event", "web.command"}};
            try {
                const auto command = nlohmann::json::parse(line);
                result["request_id"] = command.value("request_id", std::string{});
                result["action"] = command.at("action");
                result["result"] = commands_(command);
                result["ok"] = true;
            } catch (const std::exception&) {
                result["ok"] = false;
                result["error"] = "Command rejected; check board connection and input";
            }
            Packet(std::move(result));
            Read();
        });
}

void StdioBridge::Stop() {
    stopped_ = true;
    boost::system::error_code ignored;
    input_.close(ignored);
    output_.close(ignored);
    writes_.clear();
    queued_bytes_ = 0;
}

}  // namespace flexiv::micoultra::detail
