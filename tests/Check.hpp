#pragma once

#include <iostream>

inline int failures = 0;

inline void check(bool value, const char* message) {
    if (value) return;
    std::cerr << "FAILED: " << message << '\n';
    ++failures;
}
