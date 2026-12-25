#!/bin/sh
progdir="$(cd "$(dirname "$0")" && pwd)"
cd "$progdir"

# Keep TRIMUI Brick awake while Aether Deck is active
echo 1 > /tmp/stay_awake

export LD_LIBRARY_PATH="/usr/trimui/lib:/usr/lib:$progdir:$LD_LIBRARY_PATH"
export SDL_GAMECONTROLLERCONFIG_FILE="/usr/trimui/gamecontrollerdb.txt"
export HOME="${HOME:-/root}"

# Optional static PC host IP override (auto-discovered across any Wi-Fi subnet via UDP :17889 beacon)
if [ -z "${AETHER_HOST_IP:-}" ] && [ -f "$progdir/host_ip.txt" ]; then
  AETHER_HOST_IP="$(tr -d ' \r\n' < "$progdir/host_ip.txt")"
fi
export AETHER_HOST_IP="${AETHER_HOST_IP:-}"
export AETHER_CFG="$progdir/state.cfg"

./aether_deck --cfg "$AETHER_CFG" "$@" > /tmp/aether_deck.log 2>&1
rc=$?

rm -f /tmp/stay_awake
exit $rc
