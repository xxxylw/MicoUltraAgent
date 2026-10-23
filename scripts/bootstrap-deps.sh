#!/usr/bin/env bash
# Ubuntu 22.04 amd64 packages; no root and no system installation.
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
if [[ "$(dpkg --print-architecture)" != amd64 ]]; then
    echo 'This dependency profile requires Ubuntu 22.04 amd64.' >&2
    exit 1
fi
mkdir -p "$project_root/.deps/packages"
cd "$project_root/.deps/packages"
apt-get download \
    libboost1.74-dev=1.74.0-14ubuntu3 \
    nlohmann-json3-dev=3.10.5-2 \
    libspdlog-dev=1:1.9.2+ds-0.2 \
    libspdlog1=1:1.9.2+ds-0.2 \
    libfmt-dev=8.1.1+ds1-2 \
    libfmt8=8.1.1+ds1-2
for package in ./*.deb; do
    dpkg-deb --extract "$package" "$project_root/.deps"
done
echo "Dependencies extracted to $project_root/.deps"
