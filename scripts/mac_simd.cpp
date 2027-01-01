// Compile against the rebuilt engine, outside JUCE. No audio hardware needed.
#include <cstddef>
#include <cmath>
#include <cstdio>
#include "poly_values.h"
int main()
{
    using vital::poly_float;
    static_assert(poly_float::kSize == 4);
#if defined(__aarch64__) || defined(__arm64__)
    static_assert(VITAL_NEON == 1);
    std::puts("arm64 NEON");
#elif defined(__x86_64__) || defined(_M_X64)
    static_assert(VITAL_SSE2 == 1);
    std::puts("x86_64 SSE2");
#else
#error unsupported processor
#endif
    poly_float a(1.f, 2.f, -3.f, 4.f);
    auto b = a * poly_float(2.f) + poly_float(1.f);
    const float expected[] = {3.f, 5.f, -5.f, 9.f};
    for (size_t i = 0; i < 4; ++i)
        if (b[i] != expected[i]) return 1;
    std::puts("four-lane multiply/add PASS");
}
