// <arm_neon.h> for the decomp's Domino physics math (Contrib/Domino/Include/dmMath.h).
//
// On AArch64 this is the compiler's own header. Elsewhere (x86-64 Linux and Windows) it
// provides the NEON types and the intrinsics dmMath uses, on the compiler's generic vector
// extensions, with the same lane layout and results. The estimate instructions
// (vrecpeq, vrsqrteq) return the exact value instead of an 8-bit estimate; the Newton
// steps the game applies after them then change nothing.
#pragma once

#if defined(__aarch64__) || defined(__arm__)
#if defined(D3_SWITCH_LP64_TYPES)
// Darwin's compiler intrinsics require the native long-long type, especially
// for the mangling of poly64 vectors. Keep the game typedefs outside this header.
#include <stdint.h>
#define int64_t __INT64_TYPE__
#define uint64_t __UINT64_TYPE__
#include_next <arm_neon.h>
#undef uint64_t
#undef int64_t
#else
#include_next <arm_neon.h>
#endif
#else

#include <math.h>
#include <stdint.h>
#include <string.h>

typedef float float32_t;
typedef float float32x4_t __attribute__((vector_size(16)));
typedef float float32x2_t __attribute__((vector_size(8)));
typedef uint32_t uint32x4_t __attribute__((vector_size(16)));
typedef uint32_t uint32x2_t __attribute__((vector_size(8)));
typedef struct float32x2x2_t { float32x2_t val[2]; } float32x2x2_t;

#define D3_NEON static inline __attribute__((always_inline))

// --- arithmetic ---
D3_NEON float32x4_t vaddq_f32(float32x4_t a, float32x4_t b) { return a + b; }
D3_NEON float32x4_t vsubq_f32(float32x4_t a, float32x4_t b) { return a - b; }
D3_NEON float32x4_t vmulq_f32(float32x4_t a, float32x4_t b) { return a * b; }
D3_NEON float32x4_t vdivq_f32(float32x4_t a, float32x4_t b) { return a / b; }
D3_NEON float32x4_t vnegq_f32(float32x4_t a) { return -a; }
D3_NEON float32x4_t vmulq_laneq_f32(float32x4_t a, float32x4_t b, int lane) { return a * b[lane]; }
D3_NEON float32x2_t vmul_n_f32(float32x2_t a, float32_t s) { return a * s; }
D3_NEON float32x4_t vmulq_n_f32(float32x4_t a, float32_t s) { return a * s; }
D3_NEON float32x4_t vmaxq_f32(float32x4_t a, float32x4_t b)
{
    float32x4_t r;
    for (int i = 0; i < 4; i++) r[i] = isnan(a[i]) || isnan(b[i]) ? NAN : (a[i] > b[i] ? a[i] : b[i]);
    return r;
}
D3_NEON float32x4_t vminq_f32(float32x4_t a, float32x4_t b)
{
    float32x4_t r;
    for (int i = 0; i < 4; i++) r[i] = isnan(a[i]) || isnan(b[i]) ? NAN : (a[i] < b[i] ? a[i] : b[i]);
    return r;
}
D3_NEON float32x2_t vmax_f32(float32x2_t a, float32x2_t b)
{
    float32x2_t r;
    for (int i = 0; i < 2; i++) r[i] = isnan(a[i]) || isnan(b[i]) ? NAN : (a[i] > b[i] ? a[i] : b[i]);
    return r;
}
D3_NEON float32x2_t vmin_f32(float32x2_t a, float32x2_t b)
{
    float32x2_t r;
    for (int i = 0; i < 2; i++) r[i] = isnan(a[i]) || isnan(b[i]) ? NAN : (a[i] < b[i] ? a[i] : b[i]);
    return r;
}
D3_NEON float32x2_t vpadd_f32(float32x2_t a, float32x2_t b) { float32x2_t r = { a[0] + a[1], b[0] + b[1] }; return r; }
D3_NEON float32_t vpadds_f32(float32x2_t a) { return a[0] + a[1]; }
D3_NEON float32x4_t vsqrtq_f32(float32x4_t a)
{
    float32x4_t r = { sqrtf(a[0]), sqrtf(a[1]), sqrtf(a[2]), sqrtf(a[3]) };
    return r;
}
D3_NEON float32x4_t vrecpeq_f32(float32x4_t a) { return 1.0f / a; }
D3_NEON float32x4_t vrecpsq_f32(float32x4_t a, float32x4_t b) { return 2.0f - a * b; }
D3_NEON float32x4_t vrsqrteq_f32(float32x4_t a) { return 1.0f / vsqrtq_f32(a); }
D3_NEON float32x4_t vrsqrtsq_f32(float32x4_t a, float32x4_t b) { return (3.0f - a * b) * 0.5f; }

// --- bitwise ---
D3_NEON uint32x2_t vand_u32(uint32x2_t a, uint32x2_t b) { return a & b; }
D3_NEON uint32x4_t vandq_u32(uint32x4_t a, uint32x4_t b) { return a & b; }
D3_NEON uint32x2_t vorr_u32(uint32x2_t a, uint32x2_t b) { return a | b; }
D3_NEON uint32x4_t vorrq_u32(uint32x4_t a, uint32x4_t b) { return a | b; }
D3_NEON uint32x4_t vbicq_u32(uint32x4_t a, uint32x4_t b) { return a & ~b; }
D3_NEON uint32x4_t vbslq_u32(uint32x4_t m, uint32x4_t a, uint32x4_t b) { return (m & a) | (~m & b); }
D3_NEON float32x4_t vbslq_f32(uint32x4_t m, float32x4_t a, float32x4_t b)
{
    return (float32x4_t)((m & (uint32x4_t)a) | (~m & (uint32x4_t)b));
}
D3_NEON float32x4_t vreinterpretq_f32_u32(uint32x4_t a) { return (float32x4_t)a; }
D3_NEON uint32x4_t vreinterpretq_u32_f32(float32x4_t a) { return (uint32x4_t)a; }

// --- comparisons: all ones where true ---
D3_NEON uint32x4_t vceqq_u32(uint32x4_t a, uint32x4_t b) { return (uint32x4_t)(a == b); }
D3_NEON uint32x4_t vceqzq_u32(uint32x4_t a) { return (uint32x4_t)(a == 0); }
D3_NEON uint32x4_t vceqzq_f32(float32x4_t a) { return (uint32x4_t)(a == 0.0f); }
D3_NEON uint32x4_t vcgeq_f32(float32x4_t a, float32x4_t b) { return (uint32x4_t)(a >= b); }
D3_NEON uint32x4_t vcgtq_f32(float32x4_t a, float32x4_t b) { return (uint32x4_t)(a > b); }
D3_NEON uint32x4_t vcleq_f32(float32x4_t a, float32x4_t b) { return (uint32x4_t)(a <= b); }
D3_NEON uint32x4_t vcltq_f32(float32x4_t a, float32x4_t b) { return (uint32x4_t)(a < b); }
D3_NEON uint32x4_t vcgezq_f32(float32x4_t a) { return (uint32x4_t)(a >= 0.0f); }
D3_NEON uint32x4_t vcgtzq_f32(float32x4_t a) { return (uint32x4_t)(a > 0.0f); }
D3_NEON uint32x4_t vclezq_f32(float32x4_t a) { return (uint32x4_t)(a <= 0.0f); }
D3_NEON uint32x4_t vcltzq_f32(float32x4_t a) { return (uint32x4_t)(a < 0.0f); }

// --- lanes, halves, broadcasts ---
D3_NEON float32x4_t vdupq_n_f32(float32_t s) { float32x4_t r = { s, s, s, s }; return r; }
D3_NEON float32x2_t vdup_n_f32(float32_t s) { float32x2_t r = { s, s }; return r; }
D3_NEON float32x4_t vdupq_laneq_f32(float32x4_t a, int lane) { return vdupq_n_f32(a[lane]); }
D3_NEON float32x2_t vdup_laneq_f32(float32x4_t a, int lane) { return vdup_n_f32(a[lane]); }
D3_NEON float32x2_t vdup_lane_f32(float32x2_t a, int lane) { return vdup_n_f32(a[lane]); }
D3_NEON uint32x2_t vdup_lane_u32(uint32x2_t a, int lane) { uint32x2_t r = { a[lane], a[lane] }; return r; }
D3_NEON float32_t vgetq_lane_f32(float32x4_t a, int lane) { return a[lane]; }
D3_NEON float32_t vget_lane_f32(float32x2_t a, int lane) { return a[lane]; }
D3_NEON uint32_t vgetq_lane_u32(uint32x4_t a, int lane) { return a[lane]; }
D3_NEON uint32_t vget_lane_u32(uint32x2_t a, int lane) { return a[lane]; }
D3_NEON float32x2_t vget_low_f32(float32x4_t a) { float32x2_t r = { a[0], a[1] }; return r; }
D3_NEON float32x2_t vget_high_f32(float32x4_t a) { float32x2_t r = { a[2], a[3] }; return r; }
D3_NEON uint32x2_t vget_low_u32(uint32x4_t a) { uint32x2_t r = { a[0], a[1] }; return r; }
D3_NEON uint32x2_t vget_high_u32(uint32x4_t a) { uint32x2_t r = { a[2], a[3] }; return r; }
D3_NEON float32x4_t vcombine_f32(float32x2_t lo, float32x2_t hi) { float32x4_t r = { lo[0], lo[1], hi[0], hi[1] }; return r; }
D3_NEON float32x2_t vrev64_f32(float32x2_t a) { float32x2_t r = { a[1], a[0] }; return r; }
D3_NEON uint32x2_t vrev64_u32(uint32x2_t a) { uint32x2_t r = { a[1], a[0] }; return r; }
D3_NEON float32x2x2_t vzip_f32(float32x2_t a, float32x2_t b)
{
    float32x2x2_t r;
    float32x2_t lo = { a[0], b[0] }, hi = { a[1], b[1] };
    r.val[0] = lo;
    r.val[1] = hi;
    return r;
}

#undef D3_NEON
#endif
