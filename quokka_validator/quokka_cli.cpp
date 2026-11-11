// quokka_cli.cpp -- the `quokka` command.  The USER gives us a C++ file; we check it, compile it,
// run it to obtain the circuit, and validate that circuit.
//
//   ./quokka mycircuit.cpp          check a file
//   ./quokka                        ask for the file (or let you paste code)
//   ./quokka --stdin                read the C++ code from the keyboard / a pipe
//   ./quokka --errors               list every error code
//
// Exit codes:  0 = circuit valid | 1 = circuit invalid | 2 = input rejected (your C++ file has a problem)
//              3 = internal check after decomposition failed (bug in Quantum Quokka)
//              4 = circuit valid, but the decomposed C++ file could not be written
#include <sys/wait.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include "errors.hpp"

namespace fs = std::filesystem;

static bool g_color = true;
#define RED "\033[31m"
#define GRN "\033[32m"
#define YEL "\033[33m"
#define CYN "\033[36m"
#define BLD "\033[1m"
#define RST "\033[0m"
static const char* C(const char* c) { return g_color ? c : ""; }

// temp folder, removed automatically when the program exits (even after an error)
struct TmpDir {
    std::string dir;
    TmpDir() { char t[] = "/tmp/quokka_XXXXXX"; if (mkdtemp(t)) dir = t; }
    ~TmpDir() { if (!dir.empty()) { std::error_code ec; fs::remove_all(dir, ec); } }
};
static TmpDir g_tmp;
static bool g_step_open = false;

static std::string shq(const std::string& s) {   // safe shell quoting (spaces, quotes, ...)
    std::string o = "'";
    for (char c : s) { if (c == '\'') o += "'\\''"; else o += c; }
    return o + "'";
}
static std::string read_all(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}
static std::vector<std::string> lines_of(const std::string& s) {
    std::vector<std::string> v; std::istringstream is(s); std::string l;
    while (std::getline(is, l)) v.push_back(l);
    return v;
}
static bool contains(const std::string& s, const std::string& what) { return s.find(what) != std::string::npos; }

static void step(int n, const char* text) {
    std::printf("  [%d/4] %-34s", n, text); std::fflush(stdout); g_step_open = true;
}
static void step_ok() { std::printf("%sok%s\n", C(GRN), C(RST)); g_step_open = false; }

[[noreturn]] static void fail(const char* code, const std::vector<std::string>& details = {}) {
    if (g_step_open) { std::printf("%sFAILED%s\n", C(RED), C(RST)); g_step_open = false; }
    const quokka::ErrorInfo* e = quokka::find_error(code);
    std::printf("\n  %s[ERROR %s]%s %s\n", C(BLD RED), code, C(RST), e->title);
    for (auto& d : details) std::printf("      %s\n", d.c_str());
    std::printf("\n  %sHow to fix:%s %s\n", C(BLD), C(RST), e->fix);
    std::printf("\n  %sRESULT: INPUT REJECTED (%s)  ->  your C++ file was not checked as a circuit%s\n\n", C(BLD RED), code, C(RST));
    std::exit(2);
}

[[noreturn]] static void fail_output(const std::vector<std::string>& details) {
    const quokka::ErrorInfo* e = quokka::find_error("E113");
    std::printf("\n  %s[ERROR E113]%s %s\n", C(BLD RED), C(RST), e->title);
    for (auto& d : details) std::printf("      %s\n", d.c_str());
    std::printf("\n  %sHow to fix:%s %s\n", C(BLD), C(RST), e->fix);
    std::printf("\n  %sRESULT: circuit is VALID, but the decomposed file was NOT written (E113)%s\n\n", C(BLD RED), C(RST));
    std::exit(4);
}

static void usage(FILE* out) {
    std::fputs(
        "\nQuantum Quokka - circuit validator\n\n"
        "  ./quokka yourfile.cpp           check a C++ circuit file\n"
        "  ./quokka                        ask for the file (type 'paste' to type the code in)\n"
        "  ./quokka --stdin                read the C++ code from the keyboard (finish with Ctrl+D)\n"
        "  ./quokka --errors               list every error code and how to fix it\n\n"
        "options:  --qasm  --json FILE  --max-qubits N  --mem-gib G  --auto-mem  --quiet\n"
        "          --timeout SECONDS  --no-color  --no-decomposed-file\n\n"
        "decomposition options:\n"
        "          --toffoli strict      exact Toffoli, 15 gates (default)\n"
        "          --toffoli margolus    cheaper Toffoli, 3 cx + 4 ry; equal to ccx only up to a relative phase (warning W006)\n"
        "          --keep-ry             keep ry gates as they are (default: rewrite ry as rz-rx-rz)\n"
        "          --no-cleanup          skip the pass that deletes gates that cancel each other\n\n"
        "A valid circuit also writes <yourfile>_decomposed.cpp next to your file (the decomposed circuit, in C++).\n\n"
        "exit code: 0 valid | 1 circuit invalid | 2 your C++ file was rejected | 3 internal check failed\n"
        "           | 4 circuit valid but the decomposed file could not be written\n\n", out);
}

static void print_errors(bool markdown) {
    std::string group;
    if (markdown) std::puts("# Quantum Quokka - error and warning list\n\n"
                            "`E1xx` = problem with the C++ file you gave (input rejected) | "
                            "`E0xx` = problem inside the circuit (circuit rejected) | `Wxxx` = warning (circuit still accepted)\n");
    else std::puts("");
    for (auto& e : quokka::error_table()) {
        if (group != e.group) {
            group = e.group;
            if (markdown) std::printf("\n## %s\n\n| Code | What went wrong | How to fix |\n|---|---|---|\n", e.group);
            else std::printf("\n  %s== %s ==%s\n", C(BLD CYN), e.group, C(RST));
        }
        if (markdown) {
            std::string fix = e.fix;
            std::string one;                       // multi-line fixes (E108) become one line with <br>
            for (char c : fix) one += (c == '\n') ? std::string("<br>") : std::string(1, c);
            std::printf("| %s | %s | %s |\n", e.code, e.title, one.c_str());
        } else std::printf("  %-5s %s\n         fix: %s\n", e.code, e.title, e.fix);
    }
    std::puts("");
}

static std::string home_dir() {   // folder that holds quokka.hpp, main.cpp ... (next to this program)
    if (const char* h = std::getenv("QUOKKA_HOME")) return h;
    std::error_code ec;
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (!ec) return exe.parent_path().string();
    return ".";
}

static std::string trim(std::string s) {
    while (!s.empty() && std::isspace((unsigned char)s.back())) s.pop_back();
    size_t i = 0; while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
    s = s.substr(i);
    if (s.size() >= 2 && ((s.front() == '\'' && s.back() == '\'') || (s.front() == '"' && s.back() == '"'))) s = s.substr(1, s.size() - 2);
    if (s.rfind("~/", 0) == 0) if (const char* h = std::getenv("HOME")) s = std::string(h) + s.substr(1);
    return s;
}

int main(int argc, char** argv) {
    std::string file;
    bool from_stdin = false;
    int timeout_s = 10;
    std::string pass;                       // options handed on to the validator
    bool user_no_color = false;
    bool no_decomposed_file = false;

    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "check") continue;
        else if (a == "--help" || a == "-h") { usage(stdout); return 0; }
        else if (a == "--errors") { g_color = isatty(1); print_errors(false); return 0; }
        else if (a == "--errors-md") { print_errors(true); return 0; }
        else if (a == "--stdin") from_stdin = true;
        else if (a == "--no-decomposed-file") no_decomposed_file = true;
        else if (a == "--no-color") { user_no_color = true; }
        else if (a == "--qasm" || a == "--quiet" || a == "--auto-mem" || a == "--keep-ry" || a == "--no-cleanup") pass += " " + a;
        else if (a == "--toffoli" && i + 1 < argc) {
            std::string m = argv[++i];
            if (m != "strict" && m != "margolus") { std::fprintf(stderr, "\n  --toffoli must be 'strict' or 'margolus' (got '%s'). Type ./quokka --help\n\n", m.c_str()); return 2; }
            pass += " --toffoli " + m;
        }
        else if ((a == "--json" || a == "--max-qubits" || a == "--mem-gib") && i + 1 < argc) pass += " " + a + " " + shq(argv[++i]);
        else if (a == "--timeout" && i + 1 < argc) {
            timeout_s = std::atoi(argv[++i]);
            if (timeout_s < 1) { std::fputs("  --timeout needs a whole number of seconds (1 or more)\n", stderr); return 2; }
        }
        else if (!a.empty() && a[0] == '-') { std::fprintf(stderr, "\n  Unknown option '%s'. Type ./quokka --help\n\n", a.c_str()); return 2; }
        else if (file.empty()) file = a;
        else { std::fprintf(stderr, "\n  Please give ONE C++ file (got more than one). Type ./quokka --help\n\n"); return 2; }
    }
    g_color = isatty(1) && !user_no_color;
    if (!g_color) pass += " --no-color";
    if (g_tmp.dir.empty()) fail("E112", {"could not create a temporary folder in /tmp"});

    // ------------------------------------------------------------ get the C++ file from the user
    bool pasted = false;
    if (file.empty() && !from_stdin) {
        if (!isatty(0)) { usage(stderr); return 2; }
        std::printf("\n%s  QUANTUM QUOKKA%s\n  Enter the path of your C++ circuit file,\n  or type  paste  to type your code in directly.\n\n  file> ", C(BLD CYN), C(RST));
        std::fflush(stdout);
        std::string line;
        if (!std::getline(std::cin, line)) return 2;
        line = trim(line);
        if (line == "paste") from_stdin = true; else file = line;
    }
    if (from_stdin) {
        if (isatty(0)) std::printf("\n  Type or paste your C++ code now. When finished, press Ctrl+D on a new line.\n\n");
        std::string code((std::istreambuf_iterator<char>(std::cin)), std::istreambuf_iterator<char>());
        file = g_tmp.dir + "/pasted_circuit.cpp";
        std::ofstream(file, std::ios::binary) << code;
        pasted = true;
        std::printf("\n");
    }
    const std::string shown = pasted ? "(pasted code)" : file;

    std::printf("\n%s  QUANTUM QUOKKA%s  checking: %s\n\n", C(BLD CYN), C(RST), shown.c_str());

    // ------------------------------------------------------------ [1/4] read & sanity-check the file
    step(1, "Reading your file ...");
    if (file.empty()) fail("E101", {"no file name was given"});
    std::error_code ec;
    if (!fs::exists(file, ec)) fail("E101", {"cannot find: " + file});
    if (!fs::is_regular_file(file, ec)) fail("E102", {"'" + file + "' is not a file"});
    { std::ifstream t(file); if (!t) fail("E102", {"cannot open '" + file + "' for reading (permission?)"}); }
    if (!pasted) {
        std::string ext = fs::path(file).extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(), [](unsigned char c) { return std::tolower(c); });
        if (ext != ".cpp" && ext != ".cc" && ext != ".cxx")
            fail("E103", {"'" + fs::path(file).filename().string() + "' ends in '" + (ext.empty() ? "(nothing)" : ext) + "'"});
    }
    std::string content = read_all(file);
    if (content.find('\0') != std::string::npos) fail("E105", {"the file contains binary data"});
    if (std::all_of(content.begin(), content.end(), [](unsigned char c) { return std::isspace(c); })) fail("E104");
    step_ok();

    // ------------------------------------------------------------ [2/4] compile the user's code
    const std::string home = home_dir();
    const char* cxx_env = std::getenv("CXX");
    const std::string cxx = cxx_env ? cxx_env : "g++";
    if (std::system(("command -v " + shq(cxx) + " >/dev/null 2>&1").c_str()) != 0) fail("E106", {"looked for '" + cxx + "'"});
    if (!fs::exists(home + "/quokka.hpp")) fail("E112", {"cannot find quokka.hpp in '" + home + "' - keep the quokka program in its folder"});

    step(2, "Compiling your C++ code ...");
    const std::string tmp = g_tmp.dir;
    std::string cmd = shq(cxx) + " -std=c++20 -O1 -Werror=return-type -fdiagnostics-color=never -include " + shq(home + "/quokka_user.hpp") +
                      " -I " + shq(home) + " -c " + shq(file) + " -o " + shq(tmp + "/user.o") + " 2> " + shq(tmp + "/compile.log");
    if (std::system(cmd.c_str()) != 0) {
        std::string log = read_all(tmp + "/compile.log");
        std::vector<std::string> det, errs;
        for (auto& l : lines_of(log)) if (contains(l, ": error:") || contains(l, "fatal error:")) errs.push_back(l);
        if (errs.empty()) { auto ls = lines_of(log); for (size_t i = 0; i < ls.size() && i < 6; ++i) errs.push_back(ls[i]); }
        det.push_back("The compiler found " + std::to_string(errs.size()) + (errs.size() == 1 ? " problem" : " problems") + " in your code:");
        det.push_back("");
        for (size_t i = 0; i < errs.size() && i < 6; ++i) {
            std::string l = errs[i];
            if (pasted) { auto p = l.find("pasted_circuit.cpp"); if (p != std::string::npos) l = l.substr(p); }
            det.push_back(l);
        }
        if (errs.size() > 6) det.push_back("... and " + std::to_string(errs.size() - 6) + " more");
        struct Hint { const char* when; const char* text; };
        const Hint hints[] = {
            {"expected ';'", "A semicolon ; is missing at the end of a line (check the line ABOVE the one reported)."},
            {"has no member named", "That gate does not exist. Gates: h x y z s sdg t tdg rx ry rz u3 cx cz swap ccx crz cp measure measure_all"},
            {"was not declared in this scope", "A name is misspelled, or used before it was created. Create the circuit first:  quokka::Circuit c(3);"},
            {"no matching function", "A gate got the wrong arguments. cx needs 2 qubits: c.cx(0, 1);  rx needs a qubit and an angle: c.rx(0, 1.57);  u3 needs a qubit and 3 angles."},
            {"too few arguments", "A gate got too few arguments. cx needs 2 qubits: c.cx(0, 1);  rx needs a qubit and an angle: c.rx(0, 1.57);  u3 needs a qubit and 3 angles."},
            {"ambiguating new declaration", "build_circuit must return the circuit:  quokka::Circuit build_circuit() { ... return c; }"},
            {"conflicting declaration", "build_circuit must return the circuit:  quokka::Circuit build_circuit() { ... return c; }"},
            {"no return statement", "build_circuit must end with:  return c;"}};
        std::string errtext;
        for (auto& e : errs) errtext += e + "\n";
        bool first = true;
        for (auto& h : hints) if (contains(errtext, h.when)) {
            if (first) { det.push_back(""); first = false; }
            det.push_back(std::string("hint: ") + h.text);
        }
        fail("E107", det);
    }
    step_ok();

    // ------------------------------------------------------------ [3/4] link with the validator
    step(3, "Linking with the validator ...");
    std::string main_o = home + "/quokka_main.o";
    if (!fs::exists(main_o)) {
        main_o = tmp + "/main.o";
        std::string mc = shq(cxx) + " -std=c++20 -O1 -I " + shq(home) + " -c " + shq(home + "/main.cpp") + " -o " + shq(main_o) + " 2> " + shq(tmp + "/main.log");
        if (std::system(mc.c_str()) != 0) fail("E112", {"could not build the validator itself:", lines_of(read_all(tmp + "/main.log")).empty() ? "" : lines_of(read_all(tmp + "/main.log"))[0]});
    }
    std::string lc = shq(cxx) + " " + shq(main_o) + " " + shq(tmp + "/user.o") + " -o " + shq(tmp + "/prog") + " 2> " + shq(tmp + "/link.log");
    if (std::system(lc.c_str()) != 0) {
        std::string log = read_all(tmp + "/link.log");
        if (contains(log, "build_circuit")) fail("E108", {"the compiler could not find a function called build_circuit() in your file"});
        if (contains(log, "multiple definition of `main'")) fail("E109", {"main() was found in your file"});
        auto ls = lines_of(log);
        std::vector<std::string> det = {"the linker said:"};
        for (size_t i = 0; i < ls.size() && i < 4; ++i) det.push_back(ls[i]);
        fail("E112", det);
    }
    step_ok();

    // ------------------------------------------------------------ [4/4] run it and validate the circuit
    step(4, "Running it and validating ...");
    step_ok();
    std::fflush(stdout);
    std::string decomposed_path;
    if (!no_decomposed_file) {
        fs::path p(file);
        decomposed_path = pasted ? (fs::current_path() / "pasted_circuit_decomposed.cpp").string()
                                 : (p.parent_path() / (p.stem().string() + "_decomposed.cpp")).string();
        pass += " --decomposed-out " + shq(decomposed_path) + " --source-name " + shq(pasted ? "(pasted code)" : file);
    }
    std::string run = "(ulimit -v 4194304 2>/dev/null; exec timeout " + std::to_string(timeout_s) + " " + shq(tmp + "/prog") + pass + ")";
    int st = std::system(run.c_str());
    if (!WIFEXITED(st)) fail("E112", {"the program was stopped unexpectedly"});
    int rc = WEXITSTATUS(st);
    if (rc == 0) {
        if (!decomposed_path.empty()) std::printf("  Decomposed circuit saved to: %s\n\n", decomposed_path.c_str());
        return 0;
    }
    if (rc == 1) return 1;
    if (rc == 3) return 2;   // error already printed by the validator (exception in build_circuit)
    if (rc == 4) return 3;   // internal check after decomposition failed (already printed)
    if (rc == 5) fail_output({"could not write '" + decomposed_path + "' (is the folder writable?)"});
    if (rc == 6) fail_output({"'" + decomposed_path + "' already exists and was not created by Quantum Quokka,", "so it was NOT overwritten. Rename or move it, or run with --no-decomposed-file."});
    if (rc == 124) fail("E111", {"stopped after " + std::to_string(timeout_s) + " seconds"});
    if (rc == 127) fail("E112", {"the 'timeout' command is missing - install coreutils"});
    if (rc > 128) {
        int sig = rc - 128;
        std::string name = sig == 11 ? "segmentation fault (bad memory access)" : sig == 6 ? "aborted (abort() or an uncaught problem)"
                         : sig == 8 ? "arithmetic error (e.g. divide by zero)" : sig == 9 ? "killed (probably ran out of memory)" : "signal " + std::to_string(sig);
        fail("E110", {"your program ended with: " + name});
    }
    fail("E112", {"unexpected exit code " + std::to_string(rc)});
}
