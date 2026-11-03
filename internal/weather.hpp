#pragma once
#include "micoultra/config.hpp"
#include "micoultra/tools.hpp"
#include <boost/asio/io_context.hpp>
namespace flexiv::micoultra {
/// Start a bounded HTTPS request on the owning executor; cancellation suppresses late results.
void QueryWeather(boost::asio::io_context& io, const Config& config, const nlohmann::json& args,
                  std::function<bool()> current, ToolCompletion complete);
/// Select only weather facts from the provider response.
nlohmann::json WeatherFacts(const nlohmann::json& response, bool forecast);
}
