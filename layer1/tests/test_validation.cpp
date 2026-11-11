// Checks every validation rule on the Layer 1 checklist + "bad input never crashes".
// usage: test_validation <samples_dir>
#include "mini_test.h"

using namespace qq;

// helper: wrap operations text in a valid 2-qubit, 2-clbit circuit
static std::string circ(const std::string& ops, int nq = 2, int nc = 2) {
    return "{\"num_qubits\":" + std::to_string(nq) + ",\"num_clbits\":" +
           std::to_string(nc) + ",\"operations\":[" + ops + "]}";
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "samples";

    // --- the 3 shared circuits + extra sample load and validate ---
    for (const char* f : {"bell", "ghz", "qft3", "gate_zoo"}) {
        try {
            Circuit c = circuit_from_json_file(dir + "/" + f + ".json");
            CHECK(!c.ops.empty());
        } catch (const std::exception& e) {
            ++g_checks; ++g_failed;
            std::cerr << "  FAIL loading " << f << ": " << e.what() << "\n";
        }
    }

    // --- the 5 required validation catches ---
    expect_error("invalid qubit index",
                 circ("{\"name\":\"cx\",\"qubits\":[0,5]}"), "out of range");
    expect_error("negative qubit index",
                 circ("{\"name\":\"h\",\"qubits\":[-1]}"), "out of range");
    expect_error("unknown gate",
                 circ("{\"name\":\"foo\",\"qubits\":[0]}"), "unknown gate");
    expect_error("missing parameter",
                 circ("{\"name\":\"rz\",\"qubits\":[0]}"), "parameter(s)");
    expect_error("extra parameter",
                 circ("{\"name\":\"h\",\"qubits\":[0],\"params\":[1.0]}"), "parameter(s)");
    expect_error("empty circuit", circ(""), "empty");
    expect_error("duplicate qubits",
                 circ("{\"name\":\"cx\",\"qubits\":[1,1]}"), "duplicate");

    // --- extra arity / measure rules ---
    expect_error("wrong qubit count",
                 circ("{\"name\":\"cx\",\"qubits\":[0]}"), "qubit(s)");
    expect_error("measure without clbits",
                 circ("{\"name\":\"measure\",\"qubits\":[0]}"), "clbits");
    expect_error("measure clbit out of range",
                 circ("{\"name\":\"measure\",\"qubits\":[0],\"clbits\":[9]}"), "out of range");
    expect_error("clbits on non-measure",
                 circ("{\"name\":\"h\",\"qubits\":[0],\"clbits\":[0]}"), "only allowed");
    expect_error("zero qubits",
                 "{\"num_qubits\":0,\"operations\":[{\"name\":\"h\",\"qubits\":[0]}]}",
                 "at least 1");

    // --- malformed input: must be a clear error, never a crash ---
    expect_error("not json", "this is not json", "not valid JSON");
    expect_error("empty text", "", "not valid JSON");
    expect_error("top-level array", "[1,2,3]", "must be an object");
    expect_error("missing num_qubits", "{\"operations\":[]}", "num_qubits");
    expect_error("missing operations", "{\"num_qubits\":1}", "operations");
    expect_error("num_qubits is a string",
                 "{\"num_qubits\":\"2\",\"operations\":[]}", "integer");
    expect_error("qubit index is float",
                 circ("{\"name\":\"h\",\"qubits\":[0.5]}"), "integer");
    expect_error("param is a string",
                 circ("{\"name\":\"rz\",\"qubits\":[0],\"params\":[\"pi\"]}"), "numbers");
    expect_error("typo in field name",
                 circ("{\"name\":\"h\",\"qubit\":[0]}"), "unknown field");
    expect_error("operation not an object", circ("42"), "JSON object");
    expect_error("missing gate name", circ("{\"qubits\":[0]}"), "name");

    // --- huge numbers must be rejected, never wrap around silently ---
    expect_error("num_qubits too large for int",
                 "{\"num_qubits\":99999999999,\"operations\":[{\"name\":\"h\",\"qubits\":[0]}]}",
                 "out of range");
    expect_error("qubit index 2^32 (would wrap to 0)",
                 circ("{\"name\":\"h\",\"qubits\":[4294967296]}"), "out of range");
    expect_error("qubit index hugely negative",
                 circ("{\"name\":\"h\",\"qubits\":[-99999999999]}"), "out of range");
    expect_error("clbit index 2^32 (would wrap to 0)",
                 circ("{\"name\":\"measure\",\"qubits\":[0],\"clbits\":[4294967296]}"),
                 "out of range");
    expect_error("num_clbits too large for int",
                 "{\"num_qubits\":1,\"num_clbits\":99999999999,\"operations\":[{\"name\":\"h\",\"qubits\":[0]}]}",
                 "out of range");
    expect_error("parameter 1e999 overflows a double",
                 circ("{\"name\":\"rz\",\"qubits\":[0],\"params\":[1e999]}"),
                 "not valid JSON");

    // --- missing file ---
    ++g_checks;
    try {
        circuit_from_json_file(dir + "/does_not_exist.json");
        ++g_failed; std::cerr << "  FAIL: missing file gave no error\n";
    } catch (const CircuitError& e) {
        CHECK(std::string(e.what()).find("cannot open") != std::string::npos);
    }

    // --- validate() also protects IR objects built by hand in C++ ---
    Circuit c; c.num_qubits = 1;
    c.ops.push_back({"h", {3}, {}, {}});
    ++g_checks;
    try { validate(c); ++g_failed; std::cerr << "  FAIL: hand-built bad IR accepted\n"; }
    catch (const CircuitError&) {}

    return finish("test_validation");
}
