// Copyright (C) 2026 John Baylies (Sousaplug)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Minimal portable 4-lane float SIMD type for voice banks (structure-of-arrays, one voice per lane).
//
//  * clang / GCC: GNU vector extensions -> NEON on arm64 (Apple Silicon), SSE on x86-64. No intrinsics,
//    no target attributes, so it builds with the default -O2 flags on every platform we ship.
//  * other compilers (MSVC): plain float[4] loops; correct, and auto-vectorised where the compiler can.
//
// Only the operations the DSP code needs. All functions are noexcept, allocation-free and branch-free
// (except any()/all(), which are the explicit uniform-branch points).

#pragma once

#include <cstdint>
#include <cstring>

#if defined(__clang__) || defined(__GNUC__)
    #define SOUSA_SIMD4_VECTOR_EXT 1
    #define SOUSA_DSP_FORCE_INLINE inline __attribute__ ((always_inline))
#else
    #define SOUSA_SIMD4_VECTOR_EXT 0
    #if defined(_MSC_VER)
        #define SOUSA_DSP_FORCE_INLINE __forceinline
    #else
        #define SOUSA_DSP_FORCE_INLINE inline
    #endif
#endif

namespace sousa::dsp
{

struct M4;

/// 4 x float, 16-byte aligned.
struct F4
{
#if SOUSA_SIMD4_VECTOR_EXT
    typedef float Native __attribute__ ((vector_size (16)));
    typedef std::int32_t NativeI __attribute__ ((vector_size (16)));
    Native v;
#else
    alignas (16) float v[4];
#endif

    static F4 broadcast (float s) noexcept
    {
        F4 r;
        for (int i = 0; i < 4; ++i)
            r.v[i] = s;
        return r;
    }
    static F4 zero() noexcept { return broadcast (0.0f); }
    static F4 load (const float* p) noexcept
    {
        F4 r;
        std::memcpy (&r.v, p, sizeof (r.v));
        return r;
    }
    void store (float* p) const noexcept { std::memcpy (p, &v, sizeof (v)); }
    float operator[] (int i) const noexcept { return v[i]; }
    void set (int i, float s) noexcept { v[i] = s; }
};

/// Lane mask (all-ones / all-zeros per lane).
struct M4
{
#if SOUSA_SIMD4_VECTOR_EXT
    F4::NativeI m;
#else
    alignas (16) std::int32_t m[4];
#endif
    bool lane (int i) const noexcept { return m[i] != 0; }
};

#if SOUSA_SIMD4_VECTOR_EXT

inline F4 operator+ (F4 a, F4 b) noexcept { return { a.v + b.v }; }
inline F4 operator- (F4 a, F4 b) noexcept { return { a.v - b.v }; }
inline F4 operator* (F4 a, F4 b) noexcept { return { a.v * b.v }; }
inline F4 operator/ (F4 a, F4 b) noexcept { return { a.v / b.v }; }
inline F4 operator- (F4 a) noexcept { return { -a.v }; }
inline M4 operator< (F4 a, F4 b) noexcept { return { a.v < b.v }; }
inline M4 operator> (F4 a, F4 b) noexcept { return { a.v > b.v }; }
inline M4 operator<= (F4 a, F4 b) noexcept { return { a.v <= b.v }; }
inline M4 operator>= (F4 a, F4 b) noexcept { return { a.v >= b.v }; }
inline M4 operator& (M4 a, M4 b) noexcept { return { a.m & b.m }; }
inline M4 operator| (M4 a, M4 b) noexcept { return { a.m | b.m }; }
inline M4 operator~ (M4 a) noexcept { return { ~a.m }; }

/// mask ? a : b, per lane.
inline F4 select (M4 mask, F4 a, F4 b) noexcept
{
    const F4::NativeI ai = (F4::NativeI) a.v;
    const F4::NativeI bi = (F4::NativeI) b.v;
    return { (F4::Native) ((ai & mask.m) | (bi & ~mask.m)) };
}
inline F4 abs (F4 a) noexcept
{
    const F4::NativeI signMask = { 0x7fffffff, 0x7fffffff, 0x7fffffff, 0x7fffffff };
    return { (F4::Native) (((F4::NativeI) a.v) & signMask) };
}
inline bool any (M4 a) noexcept { return (a.m[0] | a.m[1] | a.m[2] | a.m[3]) != 0; }
inline bool all (M4 a) noexcept { return (a.m[0] & a.m[1] & a.m[2] & a.m[3]) != 0; }

#else

    #define SOUSA_SIMD4_BINOP(op)                       \
        inline F4 operator op (F4 a, F4 b) noexcept     \
        {                                               \
            F4 r;                                       \
            for (int i = 0; i < 4; ++i)                 \
                r.v[i] = a.v[i] op b.v[i];              \
            return r;                                   \
        }
SOUSA_SIMD4_BINOP (+)
SOUSA_SIMD4_BINOP (-)
SOUSA_SIMD4_BINOP (*)
SOUSA_SIMD4_BINOP (/)
    #undef SOUSA_SIMD4_BINOP
    #define SOUSA_SIMD4_CMP(op)                         \
        inline M4 operator op (F4 a, F4 b) noexcept     \
        {                                               \
            M4 r;                                       \
            for (int i = 0; i < 4; ++i)                 \
                r.m[i] = (a.v[i] op b.v[i]) ? -1 : 0;   \
            return r;                                   \
        }
SOUSA_SIMD4_CMP (<)
SOUSA_SIMD4_CMP (>)
SOUSA_SIMD4_CMP (<=)
SOUSA_SIMD4_CMP (>=)
    #undef SOUSA_SIMD4_CMP
inline F4 operator- (F4 a) noexcept { return F4::zero() - a; }
inline M4 operator& (M4 a, M4 b) noexcept
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        r.m[i] = a.m[i] & b.m[i];
    return r;
}
inline M4 operator| (M4 a, M4 b) noexcept
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        r.m[i] = a.m[i] | b.m[i];
    return r;
}
inline M4 operator~ (M4 a) noexcept
{
    M4 r;
    for (int i = 0; i < 4; ++i)
        r.m[i] = ~a.m[i];
    return r;
}
inline F4 select (M4 mask, F4 a, F4 b) noexcept
{
    F4 r;
    for (int i = 0; i < 4; ++i)
        r.v[i] = mask.m[i] ? a.v[i] : b.v[i];
    return r;
}
inline F4 abs (F4 a) noexcept
{
    F4 r;
    for (int i = 0; i < 4; ++i)
        r.v[i] = a.v[i] < 0.0f ? -a.v[i] : a.v[i];
    return r;
}
inline bool any (M4 a) noexcept { return (a.m[0] | a.m[1] | a.m[2] | a.m[3]) != 0; }
inline bool all (M4 a) noexcept { return (a.m[0] & a.m[1] & a.m[2] & a.m[3]) != 0; }

#endif

inline F4 min (F4 a, F4 b) noexcept { return select (a < b, a, b); }
inline F4 max (F4 a, F4 b) noexcept { return select (a > b, a, b); }
inline F4 clamp (F4 v, F4 lo, F4 hi) noexcept { return min (max (v, lo), hi); }
/// Non-finite (NaN or +-Inf) lanes. |v| <= FLT_MAX is false for NaN and Inf.
inline M4 nonFinite (F4 v) noexcept { return ~(abs (v) <= F4::broadcast (3.402823466e38f)); }
inline float hsum (F4 a) noexcept { return (a[0] + a[1]) + (a[2] + a[3]); }
inline F4 operator+ (F4 a, float s) noexcept { return a + F4::broadcast (s); }
inline F4 operator* (F4 a, float s) noexcept { return a * F4::broadcast (s); }
inline F4 operator* (float s, F4 a) noexcept { return F4::broadcast (s) * a; }

} // namespace sousa::dsp
