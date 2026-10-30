#!/usr/bin/env bash
# Dependencies are distributed in vendor; verification is offline.
set -euo pipefail
project_root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
python3 "$project_root/scripts/verify-vendor.py"
echo 'Dependencies are available in vendor/. No downloads or system installation required.'
