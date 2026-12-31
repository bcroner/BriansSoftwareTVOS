// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include <cmath>
#include <cstdio>

inline int g_failed = 0;
#define CHECK(cond) \
    do { if (!(cond)) { std::printf("%s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failed; } } while (0)
#define CHECK_NEAR(a, b, tol) \
    do { const double a_ = (a), b_ = (b); if (!(std::fabs(a_ - b_) <= (tol))) { \
        std::printf("%s:%d: %s is %g, expected %g\n", __FILE__, __LINE__, #a, a_, b_); ++g_failed; } } while (0)
inline int Finish() {
    if (g_failed == 0) std::puts("ok");
    return g_failed == 0 ? 0 : 1;
}
