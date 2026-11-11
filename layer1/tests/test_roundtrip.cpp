// Round-trip checklist item:  JSON -> IR -> JSON  must give the same circuit.
// usage: test_roundtrip <samples_dir>
#include <fstream>
#include <nlohmann/json.hpp>
#include <sstream>

#include "mini_test.h"

using namespace qq;
using nlohmann::json;

static std::string read_file(const std::string& p) {
    std::ifstream f(p);
    std::stringstream ss; ss << f.rdbuf();
    return ss.str();
}

int main(int argc, char** argv) {
    const std::string dir = argc > 1 ? argv[1] : "samples";

    for (const char* f : {"bell", "ghz", "qft3", "gate_zoo"}) {
        const std::string path = dir + "/" + f + ".json";
        const std::string original_text = read_file(path);
        try {
            Circuit a = circuit_from_json_file(path);   // JSON -> IR
            std::string out = a.toJSON();               // IR -> JSON
            Circuit b = circuit_from_json_text(out);    // JSON -> IR again

            CHECK(a == b);                                       // same IR
            CHECK(json::parse(original_text) == json::parse(out)); // same JSON
            CHECK(out == b.toJSON());                            // stable output
        } catch (const std::exception& e) {
            ++g_checks; ++g_failed;
            std::cerr << "  FAIL round-trip " << f << ": " << e.what() << "\n";
        }
    }

    // Exact angle survival (pi/4 must come back bit-for-bit identical)
    Circuit q = circuit_from_json_file(dir + "/qft3.json");
    Circuit q2 = circuit_from_json_text(q.toJSON());
    CHECK(q.ops[2].params[0] == q2.ops[2].params[0]);

    return finish("test_roundtrip");
}
