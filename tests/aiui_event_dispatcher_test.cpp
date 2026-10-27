#include "micoultra/aiui_event_dispatcher.hpp"
#include "aiui_event_logger.hpp"

#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace flexiv::micoultra;
namespace {
void Require(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class F> void Reject(F function, const char* message) {
    bool rejected = false;
    try { function(); } catch (const std::logic_error&) { rejected = true; }
    Require(rejected, message);
}
}

int main() {
    try {
        {
            AiuiEventDispatcher dispatcher;
            std::vector<int> order;
            dispatcher.Subscribe<AsrResult>([&](const AsrResult&) { order.push_back(1); });
            dispatcher.Subscribe<AsrResult>([&](const AsrResult&) { order.push_back(2); });
            dispatcher.Subscribe<TtsEvent>([&](const TtsEvent&) { order.push_back(3); });
            dispatcher.Dispatch(AsrResult{1, "session", "stream", "Hello", false, ""});
            Require(order == std::vector<int>({1, 2}), "typed delivery or order");
            dispatcher.Dispatch(Diagnostic{"unused", {}});
            Require(order.size() == 2, "unsubscribed type delivered");
            Reject([&] { dispatcher.Subscribe<Diagnostic>([](const Diagnostic&) {}); }, "late registration");
        }
        {
            AiuiEventDispatcher dispatcher;
            int delivered = 0;
            dispatcher.Subscribe<TtsEvent>([&](const TtsEvent& event) {
                dispatcher.Dispatch(event);
            });
            dispatcher.Subscribe<TtsEvent>([&](const TtsEvent&) { ++delivered; });
            Reject([&] { dispatcher.Dispatch(TtsEvent{"submitted", 0, 2}); }, "nested dispatch accepted");
            Require(delivered == 1, "failing subscriber blocked another");
            // Failure must release the dispatch guard, not permanently disable delivery.
            Reject([&] { dispatcher.Dispatch(TtsEvent{"submitted", 0, 3}); }, "failure lost");
            Require(delivered == 2, "dispatch guard not restored");
        }
        {
            AiuiEventDispatcher dispatcher;
            using Clock = detail::AiuiEventLogger::Clock;
            auto now = Clock::time_point{};
            std::vector<std::string> names;
            std::vector<nlohmann::json> fields;
            detail::AiuiEventLogger logger([&](const char* name, nlohmann::json data) {
                names.emplace_back(name);
                fields.push_back(std::move(data));
            }, [&] { return now; });
            logger.SubscribeTo(dispatcher);
            int business_faces = 0, business_images = 0;
            const std::uint8_t* image_data = nullptr;
            dispatcher.Subscribe<FaceFrame>([&](const FaceFrame&) { ++business_faces; });
            dispatcher.Subscribe<ImageFrame>([&](const ImageFrame& image) {
                Require(image.bytes.data() == image_data, "image copied during dispatch");
                ++business_images;
            });
            FaceFrame face{1, 1, 100, 80, {{0, 60, 20, 20, 20, true, 2, 70, 30, 20, -10, .4, -.25}}};
            dispatcher.Dispatch(face);
            for (int i = 0; i < 19; ++i) {
                now += std::chrono::milliseconds(10);
                dispatcher.Dispatch(face);
            }
            Require(business_faces == 20 && names.size() == 1, "log throttle dropped business frames");
            now += std::chrono::milliseconds(10);
            dispatcher.Dispatch(face);
            Require(names.size() == 2, "200 ms log deadline");
            face.faces.clear();
            dispatcher.Dispatch(face);
            Require(names.size() == 3 && fields.back()["faces"].empty(), "face disappearance delayed");
            Require(fields.front()["coordinate_space"] == "image_right_down", "face schema changed");
            AiuiEvent image = ImageFrame{1, 100, 80, 1, {1, 2, 3}};
            image_data = std::get<ImageFrame>(image).bytes.data();
            dispatcher.Dispatch(image);
            dispatcher.Dispatch(image);
            const auto before = names.size();
            now += std::chrono::milliseconds(999);
            dispatcher.Dispatch(image);
            Require(names.size() == before, "image log not throttled");
            now += std::chrono::milliseconds(1);
            dispatcher.Dispatch(image);
            Require(names.size() == before + 1 && business_images == 4, "image log deadline or business delivery");
            dispatcher.Dispatch(AsrResult{1, "s", "a", "Hi", true, "text_idle_timeout"});
            Require(names.back() == "asr.final" && fields.back()["final_reason"] == "text_idle_timeout",
                "ASR final schema changed");
        }
        std::cout << "Typed dispatch, failure handling and independent logging tests passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
