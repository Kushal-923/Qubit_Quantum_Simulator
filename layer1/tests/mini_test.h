// Tiny test helper (no external framework needed).
#pragma once
#include <iostream>
#include <string>

#include "circuit.h"

static int g_checks = 0, g_failed = 0;

#define CHECK(cond)                                                          \
    do {                                                                     \
        ++g_checks;                                                          \
        if (!(cond)) {                                                       \
            ++g_failed;                                                      \
            std::cerr << "  FAIL line " << __LINE__ << ": " #cond "\n";       \
        }                                                                    \
    } while (0)

// Bad JSON text must throw CircuitError whose message contains `needle`.
[[maybe_unused]] static void expect_error(const std::string& label, const std::string& json_text,
                         const std::string& needle) {
    ++g_checks;
    try {
        qq::circuit_from_json_text(json_text);
        ++g_failed;
        std::cerr << "  FAIL [" << label << "]: no error was raised\n";
    } catch (const qq::CircuitError& e) {
        if (std::string(e.what()).find(needle) == std::string::npos) {
            ++g_failed;
            std::cerr << "  FAIL [" << label << "]: message '" << e.what()
                      << "' lacks '" << needle << "'\n";
        }
    } catch (...) {
        ++g_failed;
        std::cerr << "  FAIL [" << label << "]: wrong exception type (crash-like)\n";
    }
}

static int finish(const char* suite) {
    std::cout << suite << ": " << (g_checks - g_failed) << "/" << g_checks
              << " checks passed\n";
    return g_failed == 0 ? 0 : 1;
}
