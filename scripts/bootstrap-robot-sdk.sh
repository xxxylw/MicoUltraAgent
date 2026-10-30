#!/usr/bin/env bash
# Configure native adapters using only bundled headers and binary SDKs.
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
bash "$project_root/scripts/bootstrap-deps.sh"
cmake -S "$project_root" -B "$project_root/build/native" \
    -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DMICO_WITH_RDK=ON -DMICO_WITH_AMR=ON
echo 'Native vendor SDKs configured. Build with: cmake --build build/native --parallel 2'
