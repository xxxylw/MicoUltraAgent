#!/usr/bin/env bash
# Prepare Ubuntu 22.04 amd64 native SDK dependencies locally; never connect to hardware.
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
sdk_root="$project_root/.deps/robot-sdk"
rdk_commit=bfab04f4e385ca335ee3025bfefe70249b015578
amr_commit=c261329901603a5f1e0150bf37ab4ba071ed89ed
amr_source="${AMR_SDK_SOURCE:-$project_root/../flexiv_amr_sdk}"
if [[ "$(dpkg --print-architecture)" != amd64 ]]; then
    echo 'This SDK dependency profile requires Ubuntu 22.04 amd64.' >&2
    exit 1
fi
if [[ "$(git -C "$amr_source" rev-parse HEAD)" != "$amr_commit" ]] ||
   [[ -n "$(git -C "$amr_source" status --porcelain --untracked-files=no)" ]]; then
    echo "AMR SDK must be clean at $amr_commit; set AMR_SDK_SOURCE to that checkout." >&2
    exit 1
fi
mkdir -p "$sdk_root/packages" "$sdk_root/sysroot" "$sdk_root/rdk-wheel"
cd "$sdk_root/packages"
apt-get download libasio-dev=1:1.18.1-1 libeigen3-dev=3.4.0-2ubuntu2
python3 -m pip download --no-deps --only-binary=:all: --python-version 310 \
    --implementation cp --abi cp310 --platform manylinux_2_35_x86_64 \
    flexivrdk==2.1.0 --dest "$sdk_root/packages"
cd "$sdk_root"
curl -fL --retry 2 "https://codeload.github.com/flexivrobotics/flexiv_rdk/tar.gz/$rdk_commit" -o rdk-2.1.tar.gz
curl -fL --retry 2 https://github.com/flexivrobotics/flexiv_rdk/releases/download/v2.1/libflexiv_rdk.x86_64-linux-gnu.a \
    -o libflexiv_rdk.x86_64-linux-gnu.a
printf '%s\n' \
    '20eb420f8510c1a9a5436eb4d5599a4b7954089de4eb5071d19fc1860944a464  rdk-2.1.tar.gz' \
    'f5a0aab1fe2195ac28fd10764c6a3deb81d25789d7b04acb1e87e029f6924aea  libflexiv_rdk.x86_64-linux-gnu.a' \
    'dcd4044f76c156eaa09292ee1232ca6ea04fa9a613c69241fa8f79172f79162e  packages/flexivrdk-2.1.0-cp310-cp310-manylinux_2_35_x86_64.whl' \
    | sha256sum --check
# Reuse only the wheel's matching native shared dependencies; no Python runtime backend.
python3 - "$sdk_root" <<'PY'
from pathlib import Path
import subprocess, sys, tarfile, zipfile
root = Path(sys.argv[1])
for package in (root / 'packages').glob('*.deb'):
    subprocess.run(['dpkg-deb', '--extract', str(package), str(root / 'sysroot')], check=True)
with tarfile.open(root / 'rdk-2.1.tar.gz') as archive:
    archive.extractall(root, filter='data')
with zipfile.ZipFile(root / 'packages/flexivrdk-2.1.0-cp310-cp310-manylinux_2_35_x86_64.whl') as archive:
    archive.extractall(root / 'rdk-wheel')
PY
cmake -S "$amr_source" -B "$project_root/build/amr-sdk" \
    -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$project_root/.deps/usr;$sdk_root/sysroot/usr" \
    -DCMAKE_INSTALL_PREFIX="$sdk_root/amr-install" \
    -DAMR_BUILD_PYTHON=OFF -DAMR_BUILD_TESTS=OFF -DAMR_BUILD_EXAMPLES=OFF
cmake --build "$project_root/build/amr-sdk" --parallel 2 --target install
cmake -S "$project_root" -B "$project_root/build/native" \
    -DCMAKE_CXX_COMPILER=/usr/bin/g++-12 -DCMAKE_BUILD_TYPE=Debug -DBUILD_TESTING=ON \
    -DMICO_WITH_RDK=ON -DMICO_WITH_AMR=ON \
    -DMICO_RDK_ARCHIVE="$sdk_root/libflexiv_rdk.x86_64-linux-gnu.a" \
    -DMICO_RDK_INCLUDE_DIR="$sdk_root/flexiv_rdk-$rdk_commit/include" \
    -DMICO_RDK_RUNTIME_DIR="$sdk_root/rdk-wheel/flexivrdk.libs" \
    -DCMAKE_PREFIX_PATH="$project_root/.deps/usr;$sdk_root/amr-install;$sdk_root/sysroot/usr"
echo 'SDK dependencies ready. Build with: cmake --build build/native --parallel 2'
