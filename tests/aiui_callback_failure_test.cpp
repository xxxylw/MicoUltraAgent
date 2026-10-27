#include "micoultra/aiui_client.hpp"
#include "micoultra/aiui_event_dispatcher.hpp"
#include "micoultra/io_context_runner.hpp"
#include "aiui/protocol.hpp"

#include <array>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <boost/asio.hpp>

using namespace flexiv::micoultra;
using boost::asio::ip::tcp;

int main() {
    boost::asio::io_context server_io;
    tcp::acceptor server(server_io, tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0));
    std::exception_ptr server_failure;
    std::thread board([&] {
        try {
            tcp::socket socket(server_io);
            server.accept(socket);
            std::array<std::uint8_t, 7> header{};
            boost::asio::read(socket, boost::asio::buffer(header));
            const auto length = static_cast<std::size_t>(header[3]) + 256U * header[4];
            detail::Bytes body(length + 1);
            boost::asio::read(socket, boost::asio::buffer(body));
            const detail::Bytes ack_payload{0xa5, 0, 0, 0};
            auto ack = detail::EncodeFrame(false, 255, 1, ack_payload);
            boost::asio::write(socket, boost::asio::buffer(ack));
            const std::string json = R"({"type":"tts_event","content":{"eventType":0}})";
            const detail::Bytes payload(json.begin(), json.end());
            auto event = detail::EncodeFrame(false, 4, 2, payload);
            boost::asio::write(socket, boost::asio::buffer(event));
        } catch (...) { server_failure = std::current_exception(); }
    });
    IoContextRunner runner;
    Config config;
    config.board_host = "127.0.0.1";
    config.board_port = server.local_endpoint().port();
    config.faces_enabled = false;
    AiuiEventDispatcher dispatcher;
    int delivered = 0, payload_errors = 0;
    dispatcher.Subscribe<TtsEvent>([](const TtsEvent&) { throw std::runtime_error("subscriber failure"); });
    dispatcher.Subscribe<TtsEvent>([&](const TtsEvent&) { ++delivered; });
    dispatcher.Subscribe<Diagnostic>([&](const Diagnostic& event) {
        if (event.name == "protocol.payload_error") ++payload_errors;
    });
    AiuiClient client(runner.Context(), config, [&](const AiuiEvent& event) { dispatcher.Dispatch(event); });
    client.Start();
    runner.Start();
    bool failed = false;
    try { runner.Join(); }
    catch (const std::runtime_error& error) { failed = std::string(error.what()) == "subscriber failure"; }
    // Drain cancellation after the runner reports the application failure.
    runner.Context().restart();
    boost::asio::post(runner.Context(), [&] { client.Stop(); runner.ReleaseWork(); });
    runner.Context().run();
    board.join();
    if (server_failure || !failed || delivered != 1 || payload_errors != 0) {
        std::cerr << "Application failure was swallowed or misclassified\n";
        return 1;
    }
    std::cout << "Application failure propagates after all subscribers receive the event\n";
    return 0;
}
