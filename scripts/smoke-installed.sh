#!/usr/bin/env bash
# Exercise service lifecycle only in a disposable CI runner, never a robot.
set -euo pipefail
[[ ${MICO_DISPOSABLE_TEST:-} == 1 && $EUID == 0 ]] || { echo 'Disposable root test only' >&2; exit 1; }
cleanup() { systemctl disable --now micoultra-web.service micoultra-agent.service; }
trap cleanup EXIT
python3 - <<'PY'
import json
from pathlib import Path
p = Path('/etc/micoultra/local.json')
d = json.loads(p.read_text())
d['board'] = {'host': '127.0.0.1', 'port': 9}
d['video']['enabled'] = True
d['video']['port'] = 9
d['llm']['enabled'] = False
d['robot']['mode'] = 'disabled'
p.write_text(json.dumps(d))
PY
systemctl start micoultra-agent.service
systemctl is-active --quiet micoultra-agent.service
systemctl start micoultra-web.service
systemctl is-active --quiet micoultra-web.service
if systemctl is-active --quiet micoultra-agent.service; then echo 'Duplicate agent service' >&2; exit 1; fi
for attempt in {1..30}; do
  if curl -fsS http://127.0.0.1:8765/api/state >/dev/null; then break; fi
  sleep 0.2
done
curl -fsS http://127.0.0.1:8765/api/state | python3 -c 'import json,sys; assert json.load(sys.stdin)["alive"]'
systemctl start micoultra-agent.service
systemctl is-active --quiet micoultra-agent.service
if systemctl is-active --quiet micoultra-web.service; then echo 'Web did not stop' >&2; exit 1; fi
