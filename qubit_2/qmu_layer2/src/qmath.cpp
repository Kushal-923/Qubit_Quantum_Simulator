// qmath.cpp - the maths: gate matrices (Qiskit conventions), ZYZ angles, a small
// state-vector simulator (for Check 3) and an exact commutation test (for the
// commutation-aware scheduler)
#include "layer2.hpp"

#include <algorithm>
#include <cmath>

namespace qmu {

Mat2 matrix_1q(const Op& o) {
    const cplx i(0, 1);
    auto u3 = [&](double t, double p, double l) {
        return Mat2{std::cos(t / 2), -std::exp(i * l) * std::sin(t / 2), std::exp(i * p) * std::sin(t / 2),
                    std::exp(i * (p + l)) * std::cos(t / 2)};
    };
    const double r = 1.0 / std::sqrt(2.0);
    switch (o.gate) {
        case Gate::I: return {1, 0, 0, 1};
        case Gate::X: return {0, 1, 1, 0};
        case Gate::Y: return {0, -i, i, 0};
        case Gate::Z: return {1, 0, 0, -1};
        case Gate::H: return {r, r, r, -r};
        case Gate::S: return {1, 0, 0, i};
        case Gate::SDG: return {1, 0, 0, -i};
        case Gate::T: return {1, 0, 0, std::exp(i * (kPi / 4))};
        case Gate::TDG: return {1, 0, 0, std::exp(-i * (kPi / 4))};
        case Gate::RX: return {std::cos(o.a / 2), -i * std::sin(o.a / 2), -i * std::sin(o.a / 2), std::cos(o.a / 2)};
        case Gate::RY: return {std::cos(o.a / 2), -std::sin(o.a / 2), std::sin(o.a / 2), std::cos(o.a / 2)};
        case Gate::RZ: return {std::exp(-i * (o.a / 2)), 0, 0, std::exp(i * (o.a / 2))};
        case Gate::U1: return {1, 0, 0, std::exp(i * o.a)};
        case Gate::U2: return u3(kHalfPi, o.a, o.b);
        case Gate::U3: return u3(o.a, o.b, o.c);
        default: throw std::logic_error("matrix_1q: " + quokka::gate_name(o.gate) + " is not a 1-qubit gate");
    }
}

Mat2 mat_mul(const Mat2& x, const Mat2& y) {
    return {x.a * y.a + x.b * y.c, x.a * y.b + x.b * y.d, x.c * y.a + x.d * y.c, x.c * y.b + x.d * y.d};
}

bool same_up_to_phase(const Mat2& x, const Mat2& y, double tol) {
    const cplx xs[4] = {x.a, x.b, x.c, x.d}, ys[4] = {y.a, y.b, y.c, y.d};
    int big = 0;
    for (int k = 1; k < 4; ++k)
        if (std::abs(xs[k]) > std::abs(xs[big])) big = k;
    if (std::abs(ys[big]) < 1e-12) return false;
    const cplx ph = xs[big] / ys[big];
    if (std::abs(std::abs(ph) - 1.0) > tol) return false;
    for (int k = 0; k < 4; ++k)
        if (std::abs(xs[k] - ph * ys[k]) > tol) return false;
    return true;
}

// U = e^{i alpha} RZ(phi) RY(theta) RZ(lam):
//   V = U / sqrt(det U) = [[cos(t/2) e^{-i(p+l)/2}, ...], [sin(t/2) e^{i(p-l)/2}, ...]]
//   theta = 2 atan2(|V10|, |V00|),  phi + lam = -2 arg V00,  phi - lam = 2 arg V10
Zyz zyz(const Mat2& u) {
    const cplx det = u.a * u.d - u.b * u.c;
    const double alpha = std::arg(det) / 2.0;
    const cplx ph = std::exp(cplx(0, -alpha));
    const cplx v00 = u.a * ph, v10 = u.c * ph;
    const double a_abs = std::abs(v00), b_abs = std::abs(v10);
    const double theta = 2.0 * std::atan2(b_abs, a_abs);
    const double arg_a = a_abs > 1e-12 ? std::arg(v00) : 0.0;
    const double arg_b = b_abs > 1e-12 ? std::arg(v10) : 0.0;
    return {theta, arg_b - arg_a, -arg_b - arg_a};
}

double normalize_angle(double a) {
    double t = std::fmod(a, 2 * kPi);
    if (t <= -kPi) t += 2 * kPi;
    else if (t > kPi) t -= 2 * kPi;
    return t;
}

// ------------------------------------------------------------- state vector
// qubit q is bit q of the amplitude index
StateVector::StateVector(int nqubits) : n_(nqubits) {
    if (nqubits < 0 || nqubits > 30) throw std::logic_error("StateVector: bad size");
    re_.assign(std::size_t(1) << nqubits, 0.0);
    im_.assign(re_.size(), 0.0);
    re_[0] = 1.0;
}

std::vector<cplx> StateVector::amps() const {
    std::vector<cplx> v(re_.size());
    for (std::size_t k = 0; k < v.size(); ++k) v[k] = cplx(re_[k], im_[k]);
    return v;
}

void StateVector::set_basis(std::size_t k) {
    std::fill(re_.begin(), re_.end(), 0.0);
    std::fill(im_.begin(), im_.end(), 0.0);
    re_.at(k) = 1.0;
}

// amplitudes are visited in pairs (bit q = 0, bit q = 1): half the iterations, no branch
void StateVector::one(int q, const Mat2& m) {
    const std::size_t bit = std::size_t(1) << q, n = re_.size();
    const double ar = m.a.real(), ai = m.a.imag(), br = m.b.real(), bi = m.b.imag();
    const double cr = m.c.real(), ci = m.c.imag(), dr = m.d.real(), di = m.d.imag();
    double* re = re_.data();
    double* im = im_.data();
    if (br == 0 && bi == 0 && cr == 0 && ci == 0) {           // diagonal: Z S T RZ U1 ...
        const bool a_one = ar == 1 && ai == 0;
        for (std::size_t base = 0; base < n; base += bit << 1)
            for (std::size_t k = base; k < base + bit; ++k) {
                if (!a_one) {
                    const double xr = re[k], xi = im[k];
                    re[k] = ar * xr - ai * xi;
                    im[k] = ar * xi + ai * xr;
                }
                const std::size_t j = k | bit;
                const double yr = re[j], yi = im[j];
                re[j] = dr * yr - di * yi;
                im[j] = dr * yi + di * yr;
            }
        return;
    }
    for (std::size_t base = 0; base < n; base += bit << 1)
        for (std::size_t k = base; k < base + bit; ++k) {
            const std::size_t j = k | bit;
            const double xr = re[k], xi = im[k], yr = re[j], yi = im[j];
            re[k] = ar * xr - ai * xi + br * yr - bi * yi;
            im[k] = ar * xi + ai * xr + br * yi + bi * yr;
            re[j] = cr * xr - ci * xi + dr * yr - di * yi;
            im[j] = cr * xi + ci * xr + dr * yi + di * yr;
        }
}

void StateVector::cx(int c, int t) {
    const std::size_t cb = std::size_t(1) << c, tb = std::size_t(1) << t, n = re_.size();
    for (std::size_t base = 0; base < n; base += tb << 1)
        for (std::size_t k = base; k < base + tb; ++k)
            if (k & cb) {
                std::swap(re_[k], re_[k | tb]);
                std::swap(im_[k], im_[k | tb]);
            }
}

void StateVector::cz(int a, int b) {
    const std::size_t ab = (std::size_t(1) << a) | (std::size_t(1) << b);
    for (std::size_t k = 0; k < re_.size(); ++k)
        if ((k & ab) == ab) {
            re_[k] = -re_[k];
            im_[k] = -im_[k];
        }
}

void StateVector::swap(int a, int b) {
    const std::size_t ab = std::size_t(1) << a, bb = std::size_t(1) << b;
    for (std::size_t k = 0; k < re_.size(); ++k)
        if ((k & ab) && !(k & bb)) {
            std::swap(re_[k], re_[(k & ~ab) | bb]);
            std::swap(im_[k], im_[(k & ~ab) | bb]);
        }
}

void StateVector::apply(const Op& op) {
    switch (op.gate) {
        case Gate::BARRIER: return;
        case Gate::MEASURE: throw std::logic_error("StateVector::apply: MEASURE needs an ancilla");
        case Gate::CX: cx(op.q0, op.q1); return;
        case Gate::CZ: cz(op.q0, op.q1); return;
        case Gate::SWAP: swap(op.q0, op.q1); return;
        default: one(op.q0, matrix_1q(op));
    }
}

bool states_equal(const std::vector<cplx>& a, const std::vector<cplx>& b, double tol) {
    if (a.size() != b.size() || a.empty()) return false;
    std::size_t big = 0;
    for (std::size_t k = 1; k < a.size(); ++k)
        if (std::abs(a[k]) > std::abs(a[big])) big = k;
    if (std::abs(b[big]) < 1e-9) return false;
    const cplx ph = a[big] / b[big];
    if (std::abs(std::abs(ph) - 1.0) > tol) return false;
    for (std::size_t k = 0; k < a.size(); ++k)
        if (std::abs(a[k] - ph * b[k]) > tol) return false;
    return true;
}

// ------------------------------------------------------------- commutation
namespace {

std::vector<int> qubits_of(const Op& op, int nqubits) {
    if (op.gate == Gate::BARRIER) {
        std::vector<int> all(static_cast<std::size_t>(nqubits));
        for (int q = 0; q < nqubits; ++q) all[static_cast<std::size_t>(q)] = q;
        return all;
    }
    if (quokka::is_two_qubit(op.gate)) return {op.q0, op.q1};
    return {op.q0};
}

// matrix of `op` on the local qubits `wires` (column j = op applied to basis state j)
std::vector<cplx> local_matrix(const Op& op, const std::vector<int>& wires) {
    const int k = static_cast<int>(wires.size());
    const std::size_t dim = std::size_t(1) << k;
    Op o = op;
    auto local = [&](int q) {
        return static_cast<int>(std::find(wires.begin(), wires.end(), q) - wires.begin());
    };
    o.q0 = local(op.q0);
    if (quokka::is_two_qubit(op.gate)) o.q1 = local(op.q1);
    std::vector<cplx> m(dim * dim);
    StateVector s(k);
    for (std::size_t j = 0; j < dim; ++j) {
        s.set_basis(j);
        s.apply(o);
        for (std::size_t r = 0; r < dim; ++r) m[r * dim + j] = s.amp(r);
    }
    return m;
}

}  // namespace

bool ops_commute(const Op& a, const Op& b, int nqubits) {
    const auto qa = qubits_of(a, nqubits), qb = qubits_of(b, nqubits);
    bool shared = false;
    for (int x : qa)
        if (std::find(qb.begin(), qb.end(), x) != qb.end()) shared = true;
    if (!shared) return true;
    // measurements and barriers on a shared qubit never swap places (the safe answer)
    if (a.gate == Gate::MEASURE || a.gate == Gate::BARRIER || b.gate == Gate::MEASURE || b.gate == Gate::BARRIER)
        return false;
    if (quokka::is_diagonal(a.gate) && quokka::is_diagonal(b.gate)) return true;
    std::vector<int> wires = qa;
    for (int x : qb)
        if (std::find(wires.begin(), wires.end(), x) == wires.end()) wires.push_back(x);
    const auto ma = local_matrix(a, wires), mb = local_matrix(b, wires);
    const std::size_t dim = std::size_t(1) << wires.size();
    for (std::size_t r = 0; r < dim; ++r)
        for (std::size_t c = 0; c < dim; ++c) {
            cplx ab = 0, ba = 0;
            for (std::size_t k = 0; k < dim; ++k) {
                ab += ma[r * dim + k] * mb[k * dim + c];
                ba += mb[r * dim + k] * ma[k * dim + c];
            }
            if (std::abs(ab - ba) > 1e-9) return false;
        }
    return true;
}

}  // namespace qmu
