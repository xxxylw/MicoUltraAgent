#pragma once

#include <functional>
#include <memory>
#include <string>
#include <boost/asio/io_context.hpp>
#include <boost/asio/ssl/context.hpp>
#include "micoultra/config.hpp"

namespace flexiv::micoultra {

/// One cancellable HTTPS/SSE request; call on the shared I/O thread.
class ModelClient {
  public:
    using Handler = std::function<void(const std::string& phase, const std::string& text)>;
    explicit ModelClient(boost::asio::io_context& io, const Config& config);
    ~ModelClient();
    /// Replace the previous request. Callback phases are delta, done, tools (complete JSON call array), and error.
    void Generate(const nlohmann::json& messages, Handler handler,
                  const nlohmann::json& tools = nlohmann::json::array(), bool allow_tools = true);
    /// Close transport and suppress all later callbacks from the current request.
    void Cancel();
  private:
    struct Request;
    boost::asio::io_context& io_;
    Config config_;
    boost::asio::ssl::context tls_;
    std::shared_ptr<Request> request_;
};

}  // namespace flexiv::micoultra
