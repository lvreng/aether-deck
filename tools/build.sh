#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
IMAGE="${AETHER_BUILDER_IMAGE:-aether-deck-arm64-builder:latest}"

if ! docker image inspect "${IMAGE}" >/dev/null 2>&1; then
  echo "[BUILD] Docker image ${IMAGE} not found; building from docker/Dockerfile.arm64..."
  docker build -t "${IMAGE}" -f "${ROOT}/docker/Dockerfile.arm64" "${ROOT}"
fi

echo "[BUILD] Cross-compiling Aether Deck (ARM64) using ${IMAGE}..."
docker run --rm \
  -v "${ROOT}:/work" \
  -w /work \
  "${IMAGE}" \
  bash -lc '
    set -euo pipefail
    export PKG_CONFIG_PATH=/usr/lib/aarch64-linux-gnu/pkgconfig:/usr/share/pkgconfig
    export PKG_CONFIG_LIBDIR=/usr/lib/aarch64-linux-gnu/pkgconfig
    cmake -S /work -B /work/build-arm64 -G Ninja \
      -DCMAKE_SYSTEM_NAME=Linux \
      -DCMAKE_SYSTEM_PROCESSOR=aarch64 \
      -DCMAKE_C_COMPILER=aarch64-linux-gnu-gcc \
      -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++ \
      -DCMAKE_BUILD_TYPE=Release
    cmake --build /work/build-arm64 -j$(nproc)
    aarch64-linux-gnu-strip /work/build-arm64/aether_deck
    cp /work/build-arm64/aether_deck /work/bundle/aether_deck
    chmod +x /work/bundle/aether_deck
  '

echo "[AUDIT] Binary architecture, NEEDED libs, and max GLIBC/GLIBCXX versions:"
file "${ROOT}/bundle/aether_deck"
readelf -d "${ROOT}/bundle/aether_deck" | grep NEEDED
readelf --version-info "${ROOT}/bundle/aether_deck" 2>/dev/null | grep -E "GLIBC_|GLIBCXX_" | sort -u | tail -n 10 || true
ls -lh "${ROOT}/bundle/aether_deck"
