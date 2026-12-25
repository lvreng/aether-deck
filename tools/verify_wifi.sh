#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REMOTE="${1:-trimui}"
SHOT_DIR="${2:-${ROOT}/shots}"
mkdir -p "${SHOT_DIR}"

# 1. Start PC Host Telemetry Daemon temporarily if not running
HOST_PID=""
if ! ss -ltn | grep -q ":17888 "; then
  python3 "${ROOT}/host/aether_host.py" > "${SHOT_DIR}/host.log" 2>&1 &
  HOST_PID=$!
  sleep 1.2
fi

cleanup() {
  if [[ -n "${HOST_PID}" ]]; then
    kill "${HOST_PID}" 2>/dev/null || true
  fi
}
trap cleanup EXIT

# 2. Launch AetherDeck cleanly on TRIMUI Brick via MainUI handoff
ssh "${REMOTE}" 'cat > /tmp/cmd_to_run.sh << "EOF"
#!/bin/sh
cd /mnt/UDISK/Apps/AetherDeck
exec ./launch.sh
EOF
chmod +x /tmp/cmd_to_run.sh
touch /tmp/host_msg
killall -9 MainUI 2>/dev/null || true'

echo "[VERIFY] Waiting for AetherDeck to boot & connect..."
sleep 3.0

TRIMUI_IP="$(ssh "${REMOTE}" "ip -4 addr show wlan0 | awk '/inet /{print \$2}' | cut -d/ -f1" | tr -d '\r\n')"
echo "[VERIFY] TRIMUI IP: ${TRIMUI_IP}"

ctrl() {
  python3 -c "
import socket, sys
s = socket.create_connection(('${TRIMUI_IP}', 17890), timeout=3)
s.sendall((sys.argv[1] + '\n').encode())
print(s.recv(512).decode().strip())
s.close()
" "$1"
}

shot() {
  local name="$1"
  sleep 0.55
  ssh "${REMOTE}" "/usr/trimui/bin/fbscreencap /tmp/aether_${name}.png"
  scp -q "${REMOTE}:/tmp/aether_${name}.png" "${SHOT_DIR}/${name}.png"
  echo "[SHOT] ${SHOT_DIR}/${name}.png"
}

echo "[STATUS] $(ctrl STATUS)"
shot "01_hub_cyan"

ctrl "DECK 1"
shot "02_agents_radar"

ctrl "DECK 2"
shot "03_cluster_matrix"

ctrl "DECK 3"
ctrl "MACRO 3"
sleep 0.6
shot "04_stream_deck_toast"

ctrl "DECK 4"
ctrl "SUB 0"
sleep 0.9
shot "05_lab_game"

ctrl "SUB 1"
shot "06_lab_hw_studio"

ctrl "SUB 2"
shot "07_lab_zen_clock"

ctrl "THEME 3"
ctrl "DECK 0"
shot "08_hub_porcelain"

ctrl "THEME 0"
ctrl "OVERLAY 1"
shot "09_start_overlay"

echo "[STATUS FINAL] $(ctrl STATUS)"
ctrl "QUIT"
sleep 1.5
ssh "${REMOTE}" "rm -f /tmp/aether_*.png && cat /tmp/aether_deck.log && pgrep -a MainUI || true"
echo "[VERIFY] All screenshots saved to ${SHOT_DIR}"
