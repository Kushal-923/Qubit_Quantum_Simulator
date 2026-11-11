// circuit_json.cpp -- the ONE place where JSON <-> IR conversion happens.
//
// JSON schema (see README.md):
// {
//   "name": "bell",                 (optional, default "circuit")
//   "num_qubits": 2,                (required, integer >= 1)
//   "num_clbits": 2,                (optional, default 0)
//   "operations": [                 (required, non-empty array)
//     {"name": "h",  "qubits": [0]},
//     {"name": "rz", "qubits": [0], "params": [1.5707963267948966]},
//     {"name": "measure", "qubits": [0], "clbits": [0]}
//   ]
// }
#include <climits>
#include <fstream>
#include <nlohmann/json.hpp>
#include <set>
#include <sstream>

#include "circuit.h"

namespace qq {
using nlohmann::json;
using nlohmann::ordered_json;

namespace {

void only_keys(const json& obj, const std::set<std::string>& allowed,
               const std::string& ctx) {
    for (auto it = obj.begin(); it != obj.end(); ++it)
        if (!allowed.count(it.key()))
            throw CircuitError(ctx + "unknown field '" + it.key() +
                               "' (check spelling)");
}

int to_int(const json& v, const std::string& ctx) {
    if (!v.is_number_integer())
        throw CircuitError(ctx + "must be an integer, got " + v.dump());
    // Check the range BEFORE converting, so huge numbers can never wrap
    // around silently (e.g. 4294967296 must not become 0).
    if (v.is_number_unsigned()) {
        if (v.get<unsigned long long>() > static_cast<unsigned long long>(INT_MAX))
            throw CircuitError(ctx + "number out of range (too large): " + v.dump());
        return static_cast<int>(v.get<unsigned long long>());
    }
    const long long x = v.get<long long>();
    if (x < INT_MIN || x > INT_MAX)
        throw CircuitError(ctx + "number out of range (too small): " + v.dump());
    return static_cast<int>(x);
}

std::vector<int> int_array(const json& obj, const char* key,
                           const std::string& ctx) {
    const json& a = obj.at(key);
    if (!a.is_array())
        throw CircuitError(ctx + "'" + key + "' must be an array");
    std::vector<int> out;
    for (auto& e : a) out.push_back(to_int(e, ctx + "'" + key + "' entry "));
    return out;
}

Operation op_from_json(const json& j, size_t i) {
    const std::string ctx = "operation #" + std::to_string(i) + ": ";
    if (!j.is_object()) throw CircuitError(ctx + "must be a JSON object");
    only_keys(j, {"name", "qubits", "params", "clbits"}, ctx);

    Operation op;
    if (!j.contains("name") || !j["name"].is_string())
        throw CircuitError(ctx + "missing 'name' (string)");
    op.name = j["name"].get<std::string>();
    if (!j.contains("qubits"))
        throw CircuitError(ctx + "missing 'qubits' (array of integers)");
    op.qubits = int_array(j, "qubits", ctx);

    if (j.contains("params")) {
        if (!j["params"].is_array())
            throw CircuitError(ctx + "'params' must be an array");
        for (auto& p : j["params"]) {
            if (!p.is_number())
                throw CircuitError(ctx + "'params' entries must be numbers");
            op.params.push_back(p.get<double>());
        }
    }
    if (j.contains("clbits")) op.clbits = int_array(j, "clbits", ctx);
    return op;
}

}  // namespace

static Circuit build_circuit(const json& j);

Circuit circuit_from_json_text(const std::string& text) {
    json j;
    try {
        j = json::parse(text);
    } catch (const json::exception& e) {  // parse errors AND number overflow (e.g. 1e999)
        throw CircuitError(std::string("input is not valid JSON: ") + e.what());
    }
    try {
        return build_circuit(j);
    } catch (const json::exception& e) {  // safety net: never leak a library error
        throw CircuitError(std::string("invalid value in JSON: ") + e.what());
    }
}

static Circuit build_circuit(const json& j) {
    if (!j.is_object())
        throw CircuitError("top level of the JSON must be an object");
    only_keys(j, {"name", "num_qubits", "num_clbits", "operations"}, "circuit: ");

    Circuit c;
    if (j.contains("name")) {
        if (!j["name"].is_string())
            throw CircuitError("circuit: 'name' must be a string");
        c.name = j.at("name").get<std::string>();
    }
    if (!j.contains("num_qubits"))
        throw CircuitError("circuit: missing required field 'num_qubits'");
    c.num_qubits = to_int(j["num_qubits"], "circuit: 'num_qubits' ");
    if (j.contains("num_clbits"))
        c.num_clbits = to_int(j["num_clbits"], "circuit: 'num_clbits' ");
    if (!j.contains("operations"))
        throw CircuitError("circuit: missing required field 'operations'");
    if (!j["operations"].is_array())
        throw CircuitError("circuit: 'operations' must be an array");

    size_t i = 0;
    for (auto& oj : j["operations"]) c.ops.push_back(op_from_json(oj, i++));

    validate(c);  // semantic checks (ranges, arity, duplicates, ...)
    return c;
}

Circuit circuit_from_json_file(const std::string& path) {
    std::ifstream f(path);
    if (!f) throw CircuitError("cannot open file: " + path);
    std::stringstream ss;
    ss << f.rdbuf();
    return circuit_from_json_text(ss.str());
}

std::string Circuit::toJSON(int indent) const {
    ordered_json j;
    j["name"] = name;
    j["num_qubits"] = num_qubits;
    j["num_clbits"] = num_clbits;
    ordered_json ops_j = ordered_json::array();
    for (const Operation& op : ops) {
        ordered_json o;
        o["name"] = op.name;
        o["qubits"] = op.qubits;
        if (!op.params.empty()) o["params"] = op.params;
        if (!op.clbits.empty()) o["clbits"] = op.clbits;
        ops_j.push_back(o);
    }
    j["operations"] = ops_j;
    return j.dump(indent);
}

}  // namespace qq
