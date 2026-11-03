#include "weather.hpp"
#include "micoultra/tool_context.hpp"
#include <iostream>
#include <stdexcept>
using namespace flexiv::micoultra;
void Check(bool ok) { if (!ok) throw std::runtime_error("weather check failed"); }
int main(int argc, char** argv) {
    if (argc == 2) {
        Config config;
        auto options = parse_options({"--config", argv[1]});
        boost::asio::io_context io;
        bool ok = false;
        QueryWeather(io, options.config, {{"location", "Shanghai, China"}, {"mode", "forecast"}, {"days", 3}}, [] { return true; }, [&](ToolResult result) {
            ok = result.result.value("ok", false);
            std::cout << result.result.dump() << '\n';
        });
        io.run(); return ok ? 0 : 1;
    }
    ToolContext context;
    int invoked = 0;
    context.weather = [&](const auto& args, ToolCompletion done) { ++invoked; Check(args.at("location") == "上海"); done({{{"ok", true}}, {}}); };
    for (auto args : {R"({"location":"上海","mode":"current"})", R"({"location":"上海","mode":"forecast","days":3})"})
        ExecuteTool({"get_weather"}, "get_weather", args, context, [](auto r) { Check(r.result.at("ok") == true); });
    Check(invoked == 2);
    for (auto args : {R"({"location":"","mode":"current"})", R"({"location":"上海","mode":"forecast","days":4})", R"({"location":"上海","mode":"forecast","days":1.5})", R"({"location":"上海","mode":"current","key":"x"})", R"({"location":"auto:ip","mode":"current"})"})
        ExecuteTool({"get_weather"}, "get_weather", args, context, [](auto r) { Check(r.result.at("error") == "invalid_arguments"); });
    Check(invoked == 2);
    Check(AvailableTools({"get_weather"}, ToolContext{}).empty());
    auto response = nlohmann::json::parse(R"({"location":{"name":"Shanghai","region":"Shanghai","country":"China","lat":31.2,"lon":121.4,"tz_id":"Asia/Shanghai","localtime":"2026-11-02 12:00"},"current":{"last_updated":"2026-11-02 12:00","temp_c":20,"feelslike_c":20,"humidity":50,"wind_kph":10,"wind_dir":"N","precip_mm":0,"uv":2,"condition":{"text":"晴","icon":"unused"}},"forecast":{"forecastday":[{"date":"2026-11-02","day":{"maxtemp_c":22,"mintemp_c":15,"maxwind_kph":12,"totalprecip_mm":0,"daily_chance_of_rain":10,"condition":{"text":"晴"}},"hour":[{"unused":true}]}]}})");
    auto facts = WeatherFacts(response, true);
    Check(facts["forecast"][0]["date"] == "2026-11-02");
    Check(facts["current"]["condition"] == "晴");
    Check(!facts["forecast"][0].contains("hour"));
    Check(!WeatherFacts(response, false).contains("forecast"));
    boost::asio::io_context io;
    Config config;
    bool cancelled = false;
    QueryWeather(io, config, {{"location", "Shanghai"}, {"mode", "current"}}, [] { return false; }, [&](auto r) { cancelled = r.result.at("error") == "tool_cancelled"; });
    io.run(); Check(cancelled);
}
