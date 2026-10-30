#include "aiui/protocol.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <zlib.h>

namespace flexiv::micoultra::detail {
namespace {
constexpr std::size_t kMaxJson = 1024 * 1024;
constexpr std::size_t kMaxImage = 8 * 1024 * 1024;

int Int(const nlohmann::json& object, const char* key, int low, int high) {
    const auto& value = object.at(key);
    if (!value.is_number_integer()) throw std::runtime_error("expected integer field");
    auto number = value.get<std::int64_t>();
    if (number < low || number > high) throw std::runtime_error("integer out of range");
    return static_cast<int>(number);
}
}

Bytes EncodeFrame(bool video, std::uint8_t type, std::uint16_t id,
                  std::span<const std::uint8_t> payload) {
    if (payload.size() > (video ? kMaxImage : 65535U))
        throw std::runtime_error("outgoing frame too large");
    Bytes frame{0xa5, 1, type};
    const auto length = static_cast<std::uint32_t>(payload.size());
    const int count = video ? 4 : 2;
    for (int i = 0; i < count; ++i)
        frame.push_back(static_cast<std::uint8_t>((length >> (8 * i)) & 255));
    frame.push_back(static_cast<std::uint8_t>(id & 255));
    frame.push_back(static_cast<std::uint8_t>(id >> 8));
    frame.insert(frame.end(), payload.begin(), payload.end());
    std::uint8_t sum = 0;
    for (auto byte : frame) sum = static_cast<std::uint8_t>(sum + byte);
    frame.push_back(video ? 0 : static_cast<std::uint8_t>(0U - sum));
    return frame;
}

nlohmann::json DecodeJson(const Bytes& payload) {
    if (payload.size() < 2 || payload[0] != 0x1f || payload[1] != 0x8b) {
        if (payload.size() > kMaxJson) throw std::runtime_error("JSON exceeds limit");
        return nlohmann::json::parse(payload);
    }
    z_stream stream{};
    if (inflateInit2(&stream, 16 + MAX_WBITS) != Z_OK)
        throw std::runtime_error("cannot initialize GZIP decoder");
    struct Cleanup {
        z_stream* stream;
        ~Cleanup() { inflateEnd(stream); }
    } cleanup{&stream};
    stream.next_in = const_cast<Bytef*>(payload.data());
    stream.avail_in = static_cast<uInt>(payload.size());
    std::array<std::uint8_t, 8192> block{};
    Bytes output;
    int status = Z_OK;
    do {
        stream.next_out = block.data();
        stream.avail_out = static_cast<uInt>(block.size());
        status = inflate(&stream, Z_NO_FLUSH);
        const auto used = block.size() - stream.avail_out;
        if (output.size() + used > kMaxJson) throw std::runtime_error("GZIP exceeds limit");
        output.insert(output.end(), block.begin(), block.begin() + static_cast<std::ptrdiff_t>(used));
        if (status != Z_OK && status != Z_STREAM_END) throw std::runtime_error("invalid GZIP");
        if (status == Z_OK && used == 0 && stream.avail_in == 0)
            throw std::runtime_error("truncated GZIP");
    } while (status != Z_STREAM_END);
    if (stream.avail_in != 0) throw std::runtime_error("trailing GZIP data");
    return nlohmann::json::parse(output);
}

FrameDecoder::FrameDecoder(bool video, bool images) : video_(video), images_(images) {}

void FrameDecoder::Reset() {
    header_.clear();
    payload_.clear();
    body_ = false;
    remaining_ = length_ = 0;
    checksum_ = 0;
}

bool FrameDecoder::Partial() const { return body_ || !header_.empty(); }

void FrameDecoder::Feed(std::span<const std::uint8_t> bytes,
                        const std::function<void(Frame&&)>& on_frame,
                        const std::function<void()>& on_bad_checksum) {
    for (std::size_t pos = 0; pos < bytes.size();) {
        if (!body_) {
            auto byte = bytes[pos++];
            if (header_.empty() && byte != 0xa5) continue;
            if (header_.size() == 1 && byte != 1) {
                header_.clear();
                if (byte == 0xa5) header_.push_back(byte);
                continue;
            }
            header_.push_back(byte);
            const std::size_t header_size = video_ ? 9 : 7;
            if (header_.size() != header_size) continue;
            type_ = header_[2];
            length_ = 0;
            for (std::size_t i = 3; i < header_size - 2; ++i)
                length_ |= static_cast<std::size_t>(header_[i]) << (8 * (i - 3));
            id_ = static_cast<std::uint16_t>(header_[header_size - 2] |
                                           (header_[header_size - 1] << 8));
            const auto limit = video_ && type_ == 8 ? kMaxImage : kMaxJson;
            if (length_ > limit) throw std::runtime_error("incoming frame exceeds limit");
            keep_ = !(video_ && type_ == 8 && !images_);
            // Skipped images are consumed in chunks without allocating a frame buffer.
            if (keep_) payload_.reserve(length_);
            for (auto value : header_) checksum_ = static_cast<std::uint8_t>(checksum_ + value);
            remaining_ = length_;
            body_ = true;
        } else if (remaining_ != 0) {
            const auto count = std::min(remaining_, bytes.size() - pos);
            auto part = bytes.subspan(pos, count);
            if (keep_) payload_.insert(payload_.end(), part.begin(), part.end());
            if (!video_) for (auto value : part) checksum_ = static_cast<std::uint8_t>(checksum_ + value);
            remaining_ -= count;
            pos += count;
        } else {
            const auto tail = bytes[pos++];
            const bool valid = video_ ? tail == 0 : static_cast<std::uint8_t>(checksum_ + tail) == 0;
            Frame frame{type_, id_, length_, std::move(payload_)};
            Reset();
            if (valid) on_frame(std::move(frame));
            else on_bad_checksum();
        }
    }
}

void AsrAssembler::Reset() {
    active_.clear();
    complete_.clear();
    complete_order_.clear();
    tick_ = 0;
}

void AsrAssembler::Complete(const std::string& key) {
    complete_.insert(key);
    complete_order_.push_back(key);
    if (complete_order_.size() > 128) {
        complete_.erase(complete_order_.front());
        complete_order_.pop_front();
    }
}

std::optional<AsrAssembler::Clock::time_point> AsrAssembler::NextDeadline() const {
    std::optional<Clock::time_point> next;
    for (const auto& [key, session] : active_) {
        (void)key;
        if (!next || session.deadline < *next) next = session.deadline;
    }
    return next;
}

std::vector<AsrResult> AsrAssembler::Expire(Clock::time_point now) {
    std::vector<AsrResult> results;
    for (auto it = active_.begin(); it != active_.end();) {
        if (it->second.deadline > now) { ++it; continue; }
        auto result = it->second.latest;
        result.final = true;
        result.final_reason = "text_idle_timeout";
        Complete(it->first);
        it = active_.erase(it);
        results.push_back(std::move(result));
    }
    return results;
}

std::optional<AsrResult> AsrAssembler::Accept(std::uint64_t epoch, const nlohmann::json& result,
                                            Clock::time_point now) {
    const auto sid = result.at("sid").get<std::string>();
    const auto stream = result.value("stream_id", std::string{});
    if (sid.empty() || sid.size() > 256 || stream.size() > 256)
        throw std::runtime_error("invalid ASR session");
    const auto key = std::to_string(epoch) + ":" + sid + "\n" + stream;
    if (complete_.contains(key)) return std::nullopt;
    const auto& text = result.at("text");
    const int sn = Int(text, "sn", 0, 65535);
    const bool final = text.at("ls").get<bool>();
    std::string fragment;
    for (const auto& word : text.at("ws")) {
        const auto& candidates = word.at("cw");
        if (!candidates.empty()) fragment += candidates.at(0).at("w").get<std::string>();
    }
    if (fragment.size() > 65536) throw std::runtime_error("ASR fragment exceeds limit");
    const auto mode = text.value("pgs", std::string("apd"));
    std::optional<std::pair<int, int>> replacement;
    if (mode == "rpl") {
        const auto& range = text.at("rg");
        if (!range.is_array() || range.size() != 2 || !range[0].is_number_integer() || !range[1].is_number_integer())
            throw std::runtime_error("invalid ASR replacement");
        const auto first = range[0].get<int>();
        const auto last = range[1].get<int>();
        if (first < 0 || last < first || last >= sn || last - first > 512)
            throw std::runtime_error("invalid ASR replacement range");
        replacement = {first, last};
    } else if (!mode.empty() && mode != "apd") throw std::runtime_error("unknown ASR mode");
    if (!active_.contains(key) && active_.size() >= 32) {
        auto oldest = std::min_element(active_.begin(), active_.end(),
            [](const auto& a, const auto& b) { return a.second.touched < b.second.touched; });
        active_.erase(oldest);
    }
    auto& session = active_[key];
    session.touched = ++tick_;
    if (session.replaced.contains(sn)) return std::nullopt;
    if (replacement) for (int i = replacement->first; i <= replacement->second; ++i) {
        session.parts.erase(i);
        session.replaced.insert(i);
    }
    session.parts[sn] = fragment;
    std::string combined;
    for (const auto& [index, part] : session.parts) { (void)index; combined += part; }
    if (session.parts.size() + session.replaced.size() > 512 || combined.size() > 65536) {
        active_.erase(key);
        throw std::runtime_error("ASR session exceeds limit");
    }
    AsrResult output{epoch, sid, stream, std::move(combined), final, final ? "board_ls" : ""};
    if (final) {
        active_.erase(key);
        Complete(key);
    } else {
        session.deadline = now + std::chrono::milliseconds(text_idle_ms_);
        session.latest = output;
    }
    return output;
}

FaceFrame ParseFaces(std::uint64_t epoch, int width, int height, const nlohmann::json& data) {
    if (width <= 0 || height <= 0) throw std::runtime_error("face frame has no image format");
    FaceFrame result{epoch, -1, width, height, {}};
    auto list = data.contains("list") ? data.at("list") : nlohmann::json::array({data});
    if (!list.is_array() || list.size() > 32) throw std::runtime_error("invalid face list");
    for (const auto& entry : list) {
        if (entry.contains("frameIndex")) result.frame_index = Int(entry, "frameIndex", 0, std::numeric_limits<int>::max());
        if (!entry.value("hasFace", false)) continue;
        const auto& face = entry.at("faceInfo");
        int x = Int(face, "x", 0, width), y = Int(face, "y", 0, height);
        int w = Int(face, "w", 1, width), h = Int(face, "h", 1, height);
        if (x + w > width || y + h > height) throw std::runtime_error("face box outside image");
        const auto id = Int(face, "faceIndex", 0, std::numeric_limits<int>::max());
        const double u = x + w / 2.0, v = y + h / 2.0;
        const double dx = u - width / 2.0, dy = v - height / 2.0;
        result.faces.push_back({id, x, y, w, h, entry.value("wakeup", false),
            entry.value("faceState", -1), u, v, dx, dy, dx / (width / 2.0), dy / (height / 2.0)});
    }
    return result;
}

}  // namespace flexiv::micoultra::detail
