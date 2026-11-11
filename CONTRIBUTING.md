# Contributing to Qubit

Thank you for contributing to the Qubit Quantum Simulator project at Mahindra University.

## Branching Guidelines

- **Protected Branches:**
  - `main`: Deployment and release branch. Direct commits are restricted.
  - `archive/original-import`: Permanent archive of initial project files. Strictly read-only.
- **Active Working Branch:**
  - `develop`: The central integration branch. All active development, migration, and feature branches must target `develop`.
- **Feature Branches:**
  - Create feature or fix branches from `develop` using standard naming conventions:
    `feature/<layer>-<description>` or `fix/<layer>-<description>`.

## Development Principles

1. **Documentation Integrity:** Preserve comments, docstrings, and function documentation across all modules.
2. **Interface Stability:** Do not modify shared inter-layer contracts or intermediate representation (IR) definitions without cross-team consensus.
3. **No Redundant Overwrites:** Follow the repository modular architecture; keep independent implementations in their assigned directory namespaces.
4. **Hardware Awareness:** Keep embedded target constraints (NVIDIA Jetson Nano 4GB memory limits) in mind for all algorithmic implementations.

## Testing Requirements

Before opening a pull request into `develop`, verify that all relevant component tests pass:
- **Layer 1 (C++ DSL):** `make -C layer1/cpp_dsl check`
- **Layer 1 (JSON):** `make -C layer1/json test`
- **Layer 2 (QMU Compiler):** `make -C layer2/qmu test`
- **Layer 3 (Simulator):** `python simulator/python/run_tests.py`
- **Integration Tests:** Verify pipeline and shared circuit benchmarks.
