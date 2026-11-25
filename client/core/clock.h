// A steady clock in milliseconds with fractions (QueryPerformanceCounter on Windows): for stamping and replaying movement.
#pragma once
#include <chrono>

namespace mdmp {

inline double NowMs() {
    static const auto start = std::chrono::steady_clock::now();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count() + 1000.0;
}

}  // namespace mdmp
