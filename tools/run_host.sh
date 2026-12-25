#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"

# Load optional local overrides (AETHER_PYTHON, AETHER_WHISPER_MODEL, etc.)
if [[ -f "${ROOT}/.env" ]]; then
  set -a
  # shellcheck disable=SC1091
  source "${ROOT}/.env"
  set +a
fi

PY="${AETHER_PYTHON:-}"
if [[ -z "${PY}" || ! -x "${PY}" ]]; then
  if [[ -x "${ROOT}/.venv/bin/python" ]]; then
    PY="${ROOT}/.venv/bin/python"
  elif [[ -n "${CONDA_PREFIX:-}" && -x "${CONDA_PREFIX}/bin/python" ]]; then
    PY="${CONDA_PREFIX}/bin/python"
  else
    PY="python3"
  fi
fi

exec "${PY}" "${ROOT}/host/aether_host.py" "$@"
