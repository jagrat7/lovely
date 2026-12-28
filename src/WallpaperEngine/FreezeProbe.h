#pragma once
#include <chrono>
#include <cstdio>
namespace freeze {
inline long long now () {
    return std::chrono::duration_cast<std::chrono::microseconds> (std::chrono::steady_clock::now ().time_since_epoch ())
	.count ();
}
struct Span {
    const char* label;
    long long start = now ();
    ~Span () { fprintf (stderr, "PROBE %s %lld %lld\n", label, start, now ()); }
};
void tick ();
}
