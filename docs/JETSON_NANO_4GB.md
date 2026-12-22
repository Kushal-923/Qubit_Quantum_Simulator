# Jetson Nano 4GB Deployment & Verification Guide

This document summarizes the hardware/OS constraints for deploying **Qubit** on an **NVIDIA Jetson Nano 4GB**, how to run the built-in `jetson-nano-4gb` backend profile, and how to run hardware-in-the-loop (HIL) sync and load tests.

---

## 1. Starting the Server with the Jetson Nano 4GB Profile

```bash
./run.sh --profile jetson-nano-4gb
```
Or via environment variable:
```bash
QUBIT_PROFILE=jetson-nano-4gb ./run.sh
```

### Profile Settings (`backend/app.py`)
| Setting | `default` (Desktop / WSL) | `jetson-nano-4gb` | Rationale |
| --- | --- | --- | --- |
| `--host` | `127.0.0.1` | `0.0.0.0` | Exposes the web UI over LAN / Wi-Fi (`http://<Jetson-IP>:8000`) |
| `--no-browser` | `False` | `True` | Headless appliance mode |
| `--max-qubits` | `28` | `24` | `2^24 × 16 B = 256 MiB` (`~563 MiB` peak with `WORK_FACTOR=2.2`), safe on 4 GB unified RAM |
| `STATE_LIMIT` | `10` | `8` | Limits statevector JSON payload & playback memory |
| `BLOCH_LIMIT` | `16` | `14` | Bounds Bloch sphere preview statevector to `256 KiB` |
| `--device` | `auto` | `auto` | Uses CuPy GPU if installed & working; cleanly falls back to CPU |
| `--precision` | `auto` | `auto` | Double (`complex128`) if it fits in 80% of free RAM, else single (`complex64`) |
| `--max-queue` | `0` (unlimited) | `4` | Serializes runs with `RUN_LOCK` and rejects excess concurrent requests with `BUSY` to prevent OOM |

All profile values can still be overridden on the command line (e.g. `--max-qubits 22 --device cpu --port 8080`).

### Health & Stats Endpoint
`GET /api/health` returns live appliance telemetry:
```json
{
  "status": "ok",
  "profile": "jetson-nano-4gb",
  "uptime_s": 42.3,
  "device": "cpu",
  "precision": "auto",
  "connected": true,
  "handoff": "txt",
  "max_qubits": 24,
  "machine_max_qubits_double": 25,
  "machine_max_qubits_single": 26,
  "available_memory_bytes": 2684354560,
  "gpu_memory_bytes": null,
  "busy": false,
  "queue_waiting": 0,
  "queue_limit": 4,
  "total_runs": 3,
  "last_run_ms": 620
}
```

---

## 2. Target OS / JetPack Constraints (Jetson Nano 4GB)

| Dependency | Ubuntu 24.04 (WSL / Dev) | Stock JetPack 4.6.x (Jetson Nano 4GB, Ubuntu 18.04) | Mitigation |
| --- | --- | --- | --- |
| `g++` | `g++ 13` (C++20 OK) | `g++ 7.5` (**no C++20**) | `layer1/cpp_dsl` uses `-std=c++20` (`<numbers>`, `<filesystem>`). Install `g++-10` via PPA and set `CXX=g++-10`, or backport `layer1/cpp_dsl` to C++17. |
| `nlohmann-json3-dev` | `3.11.3` (`apt`) | `3.1.2` (`apt` universe) | Required for `layer1/json` (`#include <nlohmann/json.hpp>`). Verify `make -C layer1/json test` on target. |
| Python | `3.12` | `3.6.9` (system) | `backend/app.py` & `simulator.py` use Python 3.8+ features (`dataclass`, `time.time_ns`). Install Python 3.8+ (e.g. `python3.8` / `pyenv` / conda) on JetPack 4.6. |
| CUDA / CuPy | CPU fallback | CUDA `10.2` (Maxwell sm_53) | Prebuilt `cupy-cuda11x`/`12x` wheels do **not** work on CUDA 10.2. Run CPU mode (`--device cpu`) first; if GPU acceleration is needed on Nano 4GB, build CuPy for CUDA 10.2 or implement native CUDA kernels in `simulator/cuda/`. |
| Power / Swap | N/A | 4 GB unified RAM | Enable 4 GB swapfile + `sudo nvpmodel -m 0` (10W max performance) and `sudo jetson_clocks` during benchmarks. |

---

## 3. Provisioning & Auto-Start

Run the provisioning script on the Jetson Nano:
```bash
./tools/jetson_setup.sh --systemd
```
To enable Quokka-style plug-and-play access over LAN:
1. Install the printed `systemd` unit to `/etc/systemd/system/qubit-simulator.service`, then run:
   ```bash
   sudo systemctl daemon-reload
   sudo systemctl enable --now qubit-simulator.service
   ```
2. Install Avahi for mDNS discovery so laptops can open `http://qubit.local:8000` (if hostname is set to `qubit`):
   ```bash
   sudo apt-get install -y avahi-daemon
   ```

---

## 4. Hardware-in-the-Loop (HIL) Sync & Stress Test Plan

Run these checks directly on the Jetson Nano 4GB:

1. **Cross-layer functional sync:**
   ```bash
   ./tests/run_all_tests.sh
   make -C layer1/json test
   make -C layer2/qmu test
   ```
2. **Memory ceiling & `tegrastats` monitoring:**
   In terminal 1:
   ```bash
   tegrastats --interval 1000
   ```
   In terminal 2:
   ```bash
   python3 simulator/python/simulator.py --target
   python3 benchmarks/scale_test.py
   ```
   Verify that circuits above the safe RAM threshold return `error [MEMORY]` cleanly without invoking the Linux OOM killer.
3. **Concurrent request & queue protection test:**
   Start `./run.sh --profile jetson-nano-4gb`, then fire 6 parallel `POST /api/run` requests and verify that:
   - Active requests serialize cleanly through `RUN_LOCK` and return `200` with exact results.
   - Requests exceeding `max_queue=4` return `{"ok": false, "label": "BUSY", ...}` instead of exhausting RAM.
   - `GET /api/health` reports accurate `busy`, `queue_waiting`, `total_runs`, and `available_memory_bytes`.
4. **Latency baseline (with vs. without per-request `g++`):**
   Compare:
   ```bash
   python3 tools/run_json.py backend/examples/ghz4_line.json
   python3 tools/run_json.py backend/examples/ghz4_line.json --layer3-only
   ```
   Record the Layer 1 (`quokka` `g++` compile) latency on ARM Cortex-A57 to quantify the speedup of migrating web JSON requests to `layer1/json`.
