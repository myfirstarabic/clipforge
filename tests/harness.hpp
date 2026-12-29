#pragma once
// Minimal test harness: no framework, no dependencies, works on every compiler
// the project targets. Every executable returns 0 only when all checks passed.
#include <cstdio>
#include <string>

namespace tst {

inline int checks = 0;
inline int failures = 0;

inline void check(bool ok, const std::string& what, const char* file, int line) {
    ++checks;
    if (!ok) {
        ++failures;
        std::printf("FAIL %s:%d\n     %s\n", file, line, what.c_str());
    }
}

inline int summary(const char* name) {
    std::printf("%-12s %3d checks, %d failure(s)\n", name, checks, failures);
    return failures == 0 ? 0 : 1;
}

} // namespace tst

#define CHECK(expr) tst::check((expr), #expr, __FILE__, __LINE__)
#define CHECK_MSG(expr, msg) \
    tst::check((expr), std::string(#expr) + "  [" + (msg) + "]", __FILE__, __LINE__)
