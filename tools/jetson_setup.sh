#!/usr/bin/env bash
# jetson_setup.sh - Provision and verify Qubit Quantum Simulator on NVIDIA Jetson Nano 4GB (or Ubuntu Linux).
# Usage:
#   ./tools/jetson_setup.sh              # install deps, create .venv, build layers, print diagnostics
#   ./tools/jetson_setup.sh --systemd    # also print a ready-to-install systemd service unit
set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "$SCRIPT_DIR/.." && pwd)"
SHOW_SYSTEMD=0
for arg in "$@"; do
  case "$arg" in
    --systemd) SHOW_SYSTEMD=1 ;;
    -h|--help)
      echo "Usage: $0 [--systemd]"
      exit 0
      ;;
  esac
done

echo "=== Qubit Jetson Nano 4GB Setup ==="
echo "Repo root: $ROOT_DIR"

echo
echo "--- [1/6] Hardware & OS diagnostics ---"
uname -a
if [ -f /etc/nv_tegra_release ]; then
  cat /etc/nv_tegra_release
else
  echo "(Not running on Tegra/Jetson kernel; continuing in generic Linux mode)"
fi
free -h || true
command -v nvcc >/dev/null 2>&1 && nvcc --version | tail -n 2 || echo "nvcc: not found (CPU mode will be used)"

echo
echo "--- [2/6] Checking / installing system packages ---"
if command -v apt-get >/dev/null 2>&1; then
  sudo apt-get update
  sudo apt-get install -y git build-essential python3 python3-venv python3-pip nlohmann-json3-dev nodejs || true
fi

echo
echo "--- [3/6] Checking C++ compiler version ---"
CXX_BIN="${CXX:-g++}"
if command -v "$CXX_BIN" >/dev/null 2>&1; then
  "$CXX_BIN" --version | head -n 1
  CXX_MAJOR="$("$CXX_BIN" -dumpversion | cut -d. -f1)"
  if [ "${CXX_MAJOR:-0}" -lt 10 ]; then
    echo "WARNING: $CXX_BIN is version $CXX_MAJOR (< 10)."
    echo "  layer1/cpp_dsl currently builds with -std=c++20 (requires g++ >= 10)."
    echo "  On JetPack 4.6 (Ubuntu 18.04), install g++-10 (e.g. via ubuntu-toolchain-r/test PPA)"
    echo "  and run with CXX=g++-10, or use --layer3-only until Layer 1B supports C++17."
  fi
else
  echo "ERROR: C++ compiler '$CXX_BIN' not found."
  exit 1
fi

echo
echo "--- [4/6] Setting up Python virtual environment (.venv) ---"
cd "$ROOT_DIR"
if [ ! -d .venv ]; then
  python3 -m venv .venv
fi
# shellcheck disable=SC1091
source .venv/bin/activate
pip install --upgrade pip >/dev/null 2>&1 || true
pip install numpy

echo
echo "--- [5/6] Building C++ components ---"
chmod +x run.sh tests/run_all_tests.sh layer1/cpp_dsl/test_cli.sh layer2/qmu/tests/test_cli.sh
make -C layer1/cpp_dsl all CXX="$CXX_BIN"
make -C layer1/json all CXX="$CXX_BIN"
make -C layer2/qmu all CXX="$CXX_BIN"

echo
echo "--- [6/6] Simulator hardware target check ---"
python3 simulator/python/simulator.py --target

echo
echo "=== Setup complete ==="
echo "To run with the Jetson Nano 4GB profile (0.0.0.0:8000, max 24 qubits, queue limit 4):"
echo "  source $ROOT_DIR/.venv/bin/activate"
echo "  $ROOT_DIR/run.sh --profile jetson-nano-4gb"
echo "Health endpoint: http://<Jetson-IP>:8000/api/health"

if [ "$SHOW_SYSTEMD" -eq 1 ]; then
  cat <<EOF

=== Example systemd unit (/etc/systemd/system/qubit-simulator.service) ===
[Unit]
Description=Qubit Quantum Circuit Simulator (Jetson Nano 4GB)
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=$USER
WorkingDirectory=$ROOT_DIR
Environment=QUBIT_PROFILE=jetson-nano-4gb
Environment=CXX=$CXX_BIN
ExecStart=$ROOT_DIR/.venv/bin/python3 $ROOT_DIR/backend/app.py --profile jetson-nano-4gb --port 8000
Restart=on-failure
RestartSec=3

[Install]
WantedBy=multi-user.target
EOF
fi
