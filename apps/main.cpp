#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

#include "micoultra/config.hpp"
#include "micoultra/runtime.hpp"

int main(int argc, char* argv[]) {
    try {
        const std::vector<std::string> args(argv + 1, argv + argc);
        const auto options = flexiv::micoultra::parse_options(args);
        // Help and config checks do not start the I/O thread.
        if (options.help) {
            std::cout << flexiv::micoultra::usage();
            return 0;
        }
        if (options.check_config) {
            std::cout << flexiv::micoultra::describe(options.config).dump(2) << '\n';
            return 0;
        }
        return flexiv::micoultra::run(options.config, options.run_for_ms);
    } catch (const std::invalid_argument& error) {
        // Return 2 for config errors; JSON escaping keeps each event on one line.
        std::cerr << nlohmann::json({{"event", "config.error"}, {"level", "error"},
                                    {"message", error.what()}}).dump() << '\n';
        return 2;
    } catch (const std::exception&) {
        // Return 1 without exposing sensitive exception details.
        std::cerr << "{\"event\":\"runtime.error\",\"level\":\"error\","
                     "\"message\":\"unexpected runtime failure\"}\n";
        return 1;
    }
}
