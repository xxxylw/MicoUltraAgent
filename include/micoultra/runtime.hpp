#pragma once

#include <optional>

#include "micoultra/config.hpp"

namespace flexiv::micoultra {

/// Run until a signal or timeout requests shutdown.
/// Return 0 on orderly shutdown; propagate unexpected runtime failures.
int run(const Options& options);

}  // namespace flexiv::micoultra
