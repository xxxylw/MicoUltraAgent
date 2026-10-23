#pragma once

#include <optional>

#include "micoultra/config.hpp"

namespace flexiv::micoultra {

/// Run until a signal or timeout requests shutdown.
/// Return 0 on success; propagate failures. No board connection yet.
int run(const Config& config, std::optional<int> run_for_ms);

}  // namespace flexiv::micoultra
