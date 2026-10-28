#include "aiui/protocol.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <zlib.h>

using namespace flexiv::micoultra;
using namespace flexiv::micoultra::detail;
namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class F> void Reject(F function, const char* message) {
    bool rejected = false;
    try { function(); } catch (const std::exception&) { rejected = true; }
    Require(rejected, message);
}
Bytes BytesOf(const std::string& text) { return Bytes(text.begin(), text.end()); }
Bytes Zip(const std::string& text) {
    z_stream stream{};
    Require(deflateInit2(&stream, 6, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK, "GZIP setup");
    Bytes output(compressBound(static_cast<uLong>(text.size())) + 64);
    stream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(text.data()));
    stream.avail_in = static_cast<uInt>(text.size());
    stream.next_out = output.data();
    stream.avail_out = static_cast<uInt>(output.size());
    const auto status = deflate(&stream, Z_FINISH);
    const auto size = stream.total_out;
    deflateEnd(&stream);
    Require(status == Z_STREAM_END, "GZIP encode");
    output.resize(size);
    return output;
}
nlohmann::json Iat(int sn, std::string word, bool final = false, std::string sid = "session") {
    return {{"sid", sid}, {"stream_id", "audio-1"}, {"text", {{"sn", sn}, {"ls", final}, {"pgs", "apd"},
        {"ws", nlohmann::json::array({{{"cw", nlohmann::json::array({{{"w", word}}})}}})}}}};
}
}

int main() {
    try {
        // Every possible TCP split must yield the same frame.
        const auto payload = Zip("{\"type\":\"sample\"}");
        const auto wire = EncodeFrame(false, 4, 65535, payload);
        for (std::size_t split = 0; split <= wire.size(); ++split) {
            FrameDecoder decoder(false, false);
            int count = 0;
            auto receive = [&](Frame&& frame) {
                ++count;
                Require(frame.id == 65535 && frame.type == 4, "frame fields");
                Require(DecodeJson(frame.payload).at("type") == "sample", "GZIP JSON");
            };
            auto bad = [] { throw std::runtime_error("unexpected checksum failure"); };
            decoder.Feed(std::span(wire).first(split), receive, bad);
            decoder.Feed(std::span(wire).subspan(split), receive, bad);
            Require(count == 1 && !decoder.Partial(), "split frame incomplete");
        }
        {
            FrameDecoder decoder(false, false);
            Bytes stream{12, 0xa5, 0xa5};
            auto corrupt = wire;
            corrupt.back() ^= 1;
            stream.insert(stream.end(), corrupt.begin(), corrupt.end());
            stream.insert(stream.end(), wire.begin(), wire.end());
            int good = 0, bad = 0;
            for (auto byte : stream) decoder.Feed(std::span(&byte, 1), [&](Frame&&) { ++good; }, [&] { ++bad; });
            Require(good == 1 && bad == 1, "checksum recovery");
        }
        // Skipped image payloads must not block following face metadata.
        for (bool images : {false, true}) {
            FrameDecoder decoder(true, images);
            Bytes image(200000, 123);
            auto first = EncodeFrame(true, 8, 1, image);
            auto second = EncodeFrame(true, 11, 2, BytesOf("{\"list\":[]}"));
            first.insert(first.end(), second.begin(), second.end());
            int frames = 0;
            for (std::size_t pos = 0; pos < first.size(); pos += 137) {
                decoder.Feed(std::span(first).subspan(pos, std::min<std::size_t>(137, first.size() - pos)),
                    [&](Frame&& frame) {
                        ++frames;
                        if (frame.type == 8) Require(frame.payload.size() == (images ? image.size() : 0), "image retention");
                        else Require(DecodeJson(frame.payload).at("list").empty(), "metadata after image");
                    }, [] { throw std::runtime_error("video checksum"); });
            }
            Require(frames == 2, "video frame count");
        }
        {
            FrameDecoder decoder(true, false);
            Bytes oversized{165, 1, 8, 255, 255, 255, 127, 0, 0};
            Reject([&] { decoder.Feed(oversized, [](Frame&&) {}, [] {}); }, "oversized length accepted");
        }
        Reject([&] { auto bad = payload; bad.pop_back(); DecodeJson(bad); }, "truncated GZIP accepted");
        Reject([&] { DecodeJson(Zip(std::string(1024 * 1024 + 1, 'x'))); }, "GZIP bomb accepted");
        {
            AsrAssembler assembler;
            Require(assembler.Accept(1, Iat(1, "I"))->text == "I", "first partial");
            auto replacement = Iat(2, "I am");
            replacement["text"]["pgs"] = "rpl";
            replacement["text"]["rg"] = {1, 1};
            Require(assembler.Accept(1, replacement)->text == "I am", "replacement");
            Require(!assembler.Accept(1, Iat(1, "old")), "late replaced partial");
            Require(assembler.Accept(1, Iat(1, "Other", false, "other"))->text == "Other", "session isolation");
            auto final = assembler.Accept(1, Iat(3, "", true));
            Require(final->text == "I am" && final->final, "empty final merge");
            Require(!assembler.Accept(1, Iat(4, "", true)), "duplicate final");
            Require(assembler.Accept(2, Iat(1, "new", true))->text == "new", "epoch isolation");
            assembler.Reset();
            Require(assembler.Accept(1, Iat(1, "reset", true))->text == "reset", "reset");
            replacement["text"]["rg"] = {1, 20};
            Reject([&] { assembler.Accept(3, replacement); }, "invalid range accepted");
        }
        {
            auto face = nlohmann::json{{"hasFace", true}, {"frameIndex", 2}, {"wakeup", true},
                {"faceState", 2}, {"faceInfo", {{"faceIndex", 0}, {"x", 60}, {"y", 20}, {"w", 20}, {"h", 20}}}};
            auto result = ParseFaces(1, 100, 80, face);
            Require(result.faces.size() == 1 && result.faces[0].track_id == 0, "face ID zero rejected");
            Require(result.faces[0].offset_x_px == 20 && result.faces[0].offset_y_px == -10, "pixel errors");
            Require(result.faces[0].offset_x_normalized == 0.4 && result.faces[0].offset_y_normalized == -0.25, "normalized errors");
            Require(ParseFaces(1, 100, 80, {{"list", nlohmann::json::array({{{"hasFace", false}}})}}).faces.empty(), "lost face");
            face["faceInfo"]["x"] = 99;
            Reject([&] { ParseFaces(1, 100, 80, face); }, "outside box accepted");
            Reject([&] { ParseFaces(1, 0, 0, face); }, "missing format accepted");
        }
        {
            AsrAssembler assembler;
            const auto start = AsrAssembler::Clock::time_point{};
            const auto ms = [](int value) { return std::chrono::milliseconds(value); };
            assembler.Accept(1, Iat(1, "Hello"), start);
            Require(assembler.Expire(start + ms(699)).empty(), "early idle final");
            assembler.Accept(1, Iat(2, " world"), start + ms(400));
            Require(assembler.Expire(start + ms(1099)).empty(), "deadline not refreshed");
            auto finals = assembler.Expire(start + ms(1100));
            Require(finals.size() == 1 && finals[0].final && finals[0].text == "Hello world"
                && finals[0].final_reason == "text_idle_timeout", "idle final content");
            Require(!assembler.NextDeadline(), "completed deadline remains");
            Require(!assembler.Accept(1, Iat(3, "late"), start + ms(1150)), "late partial accepted");
            Require(!assembler.Accept(1, Iat(4, "", true), start + ms(1200)), "late board final accepted");
            auto board = assembler.Accept(1, Iat(1, "Next", true, "next"), start);
            Require(board->final_reason == "board_ls", "board final reason");
            Require(assembler.Expire(start + ms(2000)).empty(), "duplicate timeout final");
            assembler.Accept(1, Iat(1, "A", false, "a"), start);
            assembler.Accept(1, Iat(1, "B", false, "b"), start + ms(200));
            Require(assembler.Expire(start + ms(700)).size() == 1, "session deadlines mixed");
            Require(assembler.Expire(start + ms(900)).size() == 1, "second session missing");
            assembler.Accept(1, Iat(1, "old", false, "old"), start);
            assembler.Reset();
            Require(assembler.Expire(start + ms(1200)).empty() && !assembler.NextDeadline(),
                "reset emitted stale final");
        }
        std::cout << "Framing, GZIP, ASR and face geometry tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
