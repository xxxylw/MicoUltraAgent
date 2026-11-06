#!/usr/bin/env bash
# Mirror the current RK screen; this does not change app, voice or robot state.
set -euo pipefail
project_root=$(cd "$(dirname "$0")/.." && pwd)
rk_serial=${1:-10.42.0.50:5555}
adb_binary=${ADB_BIN:-adb}
if ! command -v "$adb_binary" >/dev/null 2>&1; then
  adb_binary="$HOME/Applications/adb/adb"
fi
if [[ ! -x "$adb_binary" ]] && ! command -v "$adb_binary" >/dev/null 2>&1; then
  echo 'ADB not found; set ADB_BIN to the platform-tools adb path.' >&2
  exit 1
fi
scrcpy_binary=${SCRCPY_BIN:-scrcpy}
if ! command -v "$scrcpy_binary" >/dev/null 2>&1; then
  scrcpy_binary="$project_root/.deps/scrcpy/scrcpy-linux-x86_64-v5.0.1/scrcpy"
fi
if [[ ! -x "$scrcpy_binary" ]] && ! command -v "$scrcpy_binary" >/dev/null 2>&1; then
  echo 'scrcpy not found; set SCRCPY_BIN or install the official Linux build.' >&2
  exit 1
fi
# Reconnect a known TCP device after a temporary cable/network interruption.
if [[ "$rk_serial" == *:* ]]; then
  timeout 8 "$adb_binary" connect "$rk_serial" >/dev/null 2>&1 || true
fi
exec env ADB="$adb_binary" "$scrcpy_binary" --serial "$rk_serial" --no-audio \
  --max-size=1280 --max-fps=30 --video-bit-rate=2M --window-title='Mico RK Expression Preview'
