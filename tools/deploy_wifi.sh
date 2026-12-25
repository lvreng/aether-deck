#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
REMOTE="${1:-trimui}"
DEST="/mnt/UDISK/Apps/AetherDeck"

echo "[DEPLOY] Checking Wi-Fi SSH connectivity to ${REMOTE}..."
ssh -o ConnectTimeout=5 "${REMOTE}" "mkdir -p ${DEST} && df -h /mnt/UDISK | tail -n 1"

echo "[DEPLOY] Uploading Aether Deck bundle atomically to ${REMOTE}:${DEST} (internal eMMC ONLY; SD card untouched)..."
scp -q "${ROOT}/bundle/aether_deck" "${REMOTE}:${DEST}/aether_deck.new"
scp -q \
  "${ROOT}/bundle/config.json" \
  "${ROOT}/bundle/launch.sh" \
  "${ROOT}/bundle/icon.png" \
  "${REMOTE}:${DEST}/"

ssh "${REMOTE}" "chmod +x ${DEST}/aether_deck.new ${DEST}/launch.sh && mv -f ${DEST}/aether_deck.new ${DEST}/aether_deck && sync && ls -lh ${DEST}"
echo "[DEPLOY] Done! Aether Deck is installed at ${DEST}."
