// frontend.cpp - reading Layer 2's input, and saving .qc files
//
//   * Layer 1's <name>_decomposed.cpp is read as text, never compiled or run. We take
//     <ns>::Circuit c(N[, "name"[, bits]]);  c.gate(...);  return c;  with several
//     statements per line, chained calls like c.h(0).cx(0, 1), comments, and angles
//     made of numbers, + - * / ( ) and pi. Loops, variables and ifs are refused (E303):
//     run the file through Layer 1 first.
//   * a .qc file (team IR) goes through quokka::read_circuit. It has no classical
//     bits, so MEASURE q writes bit q.
#include "layer2.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <sstream>

namespace qmu {

namespace fs = std::filesystem;

namespace {

constexpr std::size_t kMaxExpression = 200;      // characters in one number / angle

std::string clip(const std::string& s, std::size_t n = 40) {
    std::string out;
    for (char ch : s.substr(0, n))
        out += (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) ? '?' : ch;
    return out;
}

std::string trim(const std::string& s) {
    std::size_t a = 0, b = s.size();
    while (a < b && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    while (b > a && std::isspace(static_cast<unsigned char>(s[b - 1]))) --b;
    return s.substr(a, b - a);
}

bool ident_char(char ch) { return std::isalnum(static_cast<unsigned char>(ch)) || ch == '_'; }

// ------------------------------------------------------------- safe arithmetic
// a tiny calculator: numbers, + - * /, brackets and pi; the answer must be finite
class Expr {
public:
    Expr(const std::string& text, int line) : s_(text), line_(line) {}

    double run() {
        if (trim(s_).empty() || s_.size() > kMaxExpression)
            fail("cannot read the number '" + clip(trim(s_)) + "'");
        const double v = sum(0);
        skip();
        if (i_ != s_.size()) bad();
        if (!std::isfinite(v)) fail("'" + clip(trim(s_)) + "' is NaN or infinity");
        return v;
    }

private:
    [[noreturn]] void fail(const std::string& m) const { throw Error("E303", m, line_); }
    [[noreturn]] void bad() const {
        fail("only numbers, + - * / and pi are allowed in '" + clip(trim(s_)) + "'");
    }
    void skip() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
    }
    bool eat(char ch) {
        skip();
        if (i_ < s_.size() && s_[i_] == ch) { ++i_; return true; }
        return false;
    }
    double sum(int d) {
        double v = product(d);
        for (;;) {
            if (eat('+')) v += product(d);
            else if (eat('-')) v -= product(d);
            else return v;
        }
    }
    double product(int d) {
        double v = unary(d);
        for (;;) {
            if (eat('*')) {
                v *= unary(d);
            } else if (eat('/')) {
                const double r = unary(d);
                if (r == 0.0) fail("division by zero in '" + clip(trim(s_)) + "'");
                v /= r;
            } else {
                return v;
            }
        }
    }
    double unary(int d) {
        if (d > 50) fail("expression too deeply nested: '" + clip(trim(s_)) + "'");
        if (eat('+')) return unary(d + 1);
        if (eat('-')) return -unary(d + 1);
        return primary(d);
    }
    double primary(int d) {
        skip();
        if (i_ >= s_.size()) bad();
        if (eat('(')) {
            const double v = sum(d + 1);
            if (!eat(')')) bad();
            return v;
        }
        const char ch = s_[i_];
        if (std::isalpha(static_cast<unsigned char>(ch)) || ch == '_') {
            std::size_t j = i_;
            while (j < s_.size() && ident_char(s_[j])) ++j;
            const std::string id = s_.substr(i_, j - i_);
            if (id != "pi" && id != "PI" && id != "M_PI") bad();
            i_ = j;
            return kPi;
        }
        if (!std::isdigit(static_cast<unsigned char>(ch)) && ch != '.') bad();
        std::size_t j = i_;
        while (j < s_.size() && (std::isdigit(static_cast<unsigned char>(s_[j])) || s_[j] == '.')) ++j;
        if (j < s_.size() && (s_[j] == 'e' || s_[j] == 'E')) {
            std::size_t k = j + 1;
            if (k < s_.size() && (s_[k] == '+' || s_[k] == '-')) ++k;
            if (k < s_.size() && std::isdigit(static_cast<unsigned char>(s_[k]))) {
                while (k < s_.size() && std::isdigit(static_cast<unsigned char>(s_[k]))) ++k;
                j = k;
            }
        }
        const std::string lit = s_.substr(i_, j - i_);
        char* end = nullptr;
        errno = 0;
        const double v = std::strtod(lit.c_str(), &end);
        if (lit.empty() || end != lit.c_str() + lit.size()) bad();      // "1.2.3", "."
        if (errno == ERANGE && !std::isfinite(v)) fail("number too large in '" + clip(trim(s_)) + "'");
        // C++ literal suffix 1.5f / 2.0L
        if (j < s_.size() && (s_[j] == 'f' || s_[j] == 'F' || s_[j] == 'l' || s_[j] == 'L') &&
            (j + 1 >= s_.size() || !ident_char(s_[j + 1])))
            ++j;
        i_ = j;
        if (i_ < s_.size() && ident_char(s_[i_])) bad();                // 0x10, 1abc
        return v;
    }

    const std::string& s_;
    std::size_t i_ = 0;
    int line_;
};

int parse_int(const std::string& text, int line) {
    const double v = parse_number(text, line);
    if (v != std::floor(v) || std::abs(v) > 1e9)
        throw Error("E303", "'" + clip(trim(text)) + "' must be a whole number", line);
    return static_cast<int>(v);
}

// ------------------------------------------------------------- statements
struct Stmt {
    int line;
    std::string text;
};

// Cut the source into statements. Comments go (but not inside "strings"), a statement
// ends at ';' outside brackets or at '{' / '}', and '#' lines are skipped. Each
// statement keeps the line it starts on, for error messages.
std::vector<Stmt> statements(const std::string& text) {
    std::vector<Stmt> out;
    std::string buf;
    int start = 0, depth = 0, line = 1;
    bool at_line_start = true;
    const std::size_t n = text.size();
    std::size_t i = 0;
    auto flush = [&]() {
        std::string st = trim(buf);
        if (!st.empty()) out.push_back({start, st});
        buf.clear();
    };
    while (i < n) {
        const char ch = text[i];
        if (ch == '\n') { ++line; at_line_start = true; buf += ' '; ++i; continue; }
        if (at_line_start && (ch == ' ' || ch == '\t' || ch == '\r')) { buf += ' '; ++i; continue; }
        if (at_line_start && ch == '#') {                       // preprocessor line
            const std::size_t j = text.find('\n', i);
            i = j == std::string::npos ? n : j;
            continue;
        }
        at_line_start = false;
        if (text.compare(i, 2, "//") == 0) {
            const std::size_t j = text.find('\n', i);
            i = j == std::string::npos ? n : j;
            continue;
        }
        if (text.compare(i, 2, "/*") == 0) {
            const std::size_t j = text.find("*/", i + 2);
            if (j == std::string::npos) throw Error("E303", "comment '/*' is never closed", line);
            line += static_cast<int>(std::count(text.begin() + static_cast<long>(i),
                                                text.begin() + static_cast<long>(j), '\n'));
            buf += ' ';
            i = j + 2;
            continue;
        }
        if (ch == '"') {
            std::size_t j = i + 1;
            while (j < n && text[j] != '"') {
                if (text[j] == '\n') throw Error("E303", "text in quotes is not closed", line);
                j += text[j] == '\\' ? 2 : 1;
            }
            if (j >= n) throw Error("E303", "text in quotes is not closed", line);
            if (!start) start = line;
            buf.append(text, i, j - i + 1);
            i = j + 1;
            continue;
        }
        if (ch == '(') {
            ++depth;
        } else if (ch == ')') {
            if (--depth < 0) throw Error("E303", "')' without a matching '('", line);
        }
        if (depth == 0 && (ch == ';' || ch == '{' || ch == '}')) {
            flush();
            start = 0;
            ++i;
            continue;
        }
        if (!start && !std::isspace(static_cast<unsigned char>(ch))) start = line;
        buf += ch;
        ++i;
    }
    if (depth != 0) throw Error("E303", "'(' is never closed", start ? start : line);
    if (!trim(buf).empty())
        throw Error("E303", "statement is missing its ';': " + clip(trim(buf), 60), start ? start : line);
    return out;
}

// split 'a, (b, c), "x,y"' at top-level commas
std::vector<std::string> split_args(const std::string& s) {
    std::vector<std::string> parts;
    std::string cur;
    int depth = 0;
    bool quote = false;
    for (std::size_t i = 0; i < s.size(); ++i) {
        const char ch = s[i];
        if (quote) {
            cur += ch;
            if (ch == '\\' && i + 1 < s.size()) cur += s[++i];
            else if (ch == '"') quote = false;
            continue;
        }
        if (ch == '"') quote = true;
        else if (ch == '(') ++depth;
        else if (ch == ')') --depth;
        if (ch == ',' && depth == 0) {
            parts.push_back(trim(cur));
            cur.clear();
            continue;
        }
        cur += ch;
    }
    if (!trim(cur).empty() || !parts.empty()) parts.push_back(trim(cur));
    return parts;
}

std::string unquote(const std::string& s, int line) {
    if (s.size() < 2 || s.front() != '"' || s.back() != '"')
        throw Error("E303", "expected a name in quotes, got " + clip(s), line);
    std::string out;
    for (std::size_t i = 1; i + 1 < s.size(); ++i) {
        char ch = s[i];
        if (ch == '\\' && i + 2 < s.size()) {
            const char e = s[++i];
            ch = (e == 'n' || e == 't' || e == 'r') ? ' ' : e;
        }
        out += (static_cast<unsigned char>(ch) < 0x20 || ch == 0x7f) ? '?' : ch;
        if (out.size() >= 200) break;
    }
    return out;
}

// ------------------------------------------------------------- statement shapes
struct Cursor {
    const std::string& s;
    std::size_t i = 0;
    void ws() {
        while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    }
    bool end() { ws(); return i >= s.size(); }
    bool lit(const char* t) {
        ws();
        const std::string w(t);
        if (s.compare(i, w.size(), w) == 0) { i += w.size(); return true; }
        return false;
    }
    bool ident(std::string& out) {
        ws();
        if (i >= s.size() || !(std::isalpha(static_cast<unsigned char>(s[i])) || s[i] == '_')) return false;
        std::size_t j = i + 1;
        while (j < s.size() && ident_char(s[j])) ++j;
        out = s.substr(i, j - i);
        i = j;
        return true;
    }
    bool word(const char* w) {
        const std::size_t save = i;
        std::string id;
        if (ident(id) && id == w) return true;
        i = save;
        return false;
    }
    // '(' ... ')' with nested parentheses and "strings"; inner text without the parens
    bool parens(std::string& inner) {
        ws();
        if (i >= s.size() || s[i] != '(') return false;
        int depth = 0;
        bool quote = false;
        for (std::size_t j = i; j < s.size(); ++j) {
            const char ch = s[j];
            if (quote) {
                if (ch == '\\') ++j;
                else if (ch == '"') quote = false;
                continue;
            }
            if (ch == '"') quote = true;
            else if (ch == '(') ++depth;
            else if (ch == ')' && --depth == 0) {
                inner = s.substr(i + 1, j - i - 1);
                i = j + 1;
                return true;
            }
        }
        return false;
    }
    // [ns ::] Circuit
    bool circuit_type() {
        std::string id;
        if (!ident(id)) return false;
        if (id == "Circuit") return true;
        return lit("::") && word("Circuit");
    }
};

bool match_header(const std::string& st) {
    Cursor c{st};
    while (c.word("inline") || c.word("static")) {}
    std::string inner;
    if (!c.circuit_type() || !c.word("build_circuit") || !c.parens(inner)) return false;
    const std::string in = trim(inner);
    return (in.empty() || in == "void") && c.end();
}

bool match_return(const std::string& st) {
    Cursor c{st};
    std::string id;
    return c.word("return") && c.ident(id) && c.end();
}

bool match_ctor(const std::string& st, std::string& var, std::string& args) {
    Cursor c{st};
    c.word("const");
    return c.circuit_type() && c.ident(var) && c.parens(args) && c.end();
}

using Call = std::pair<std::string, std::vector<std::string>>;

bool match_calls(const std::string& st, const std::string& var, std::vector<Call>& calls) {
    Cursor c{st};
    std::string id;
    if (!c.ident(id) || id != var) return false;
    while (!c.end()) {
        std::string method, inner;
        if (!c.lit(".") || !c.ident(method) || !c.parens(inner)) return false;
        std::vector<std::string> args = split_args(inner);
        if (args.size() == 1 && args[0].empty()) args.clear();
        calls.push_back({method, args});
    }
    return !calls.empty();
}

// ------------------------------------------------------------- Layer 1 gates
struct L1Gate {
    const char* name;
    Gate gate;
    int qubits, params;
};
const L1Gate kLayer1Gates[] = {
    {"h", Gate::H, 1, 0},    {"x", Gate::X, 1, 0},     {"y", Gate::Y, 1, 0},    {"z", Gate::Z, 1, 0},
    {"s", Gate::S, 1, 0},    {"sdg", Gate::SDG, 1, 0}, {"t", Gate::T, 1, 0},    {"tdg", Gate::TDG, 1, 0},
    {"rx", Gate::RX, 1, 1},  {"ry", Gate::RY, 1, 1},   {"rz", Gate::RZ, 1, 1},  {"cx", Gate::CX, 2, 0},
    {"cz", Gate::CZ, 2, 0},  {"swap", Gate::SWAP, 2, 0}, {"ccx", Gate::CX, 3, 0},
};

Op op1(Gate g, int q, double a = 0.0) { return Op{g, q, -1, a, 0.0, 0.0}; }
Op op2(Gate g, int a, int b) { return Op{g, a, b, 0.0, 0.0, 0.0}; }

// Toffoli with controls a, b and target c: 6 CX + H/T/TDG (the same rule as Layer 1)
void push_ccx(std::vector<Op>& ops, int a, int b, int c) {
    ops.push_back(op1(Gate::H, c));   ops.push_back(op2(Gate::CX, b, c)); ops.push_back(op1(Gate::TDG, c));
    ops.push_back(op2(Gate::CX, a, c)); ops.push_back(op1(Gate::T, c));   ops.push_back(op2(Gate::CX, b, c));
    ops.push_back(op1(Gate::TDG, c)); ops.push_back(op2(Gate::CX, a, c)); ops.push_back(op1(Gate::T, b));
    ops.push_back(op1(Gate::T, c));   ops.push_back(op1(Gate::H, c));     ops.push_back(op2(Gate::CX, a, b));
    ops.push_back(op1(Gate::T, a));   ops.push_back(op1(Gate::TDG, b));   ops.push_back(op2(Gate::CX, a, b));
}

void add_call(Job& job, const std::string& method, const std::vector<std::string>& args, int line) {
    const int nq = job.circ.nqubits;
    auto qubit = [&](const std::string& a) {
        const int q = parse_int(a, line);
        if (q < 0 || q >= nq)
            throw Error("E303", "qubit " + std::to_string(q) + " does not exist (the circuit has " +
                                    std::to_string(nq) + " qubit" + (nq == 1 ? "" : "s") + ")", line);
        return q;
    };
    if (job.circ.ops.size() >= kMaxOps)
        throw Error("E303", "more than " + std::to_string(kMaxOps) + " operations", line);

    if (method == "measure_all") {
        if (!args.empty()) throw Error("E303", "measure_all() takes no arguments", line);
        if (job.nclbits < nq)
            throw Error("E303", "measure_all() needs one classical bit per qubit (the circuit has " +
                                    std::to_string(job.nclbits) + ")", line);
        for (int q = 0; q < nq; ++q) job.circ.ops.push_back(Op{Gate::MEASURE, q, q, 0.0, 0.0, 0.0});
        return;
    }
    if (method == "measure") {
        if (args.size() != 2) throw Error("E303", "measure needs (qubit, bit)", line);
        const int q = qubit(args[0]);
        const int c = parse_int(args[1], line);
        if (c < 0 || c >= job.nclbits)
            throw Error("E303", "classical bit " + std::to_string(c) + " does not exist (the circuit has " +
                                    std::to_string(job.nclbits) + " classical bits)", line);
        job.circ.ops.push_back(Op{Gate::MEASURE, q, c, 0.0, 0.0, 0.0});
        return;
    }
    const L1Gate* g = nullptr;
    for (const auto& k : kLayer1Gates)
        if (method == k.name) g = &k;
    if (!g) throw Error("E304", "unknown gate '" + clip(method) + "'", line);
    const std::size_t want = static_cast<std::size_t>(g->qubits + g->params);
    if (args.size() != want)
        throw Error("E303", "'" + method + "' needs " + std::to_string(want) + " argument" +
                                (want == 1 ? "" : "s") + ", got " + std::to_string(args.size()), line);
    std::vector<int> q;
    for (int k = 0; k < g->qubits; ++k) q.push_back(qubit(args[static_cast<std::size_t>(k)]));
    for (std::size_t a = 0; a < q.size(); ++a)
        for (std::size_t b = a + 1; b < q.size(); ++b)
            if (q[a] == q[b])
                throw Error("E303", "'" + method + "' uses qubit " + std::to_string(q[a]) + " twice", line);
    if (method == "ccx") {
        push_ccx(job.circ.ops, q[0], q[1], q[2]);
        return;
    }
    Op op{g->gate, q[0], g->qubits == 2 ? q[1] : -1, 0.0, 0.0, 0.0};
    if (g->params) op.a = parse_number(args.back(), line);
    job.circ.ops.push_back(op);
}

std::string lower(std::string s) {
    for (char& ch : s) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return s;
}

}  // namespace

// ============================================================= public
double parse_number(const std::string& text, int line) { return Expr(text, line).run(); }

Job read_layer1_cpp(const std::string& text, const std::string& source) {
    if (text.size() > kMaxInputBytes)
        throw Error("E301", source + " is larger than " + std::to_string(kMaxInputBytes >> 20) + " MiB");
    if (text.find('\0') != std::string::npos) throw Error("E301", source + " contains binary data");
    Job job;
    bool have = false;
    std::string var;
    for (const Stmt& st : statements(text)) {
        if (match_header(st.text) || match_return(st.text)) continue;
        std::string v, inner;
        if (match_ctor(st.text, v, inner)) {
            if (have) throw Error("E303", "only one Circuit per file is supported", st.line);
            std::vector<std::string> a = split_args(inner);
            if (a.empty() || a.size() > 3 || a[0].empty())
                throw Error("E303", "Circuit needs (qubits[, \"name\"[, bits]])", st.line);
            const int nq = parse_int(a[0], st.line);
            if (nq < 1) throw Error("E303", "a circuit needs at least 1 qubit", st.line);
            if (nq > kMaxIrQubits)
                throw Error("E305", "the circuit has " + std::to_string(nq) +
                                        " qubits; the team IR (quokka_ir.hpp) allows at most " +
                                        std::to_string(kMaxIrQubits), st.line);
            job.name = a.size() > 1 ? unquote(a[1], st.line) : "circuit";
            int nc = a.size() > 2 ? parse_int(a[2], st.line) : nq;
            if (nc < 0) nc = nq;                                    // Layer 1: -1 = one per qubit
            if (nc > (1 << 20)) throw Error("E303", "too many classical bits", st.line);
            job.circ.nqubits = nq;
            job.nclbits = nc;
            var = v;
            have = true;
            continue;
        }
        std::vector<Call> calls;
        if (!have || !match_calls(st.text, var, calls))
            throw Error("E303", "cannot read: " + clip(st.text, 80), st.line);
        for (const auto& [method, args] : calls) add_call(job, method, args, st.line);
    }
    if (!have) throw Error("E303", "no 'Circuit c(N);' line found in " + source);
    try {
        quokka::validate(job.circ);
    } catch (const std::exception& e) {
        throw Error("E303", e.what());
    }
    job.format = "layer1-cpp";
    return job;
}

std::string read_input_text(const std::string& path) {
    std::error_code ec;
    const fs::path p(path);
    if (!fs::exists(p, ec)) throw Error("E301", "cannot find '" + path + "'");
    if (!fs::is_regular_file(p, ec)) throw Error("E301", "'" + path + "' is not a file");
    const auto size = fs::file_size(p, ec);
    if (ec) throw Error("E301", "cannot read '" + path + "'");
    if (size > kMaxInputBytes)
        throw Error("E301", "'" + path + "' is larger than " + std::to_string(kMaxInputBytes >> 20) + " MiB");
    std::ifstream in(path, std::ios::binary);
    if (!in) throw Error("E301", "cannot open '" + path + "' (permission?)");
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (text.find('\0') != std::string::npos) throw Error("E301", "'" + path + "' contains binary data");
    return text;
}

void default_clbits(Circuit& c) {
    for (Op& op : c.ops)
        if (op.gate == Gate::MEASURE) op.q1 = op.q0;
}

int clbits_needed(const Circuit& c) {
    int top = -1;
    for (const Op& op : c.ops)
        if (op.gate == Gate::MEASURE) top = std::max(top, op.q1);
    return top + 1;
}

Job read_qc_file(const std::string& path) {
    read_input_text(path);            // existence, size and binary checks before the IR reads it
    Job job;
    try {
        job.circ = quokka::read_circuit(path);
    } catch (const std::exception& e) {
        const std::string m = e.what();
        const std::string code = m.find("Unsupported gate") != std::string::npos ? "E304" : "E303";
        throw Error(code, fs::path(path).filename().string() + ": " + m);
    }
    if (job.circ.ops.size() > kMaxOps)
        throw Error("E303", "more than " + std::to_string(kMaxOps) + " operations");
    default_clbits(job.circ);
    job.nclbits = clbits_needed(job.circ);
    job.name = fs::path(path).stem().string();
    job.format = "qc";
    return job;
}

Job load_job(const std::string& path) {
    const std::string ext = lower(fs::path(path).extension().string());
    if (ext == ".cpp" || ext == ".cc" || ext == ".cxx")
        return read_layer1_cpp(read_input_text(path), fs::path(path).filename().string());
    if (ext == ".qc") return read_qc_file(path);
    read_input_text(path);            // a missing file is E301, not E302
    throw Error("E302", "'" + fs::path(path).filename().string() +
                            "': Layer 2 reads Layer 1 .cpp files (<name>_decomposed.cpp) and .qc files");
}

std::string circuit_stem(const std::string& path) {
    std::string stem = fs::path(path).stem().string();
    const std::string tail = "_decomposed";
    if (stem.size() > tail.size() && stem.compare(stem.size() - tail.size(), tail.size(), tail) == 0)
        stem.erase(stem.size() - tail.size());
    return stem.empty() ? "circuit" : stem;
}

namespace {
// Write to <path>.tmp first, then rename it over <path>: a crash never leaves half a
// file. fs::rename also replaces an existing file on Windows (std::rename doesn't).
void replace_file(const std::string& tmp, const std::string& path) {
    std::error_code ec;
    fs::rename(tmp, path, ec);
    if (ec) {
        fs::remove(tmp, ec);
        throw Error("E309", "cannot replace '" + path + "'");
    }
}
}  // namespace

void write_file_atomic(const std::string& path, const std::string& data) {
    const std::string tmp = path + ".tmp";
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out) throw Error("E309", "cannot write '" + tmp + "'");
        out << data;
        out.close();
        if (!out) {
            std::error_code ec;
            fs::remove(tmp, ec);
            throw Error("E309", "error while writing '" + tmp + "'");
        }
    }
    replace_file(tmp, path);
}

void write_qc_file(const Circuit& c, const std::string& path) {
    const std::string tmp = path + ".tmp";
    try {
        quokka::write_circuit(c, tmp);
    } catch (const std::exception& e) {
        std::error_code ec;
        fs::remove(tmp, ec);
        const std::string m = e.what();
        const bool io = m.rfind("Cannot write", 0) == 0 || m.rfind("Failed while writing", 0) == 0;
        throw Error(io ? "E309" : "E308", m);
    }
    replace_file(tmp, path);
}

void check_qc_bits(const Circuit& c, const std::vector<int>& bit_map) {
    std::map<int, std::size_t> mem, file;          // bit -> last MEASURE that writes it
    for (std::size_t k = 0; k < c.ops.size(); ++k)
        if (c.ops[k].gate == Gate::MEASURE) {
            mem[c.ops[k].q1] = k;                  // in memory: the bit we carry in q1
            file[c.ops[k].q0] = k;                 // in the file: bit = qubit
        }
    auto lost = [&](std::size_t k) {
        throw Error("E310", "the result of measuring qubit " + std::to_string(c.ops[k].q0) + " into classical bit " +
                                std::to_string(c.ops[k].q1) + " can't be kept in a .qc file, where MEASURE q always "
                                "writes bit q; use qmu_compile, which keeps classical bits");
    };
    for (const auto& [b, k] : mem) {
        const int to = b >= 0 && b < static_cast<int>(bit_map.size()) ? bit_map[static_cast<std::size_t>(b)] : -1;
        const auto it = to < 0 ? file.end() : file.find(to);
        if (it == file.end() || it->second != k) lost(k);
    }
    // a bit that is never written must stay empty in the file too
    for (std::size_t b = 0; b < bit_map.size(); ++b)
        if (bit_map[b] >= 0 && !mem.count(static_cast<int>(b)) && file.count(bit_map[b])) lost(file[bit_map[b]]);
}

}  // namespace qmu
