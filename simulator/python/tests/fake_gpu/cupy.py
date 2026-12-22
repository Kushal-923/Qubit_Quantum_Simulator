"""A stand-in for CuPy, used only by run_tests.py on machines without an NVIDIA GPU.

It is NumPy underneath, but its arrays behave like CuPy's in the ways the simulator relies on
(they must be copied to the CPU with .get(), and memory is reported by cuda.Device().mem_info),
so the simulator's GPU code path can be checked anywhere. It proves the code path, not the speed:
on the Jetson, run `python3 run_tests.py --gpu` to check the real GPU.
"""
import numpy as _np


class ndarray(_np.ndarray):
    def get(self):
        return _np.asarray(self).copy()


def zeros(shape, dtype=float):
    return _np.zeros(shape, dtype=dtype).view(ndarray)


class _Device:
    mem_info = (6 * 2 ** 30, 8 * 2 ** 30)            # (free, total) bytes, like an 8 GB Jetson


class cuda:
    @staticmethod
    def Device(*_):
        return _Device()
