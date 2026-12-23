// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_COMMON_H
#define PI_COMMON_H

#include <gccore.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

// libogc maps gu* math to paired-single asm on the wii. those variants produced corrupted
// matrices mid-match in a glide test (root cause not isolated); the plain c versions are
// verified stable and alias-safe, so all code uses them
#ifndef PI_ALLOW_PS_MATH
#undef guVecAdd
#define guVecAdd c_guVecAdd
#undef guVecSub
#define guVecSub c_guVecSub
#undef guVecScale
#define guVecScale c_guVecScale
#undef guVecNormalize
#define guVecNormalize c_guVecNormalize
#undef guVecMultiply
#define guVecMultiply c_guVecMultiply
#undef guVecCross
#define guVecCross c_guVecCross
#undef guVecMultiplySR
#define guVecMultiplySR c_guVecMultiplySR
#undef guVecDotProduct
#define guVecDotProduct c_guVecDotProduct
#undef guQuatAdd
#define guQuatAdd c_guQuatAdd
#undef guQuatSub
#define guQuatSub c_guQuatSub
#undef guQuatMultiply
#define guQuatMultiply c_guQuatMultiply
#undef guQuatNormalize
#define guQuatNormalize c_guQuatNormalize
#undef guQuatInverse
#define guQuatInverse c_guQuatInverse
#undef guMtxIdentity
#define guMtxIdentity c_guMtxIdentity
#undef guMtxCopy
#define guMtxCopy c_guMtxCopy
#undef guMtxConcat
#define guMtxConcat c_guMtxConcat
#undef guMtxScale
#define guMtxScale c_guMtxScale
#undef guMtxScaleApply
#define guMtxScaleApply c_guMtxScaleApply
#undef guMtxApplyScale
#define guMtxApplyScale c_guMtxApplyScale
#undef guMtxTrans
#define guMtxTrans c_guMtxTrans
#undef guMtxTransApply
#define guMtxTransApply c_guMtxTransApply
#undef guMtxApplyTrans
#define guMtxApplyTrans c_guMtxApplyTrans
#undef guMtxInverse
#define guMtxInverse c_guMtxInverse
#undef guMtxTranspose
#define guMtxTranspose c_guMtxTranspose
#undef guMtxInvXpose
#define guMtxInvXpose c_guMtxInvXpose
#undef guMtxRotRad
#define guMtxRotRad c_guMtxRotRad
#undef guMtxRotTrig
#define guMtxRotTrig c_guMtxRotTrig
#undef guMtxRotAxisRad
#define guMtxRotAxisRad c_guMtxRotAxisRad
#undef guMtxReflect
#define guMtxReflect c_guMtxReflect
#undef guMtx44Concat
#define guMtx44Concat c_guMtx44Concat
#endif

// the console's cpu has no square-root instruction, so libm's sqrtf is a bit-by-bit software
// loop. it does have a reciprocal-root estimate: three newton steps in double precision bring
// that to float accuracy at a fraction of the cost. every sqrtf after this header uses it
static inline float pi_sqrtf(float x) {
    if (!(x > 0.0f)) return x < 0.0f ? 0.0f : x;   // 0 stays 0, negatives clamp, nan passes through
    if (x > 3.0e38f) return x;
    double hx = 0.5 * (double)x, e;
    __asm__("frsqrte %0,%1" : "=f"(e) : "f"((double)x));
    e = e * (1.5 - hx * e * e);
    e = e * (1.5 - hx * e * e);
    e = e * (1.5 - hx * e * e);
    return (float)((double)x * e);
}
#ifndef PI_LIBM_SQRT
#undef sqrtf
#define sqrtf pi_sqrtf
#endif

// newlib's sinf/cosf switch to a slow multi-precision reduction above ~201 rad, which every
// animation driven by session time reaches within minutes. one-step reduction to [-pi, pi], then
// polynomials on [-pi/2, pi/2] (error under 1e-7 there)
static inline float pi_trig_reduce(float x) {
    float k = x * 0.159154943f;
    k = (float)(int)(k + (k >= 0.0f ? 0.5f : -0.5f));
    return (x - k * 6.28125f) - k * 1.93530717e-3f;   // tau split so k * hi stays exact
}
static inline float pi_sin_poly(float r) {
    float r2 = r * r;
    return r * (1.0f + r2 * (-1.66666667e-1f + r2 * (8.33333333e-3f + r2 * (-1.98412698e-4f + r2 * (2.75573192e-6f + r2 * -2.50521084e-8f)))));
}
static inline float pi_cos_poly(float r) {
    float r2 = r * r;
    return 1.0f + r2 * (-0.5f + r2 * (4.16666667e-2f + r2 * (-1.38888889e-3f + r2 * (2.48015873e-5f + r2 * (-2.75573192e-7f + r2 * 2.08767570e-9f)))));
}
static inline float pi_sinf(float x) {
    if (!(fabsf(x) < 1.0e7f)) return x != x ? x : 0.0f;
    float r = pi_trig_reduce(x);
    if (r > 1.57079633f) r = 3.14159265f - r;
    else if (r < -1.57079633f) r = -3.14159265f - r;
    return pi_sin_poly(r);
}
static inline float pi_cosf(float x) {
    if (!(fabsf(x) < 1.0e7f)) return x != x ? x : 1.0f;
    float r = fabsf(pi_trig_reduce(x));
    return r > 1.57079633f ? -pi_cos_poly(3.14159265f - r) : pi_cos_poly(r);
}
#ifndef PI_LIBM_TRIG
#undef sinf
#undef cosf
#define sinf pi_sinf
#define cosf pi_cosf
#endif

// -ffast-math lets the compiler assume every float is finite, so the library's isfinite() is always
// true. this one looks at the exponent bits
static inline bool pi_isfinite(float x) {
    union { float f; u32 u; } v = {x};
    return (v.u & 0x7f800000u) != 0x7f800000u;
}
#undef isfinite
#define isfinite pi_isfinite

#define PI_F   3.14159265f
#define TAU_F  6.28318531f
#define DT     (1.0f / 60.0f)
#define MAX_PLAYERS 4
#define ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

typedef guVector V3;

static inline V3 v3(float x, float y, float z) { V3 r = {x, y, z}; return r; }
static inline V3 v3_add(V3 a, V3 b) { return v3(a.x + b.x, a.y + b.y, a.z + b.z); }
static inline V3 v3_sub(V3 a, V3 b) { return v3(a.x - b.x, a.y - b.y, a.z - b.z); }
static inline V3 v3_scale(V3 a, float s) { return v3(a.x * s, a.y * s, a.z * s); }
static inline V3 v3_mul(V3 a, V3 b) { return v3(a.x * b.x, a.y * b.y, a.z * b.z); }
static inline float v3_dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 v3_cross(V3 a, V3 b) { return v3(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x); }
static inline float v3_len(V3 a) { return sqrtf(v3_dot(a, a)); }
static inline V3 v3_norm(V3 a) { float l = v3_len(a); return l > 1e-6f ? v3_scale(a, 1.0f / l) : v3(0, 0, 0); }
static inline V3 v3_lerp(V3 a, V3 b, float t) { return v3(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t); }
static inline float v3_dist(V3 a, V3 b) { return v3_len(v3_sub(a, b)); }
static inline float v3_dist_xz(V3 a, V3 b) { float dx = a.x - b.x, dz = a.z - b.z; return sqrtf(dx * dx + dz * dz); }

static inline float clampf(float x, float a, float b) { return x < a ? a : (x > b ? b : x); }
static inline float saturate(float x) { return clampf(x, 0.0f, 1.0f); }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }
static inline float signf(float x) { return x < 0 ? -1.0f : 1.0f; }
static inline float minf(float a, float b) { return a < b ? a : b; }
static inline float maxf(float a, float b) { return a > b ? a : b; }
static inline int   clampi(int x, int a, int b) { return x < a ? a : (x > b ? b : x); }
static inline float smoothstep(float a, float b, float x) { float t = saturate((x - a) / (b - a)); return t * t * (3 - 2 * t); }
static inline float wrap_pi(float a) { while (a > PI_F) a -= TAU_F; while (a < -PI_F) a += TAU_F; return a; }
// frame-rate independent exponential approach
static inline float approach(float cur, float target, float rate) { return cur + (target - cur) * (1.0f - expf(-rate * DT)); }
static inline float approach_angle(float cur, float target, float rate) { return cur + wrap_pi(target - cur) * (1.0f - expf(-rate * DT)); }

static inline float ease_out_cubic(float t) { t = saturate(t); float u = 1 - t; return 1 - u * u * u; }
static inline float ease_in_cubic(float t) { t = saturate(t); return t * t * t; }
static inline float ease_in_out(float t) { t = saturate(t); return t < 0.5f ? 4 * t * t * t : 1 - powf(-2 * t + 2, 3) / 2; }
static inline float ease_out_back(float t) { t = saturate(t); const float c1 = 1.70158f, c3 = c1 + 1; float u = t - 1; return 1 + c3 * u * u * u + c1 * u * u; }
static inline float ease_out_elastic(float t) {
    t = saturate(t);
    if (t == 0 || t == 1) return t;
    return powf(2, -10 * t) * sinf((t * 10 - 0.75f) * (TAU_F / 3)) + 1;
}

// xorshift rng; g_rng is seeded once at boot (fixed seed under autotest)
typedef struct { u32 s; } Rng;
static inline u32 rng_u32(Rng* r) { u32 x = r->s ? r->s : 0x9e3779b9u; x ^= x << 13; x ^= x >> 17; x ^= x << 5; r->s = x; return x; }
static inline float rng_f(Rng* r) { return (rng_u32(r) >> 8) * (1.0f / 16777216.0f); }
static inline float rng_range(Rng* r, float a, float b) { return a + (b - a) * rng_f(r); }
static inline int rng_int(Rng* r, int n) { return n > 0 ? (int)(rng_u32(r) % (u32)n) : 0; }
extern Rng g_rng;

static inline GXColor rgba(u8 r, u8 g, u8 b, u8 a) { GXColor c = {r, g, b, a}; return c; }
static inline GXColor rgb(u8 r, u8 g, u8 b) { GXColor c = {r, g, b, 255}; return c; }
static inline GXColor hexc(u32 hex) { return rgb((hex >> 16) & 255, (hex >> 8) & 255, hex & 255); }
static inline GXColor with_alpha(GXColor c, float a) { c.a = (u8)(saturate(a) * 255.0f); return c; }
static inline GXColor color_lerp(GXColor a, GXColor b, float t) {
    t = saturate(t);
    return rgba((u8)lerpf(a.r, b.r, t), (u8)lerpf(a.g, b.g, t), (u8)lerpf(a.b, b.b, t), (u8)lerpf(a.a, b.a, t));
}
static inline GXColor color_scale(GXColor c, float s) {
    return rgba((u8)clampf(c.r * s, 0, 255), (u8)clampf(c.g * s, 0, 255), (u8)clampf(c.b * s, 0, 255), c.a);
}
#define WHITE rgb(255, 255, 255)
#define BLACK rgb(0, 0, 0)
// lettering for a plate of this color: white, or navy where white would wash out
static inline GXColor ink_on(GXColor bg) { return bg.r * 3 + bg.g * 6 + bg.b > 1500 ? rgb(20, 27, 40) : WHITE; }

// player slot colors, set by the colors option: the seat, a deeper tone for white lettering, and the
// enamel of floor paint and boats. meshes tinted at load pick up a change with the next game
extern GXColor PLAYER_COLORS[MAX_PLAYERS];
extern GXColor PLAYER_COLORS_DARK[MAX_PLAYERS];
extern GXColor PAINT_COLORS[MAX_PLAYERS];

enum { SIGHT_STANDARD, SIGHT_PROTAN, SIGHT_DEUTAN, SIGHT_TRITAN, SIGHT_COUNT };
void    colors_set(int sight);
int     colors_sight(void);
GXColor signal_color(GXColor c);     // a green for good or a red for bad: blue and orange where those two look alike

#endif
