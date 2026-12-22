# Qubit – Quantum Circuit Simulator

A plug-and-play quantum computer simulator inspired by Quokka Quantum, developed at Mahindra University.

The objective of Qubit is to provide an integrated quantum computing simulation appliance running on compact embedded hardware, specifically the **NVIDIA Jetson Nano 4GB**.

## Architecture Overview

Qubit operates as an integrated execution pipeline:

1. **Frontend (`frontend/`)**: User interface for visual quantum circuit construction, gate selection, qubit inspection, Bloch sphere display, and simulation result visualization.
2. **Backend (`backend/`)**: Web server and execution orchestrator managing request routing, stage timing, and communication between layers.
3. **Layer 1 – Circuit Ingestion & Validation (`layer1/`)**:
   - `cpp_dsl/`: C++ circuit builder DSL, comprehensive semantic validation, and gate decomposition into basis gates.
   - `json/`: Standalone JSON circuit parser and intermediate representation.
4. **Intermediate Representation (`ir/`)**: Standardized quantum circuit data models and definitions.
5. **Layer 2 – Compiler & Scheduler (`layer2/`)**:
   - `qmu/`: Advanced compiler supporting peephole gate optimization, physical topology mapping, SABRE lookahead routing, native gate translation (RZ, SX, X, CX), ASAP/ALAP scheduling with crosstalk awareness, and Check 3 equivalence verification.
   - `reference/`: Reference implementation providing baseline optimization and mapping.
6. **Layer 3 – Simulation Engine (`simulator/`)**:
   - `python/`: High-precision state-vector quantum simulator with dynamic single/double precision selection and memory-aware bounds enforcement.
   - `cpp/`: Supporting C++ circuit generation interfaces.
   - `cuda/`: Reserved for future custom CUDA kernel acceleration.

## Target Hardware Specifications

- **Device:** NVIDIA Jetson Nano 4GB
- **Memory:** 4GB Unified Shared Memory
- **Execution Target:** Local, self-contained quantum circuit execution and measurement

## Quick Setup (Ubuntu / WSL / Jetson)

```bash
sudo apt install -y git build-essential python3 python3-venv python3-pip nlohmann-json3-dev nodejs
python3 -m venv .venv && source .venv/bin/activate
pip install numpy
./tests/run_all_tests.sh
```

For Jetson Nano 4GB deployment (`--profile jetson-nano-4gb`, `/api/health`, `systemd`, and JetPack constraints), see [docs/JETSON_NANO_4GB.md](docs/JETSON_NANO_4GB.md) and [tools/jetson_setup.sh](tools/jetson_setup.sh).

## Development & Branching Strategy

The repository follows a strict multi-branch lifecycle:

- `main`: Production-ready release branch.
- `archive/original-import`: Immutable preservation of original contributor submissions.
- `develop`: Active integration and restructuring branch. All ongoing development and feature branches branch from and merge into `develop`.
