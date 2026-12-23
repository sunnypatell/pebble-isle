// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// procedural animation: every PebAnim is a function of time, speed and charge that fills
// a Rig (body attitude plus hand and foot targets; limbs are solved with two-bone ik at
// draw time). per-instance state adds anim crossfades, an integrated gait phase and
// springs for hair and accessories
#include "pebs_internal.h"
#include "app.h"

#include <stddef.h>

static float hash01(u32 x) {
    x ^= x >> 16; x *= 0x7feb352du; x ^= x >> 15; x *= 0x846ca68bu; x ^= x >> 16;
    return (x & 0xffffff) / 16777215.0f;
}
// smooth value noise in time for idle fidgets
static float wander(u32 seed, float t) {
    int k = (int)floorf(t);
    float f = t - k;
    float a = hash01(seed + k * 1013u) * 2 - 1, b = hash01(seed + (k + 1) * 1013u) * 2 - 1;
    return lerpf(a, b, f * f * (3 - 2 * f));
}
static float ease_io(float t) { t = saturate(t); return t * t * (3 - 2 * t); }

// ------------------------------------------------------------------ rest pose

static void rest(const Build* b, Rig* r) {
    memset(r, 0, sizeof *r);
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x, arm = b->upper_arm + b->forearm;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        // arms hang relaxed: a little away from the hips, elbows soft, hands slightly forward
        r->hand[i] = v3(s * (sx + 0.04f), sy - arm * 0.88f, 0.045f);
        r->thumb[i] = v3(s * -0.35f, 0, 1);
        r->elbow_pole[i] = v3(s * 0.5f, 0, -1);
        r->foot[i] = v3(s * b->foot_x, 0, 0);
    }
    r->knee_pole = v3(0, 0, 1);
    r->face = FACE_AUTO;
}

static void hand_at(Rig* r, int i, V3 p) { r->hand[i] = p; }

// ------------------------------------------------------------------ gait

typedef struct { float lift, z, pitch; } FootStep;
enum { DUTY_WALK = 58, DUTY_RUN = 36, DUTY_PUSH = 65 };   // percent of the cycle a foot is down

// how far the ankle rises so a pitched shoe rests on its toe or its heel
static float sole_lift(float pitch) { return (pitch > 0 ? 0.0955f : -0.0425f) * sinf(pitch) - 0.046f * (1 - cosf(pitch)); }

// one foot through a gait cycle; ph 0..1, stance for the first `duty` of it, toe off at `roll`
static FootStep gait_foot(float ph, float stride, int duty_pc, float lift, float roll) {
    const float STRIKE = -0.26f;
    FootStep f;
    float duty = duty_pc * 0.01f;
    ph = ph - floorf(ph);
    if (ph < duty) {
        float k = ph / duty;
        f.z = stride * (0.5f - k);
        f.pitch = STRIKE * (1 - smoothstep(0, 0.3f, k)) + 0.8f * roll * smoothstep(0.5f, 1.05f, k);
        f.lift = 0;
    } else {
        float k = (ph - duty) / (1 - duty);
        f.z = stride * (-0.5f + ease_io(k));
        f.pitch = lerpf(roll * (0.78f + 0.22f * smoothstep(0, 0.25f, k)), STRIKE, smoothstep(0.1f, 0.9f, k));
        f.lift = lift * sinf(k * PI_F) * (1 + 0.3f * (1 - k));
    }
    f.lift += sole_lift(f.pitch);
    return f;
}

// cycles per second (two steps each). stride is what a foot covers while it is down, so the cadence
// follows from the ground speed and planted feet stay planted
static float gait_rate(PebAnim a, float speed, float* stride) {
    float sp = maxf(speed, 0.0f);
    if (a == PEB_RUN) {
        *stride = clampf(0.28f + 0.075f * sp, 0.36f, 0.64f);
        return clampf(sp * DUTY_RUN * 0.01f / *stride, 1.3f, 3.4f);
    }
    if (a == PEB_PUSH) {
        *stride = clampf(0.16f + 0.1f * sp, 0.12f, 0.3f);
        return sp > 0.05f ? clampf(sp * DUTY_PUSH * 0.01f / *stride, 0.4f, 1.5f) : 0;
    }
    if (a == PEB_SWIM) {
        *stride = 0.2f;
        return 0.6f + 0.25f * sp;
    }
    *stride = clampf(0.20f + 0.12f * sp, 0.22f, 0.44f);
    return clampf(sp * DUTY_WALK * 0.01f / *stride, 0.6f, 2.4f);
}

// ------------------------------------------------------------------ anims

// a few personal stances so a lineup never looks cloned
static void anim_idle(const Peb* p, const Build* b, float t, u32 seed, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float br = sinf(t * 1.55f);
    int style = (seed >> 3) % 10;
    if (style >= 8 && b->upper_arm + b->forearm < 1.88f * sx) style -= 2;   // arms too short to fold over that chest
    float side = (seed & 1) ? 1.0f : -1.0f;      // which leg carries the weight
    // weight on one leg: hips shift over it, the other knee relaxes forward
    r->root.x = side * 0.014f + 0.006f * wander(seed + 7, t * 0.2f);
    r->root.y = 0.004f + 0.002f * br;
    r->roll = -side * 0.022f + 0.01f * wander(seed, t * 0.22f);
    r->yaw = side * 0.05f;
    r->pitch = -0.03f;
    r->sq = 0.005f * br;
    int free_leg = side > 0 ? 0 : 1;
    r->foot[free_leg].z += 0.045f;
    r->foot[free_leg].x *= 1.15f;
    r->foot_pitch[free_leg] = 0.12f;
    r->foot[free_leg].y = sole_lift(0.12f);
    r->head_yaw = 0.3f * wander(seed + 3, t * 0.28f) * smoothstep(0.25f, 0.65f, fabsf(wander(seed + 9, t * 0.15f))) - r->yaw;
    r->head_pitch = -0.03f + 0.04f * wander(seed + 5, t * 0.31f);
    r->head_roll = r->roll * 0.5f;
    if (style >= 6 && style <= 7) {
        // hands on hips, the fingers lying round the front of the waist
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            V3 tip = v3(s * 0.106f * b->torso_wx, 0.030f + 0.004f * br, 0.052f * b->torso_wz), plane, el;
            r->thumb[i] = v3(0, 1, -0.4f);
            r->elbow_pole[i] = v3(s, 0.1f, -0.5f);
            r->hand[i] = v3_add(tip, v3(s * 0.04f, 0.02f, -0.03f));
            el = limb_ik(v3(s * sx, sy, 0), &r->hand[i], b->upper_arm, b->forearm, r->elbow_pole[i], &plane);
            r->hand[i] = v3_sub(tip, v3_scale(v3_norm(v3_sub(r->hand[i], el)), 0.055f));
        }
        r->pitch = -0.045f;
    } else if (style >= 8) {
        // arms folded, the left on top: its elbow comes first, then each hand lies on the other arm
        float thick = (p->body % PEB_BODIES < 2 ? 0.026f : 0.034f) * b->limb_w + 0.015f;
        V3 plane, el;
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            r->thumb[i] = v3(0, 1, 0.3f);
            r->elbow_pole[i] = v3(s * 0.6f, -1, 0.5f);
        }
        r->hand[1] = v3(-sx * 0.34f, sy - 0.080f + 0.004f * br, 0.140f * b->torso_wz);
        el = limb_ik(v3(sx, sy, 0), &r->hand[1], b->upper_arm, b->forearm, r->elbow_pole[1], &plane);
        r->hand[0] = v3_add(el, v3(-0.035f, -0.012f, thick));
        el = limb_ik(v3(-sx, sy, 0), &r->hand[0], b->upper_arm, b->forearm, r->elbow_pole[0], &plane);
        r->hand[1] = v3_add(el, v3(0.035f, 0.030f, thick));
    } else {
        for (int i = 0; i < 2; i++) {
            r->hand[i].y += 0.005f * br;
            r->hand[i].z += 0.008f * sinf(t * 1.55f - 0.6f);
        }
    }
}

static void anim_locomotion(const Build* b, float ph, float speed, bool run, Rig* r) {
    float stride;
    gait_rate(run ? PEB_RUN : PEB_WALK, speed, &stride);
    float lift = run ? 0.11f : 0.05f;
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        FootStep f = gait_foot(ph + i * 0.5f, stride, run ? DUTY_RUN : DUTY_WALK, lift, run ? 1.0f : 0.6f);
        r->foot[i] = v3(s * b->foot_x * (run ? 0.75f : 0.9f), f.lift, f.z);
        r->foot_pitch[i] = f.pitch;
    }
    float w = ph * TAU_F;
    if (run) {
        float k = clampf(speed / 4.0f, 0.4f, 1.0f);
        r->pitch = 0.16f + 0.08f * k;
        r->root.y = -0.035f + 0.04f * fabsf(sinf(w)) - 0.015f * k;
        r->sq = -0.025f * maxf(0, cosf(2 * w));
        r->yaw = 0.12f * sinf(w);
        r->roll = 0.03f * cosf(w);
        r->head_pitch = -r->pitch * 0.7f + 0.03f * sinf(2 * w + 0.7f);
        r->head_yaw = -r->yaw * 0.8f;
        // pumping arms, elbows at ninety degrees
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            float sw = sinf(w + (i ? PI_F : 0)) * (0.11f + 0.05f * k);   // opposite to the same-side leg
            r->hand[i] = v3(s * (sx - 0.01f - 0.03f * maxf(0, sw * 6)), sy - 0.2f + 0.08f * maxf(0, sw * 5) + 0.02f, 0.05f + sw);
            r->thumb[i] = v3(s * -0.3f, 1, 0.4f);
            r->elbow_pole[i] = v3(s * 0.25f, -0.4f, -1);
        }
    } else {
        float k = clampf(speed / 1.6f, 0.3f, 1.0f);
        r->pitch = 0.03f + 0.03f * k;
        r->root.y = -0.012f - 0.012f * cosf(2 * w) * k;
        r->yaw = 0.07f * sinf(w) * k;
        r->roll = 0.022f * sinf(w);
        r->root.x = 0.008f * sinf(w);
        r->head_yaw = -r->yaw * 0.7f;
        r->head_pitch = 0.015f * cosf(2 * w + 0.6f);
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            float sw = sinf(w + (i ? PI_F : 0) - 0.25f);
            r->hand[i].z = 0.03f + 0.11f * k * sw;
            r->hand[i].y += 0.025f * k * maxf(0, sw) + 0.01f;
            r->hand[i].x = s * (sx + 0.03f - 0.012f * maxf(0, sw));
        }
    }
}

static void anim_jump(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float crouch = smoothstep(0.0f, 0.1f, t) * (1 - smoothstep(0.1f, 0.2f, t));
    float up = smoothstep(0.12f, 0.24f, t);
    r->root.y = -0.1f * crouch;
    r->sq = -0.05f * crouch + 0.07f * up * (1 - smoothstep(0.24f, 0.5f, t));
    r->pitch = 0.18f * crouch - 0.06f * up;
    float tuck = smoothstep(0.22f, 0.4f, t);
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        // arms swing back on the crouch, then up and out
        V3 back = v3(s * (sx + 0.04f), sy - 0.24f, -0.12f);
        V3 upp = v3(s * (sx + 0.1f), sy + 0.2f, 0.06f);
        r->hand[i] = v3_lerp(v3_lerp(r->hand[i], back, crouch), upp, up);
        r->thumb[i] = v3(s * -0.5f, 0.3f, 1);
        r->foot_pitch[i] = 0.4f * up;
        r->foot[i] = v3(s * b->foot_x, 0.07f * tuck * (i ? 1 : 0.6f) + sole_lift(0.4f * up), -0.03f * tuck);
    }
    r->head_pitch = 0.1f * crouch - 0.12f * up;
}

static void anim_fall(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    r->pitch = -0.12f;
    r->head_pitch = -0.2f;
    r->sq = 0.03f;
    r->hair_lean = 0.6f;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        float a = t * 9.0f + (i ? PI_F : 0);   // windmill
        r->hand[i] = v3(s * (sx + 0.12f), sy + 0.12f + 0.08f * sinf(a), 0.08f * cosf(a));
        r->thumb[i] = v3(0, 1, 0.3f);
        r->foot[i] = v3(s * b->foot_x, 0.06f + 0.05f * sinf(t * 8 + i * PI_F), 0.04f * cosf(t * 8 + i * PI_F));
        r->foot_pitch[i] = 0.4f;
    }
    r->face = FACE_SURPRISED;
}

// overhand throw with the right hand: charge 0..1 winds up, charge < 0 is the release
static void anim_throw(const Build* b, float charge, float release_t, bool have_t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float arm = (b->upper_arm + b->forearm) * 0.92f;
    V3 sh = v3(-sx, sy, 0);
    float c = saturate(charge);
    // stance: left foot forward, right foot back
    r->foot[0] = v3(-b->foot_x * 1.1f, 0, -0.1f);
    r->foot[1] = v3(b->foot_x * 1.1f, 0, 0.12f);
    r->root.y = -0.03f;
    float th;   // arm angle from straight up toward the front (radians)
    float rel = 0;
    if (charge >= 0) {
        th = lerpf(0.2f, -1.25f, ease_io(c));
        r->yaw = 0.55f * c;               // right shoulder back
        r->pitch = -0.1f * c + 0.03f;
        r->root.z = -0.03f * c;
        r->head_yaw = -r->yaw * 0.85f;    // eyes stay on the target
        r->face = c > 0.3f ? FACE_DETERMINED : FACE_AUTO;
        // lead arm points at the target
        r->hand[1] = v3_lerp(r->hand[1], v3(sx * 0.6f, sy + 0.05f, 0.26f), ease_io(c));
        r->thumb[1] = v3(0, 1, 0.3f);
    } else {
        float f = saturate(-charge);
        // the whip: fast arc over the shoulder, then follow through across the body
        float k = have_t ? smoothstep(0.0f, 0.13f, release_t) : 1;
        rel = f;
        th = lerpf(-1.25f, 2.45f, ease_out_cubic(k));
        th = lerpf(0.2f, th, f);
        r->yaw = lerpf(0.55f, -0.5f, ease_out_cubic(k)) * f;
        r->pitch = 0.22f * k * f + 0.03f;
        r->root.z = 0.04f * k * f;
        r->head_yaw = -r->yaw * 0.6f;
        r->face = (have_t && release_t < 0.35f) ? FACE_SHOUT : FACE_DETERMINED;
        if (f < 0.4f) r->face = FACE_AUTO;
        // the lead arm swings back past the hip
        r->hand[1] = v3_lerp(r->hand[1], v3(sx + 0.05f, sy - 0.2f, -0.1f), f * k);
        r->foot_pitch[0] = 0.5f * k * f;
        r->foot[0].y = sole_lift(r->foot_pitch[0]);
    }
    // elbow trails the hand during the wind-up (bent), extends on release
    float reach = arm * (charge >= 0 ? lerpf(0.9f, 0.72f, c) : lerpf(0.72f, 1.0f, saturate(rel)));
    // the hand passes outside the head, then crosses to the other hip
    V3 dir = v3(lerpf(0.1f, 0.4f, smoothstep(0.9f, 1.6f, th)) * sinf(th) - 0.34f * maxf(0, cosf(th)), cosf(th), sinf(th));
    hand_at(r, 0, v3_add(sh, v3_scale(v3_norm(dir), reach)));
    r->thumb[0] = v3(0.6f, 0.2f, -0.4f);
    r->elbow_pole[0] = v3(-0.8f, -0.6f, -0.4f);
}

// underarm, the way a bocce or bowls player delivers: step in, crouch over the front knee, the arm
// swings back past the hip on the charge and through low and forward on the release
static void anim_bowl(const Build* b, float charge, float release_t, bool have_t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float arm = (b->upper_arm + b->forearm) * 0.94f;
    V3 sh = v3(-sx, sy, 0);
    float c = saturate(charge), th, crouch;
    // stance: left foot steps forward, right foot stays back
    r->foot[0] = v3(-b->foot_x * 1.05f, 0, -0.12f);
    r->foot[1] = v3(b->foot_x * 1.05f, 0, 0.16f);
    r->knee_pole = v3(0, 0.3f, 1);
    if (charge >= 0) {
        th = lerpf(0.05f, -1.2f, ease_io(c));   // arm angle from straight down toward the front
        crouch = 0.4f + 0.6f * c;
        r->yaw = 0.18f * c;
        r->face = c > 0.3f ? FACE_DETERMINED : FACE_AUTO;
    } else {
        float f = saturate(-charge);
        float k = have_t ? smoothstep(0.0f, 0.22f, release_t) : 1;
        th = lerpf(0.05f, lerpf(-1.2f, 1.95f, ease_out_cubic(k)), f);
        crouch = lerpf(0.4f, 1.0f - 0.35f * k, f);
        r->yaw = lerpf(0.18f, -0.12f, k) * f;
        r->face = f > 0.4f ? FACE_DETERMINED : FACE_AUTO;
        r->foot_pitch[0] = 0.25f * k * f;
        r->foot[0].y = sole_lift(r->foot_pitch[0]);
    }
    r->root.y = -0.07f * crouch;
    r->root.z = 0.03f * crouch;
    r->pitch = 0.08f + 0.26f * crouch;
    r->head_pitch = -0.22f * crouch;   // eyes stay on the jack
    r->head_yaw = -r->yaw * 0.8f;
    // the lead arm floats out for balance
    r->hand[1] = v3(sx + 0.1f, sy - 0.16f + 0.04f * crouch, 0.1f);
    r->thumb[1] = v3(0, 1, 0.2f);
    V3 dir = v3(-0.12f * sinf(th), -cosf(th), sinf(th));
    hand_at(r, 0, v3_add(sh, v3_scale(v3_norm(dir), arm)));
    r->thumb[0] = v3(0.2f, 0.4f, 1);
    r->elbow_pole[0] = v3(-0.6f, 0.2f, -0.8f);
}

static void anim_cheer(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float ph = fmodf(t * 1.9f, 1.0f);
    float hop = sinf(ph * PI_F);
    r->root.y = 0.06f * hop - 0.02f;
    r->sq = 0.035f * hop - 0.04f * smoothstep(0.85f, 1.0f, ph);
    r->pitch = -0.08f;
    r->head_pitch = -0.12f;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        float pump = sinf((t * 3.8f + i * 0.5f) * TAU_F * 0.5f);
        r->hand[i] = v3(s * (sx + 0.1f), sy + 0.24f + 0.03f * pump, 0.04f);
        r->thumb[i] = v3(s * -1, 0.1f, 0.3f);
        r->elbow_pole[i] = v3(s, -0.2f, -0.5f);
        r->foot[i].y = 0.05f * hop;
        r->foot_pitch[i] = 0.3f * hop;
    }
    r->face = FACE_GRIN;
}

static void anim_celebrate(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float L = 2.2f;
    float u = fmodf(t, L);
    float crouch = smoothstep(0.0f, 0.18f, u) * (1 - smoothstep(0.18f, 0.28f, u));
    float air = u > 0.25f && u < 0.9f ? sinf((u - 0.25f) / 0.65f * PI_F) : 0;
    float land = u > 0.88f && u < 1.1f ? sinf((u - 0.88f) / 0.22f * PI_F) : 0;
    r->root.y = 0.22f * air - 0.09f * crouch - 0.06f * land;
    r->sq = 0.06f * air * (1 - air) * 4 * 0.5f - 0.05f * crouch - 0.05f * land;
    r->spin = TAU_F * ease_io((u - 0.28f) / 0.6f) * (u > 0.28f ? 1 : 0);
    r->pitch = 0.15f * crouch + 0.1f * land - 0.05f * air;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        V3 upv = v3(s * (sx + 0.08f), sy + 0.26f, 0.02f);
        r->hand[i] = v3_lerp(r->hand[i], upv, maxf(air, 1 - crouch) * (u < 1.1f ? 1 : 0));
        r->foot[i].y = 0.08f * air;
        r->foot_pitch[i] = 0.4f * air;
        r->thumb[i] = v3(s * -1, 0.2f, 0.4f);
    }
    if (u >= 1.1f) {
        // fist pumps after landing
        float k = u - 1.1f;
        float pump = maxf(0, sinf(k * 7.0f));
        r->hand[0] = v3(-sx - 0.02f, sy + 0.02f + 0.16f * pump, 0.12f);
        r->hand[1] = v3(sx + 0.05f, sy - 0.2f, 0.02f);
        r->thumb[0] = v3(1, 0.1f, 0.3f);
        r->elbow_pole[0] = v3(-1, -0.6f, 0);
        r->root.y = -0.03f - 0.02f * pump;
        r->pitch = 0.05f + 0.06f * pump;
        r->head_pitch = -0.08f;
    }
    r->face = FACE_GRIN;
}

static void anim_sad(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float sigh = smoothstep(0.0f, 0.4f, fmodf(t, 3.4f)) * (1 - smoothstep(0.6f, 1.8f, fmodf(t, 3.4f)));
    r->pitch = 0.14f - 0.05f * sigh;
    r->root.y = -0.02f + 0.008f * sigh;
    r->head_pitch = 0.32f - 0.1f * sigh;
    r->head_roll = 0.05f * sinf(t * 0.6f);
    r->roll = 0.02f * sinf(t * 0.5f);
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        r->hand[i] = v3(s * (sx - 0.01f), sy - (b->upper_arm + b->forearm) * 0.98f + 0.01f * sigh, 0.07f);
        r->foot[i] = v3(s * b->foot_x * 0.7f, 0, 0);
    }
    r->face = FACE_SAD;
}

static void anim_dizzy(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float w = t * TAU_F * 0.75f;
    r->pitch = 0.09f * sinf(w);
    r->roll = 0.12f * cosf(w);
    r->root.x = 0.03f * cosf(w);
    r->root.z = 0.02f * sinf(w);
    r->root.y = -0.025f;
    r->head_roll = 0.2f * cosf(w - 0.7f);
    r->head_pitch = 0.1f * sinf(w - 0.7f);
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        float f = sinf(w * 1.3f + i * 2.1f);
        r->hand[i] = v3(s * (sx + 0.14f + 0.04f * f), sy - 0.1f + 0.06f * f, 0.04f * cosf(w + i));
        r->thumb[i] = v3(0, 1, 0.5f);
        // little stumbling side steps
        float st = sinf(w + i * PI_F);
        r->foot[i] = v3(s * b->foot_x * 1.2f + 0.03f * cosf(w), 0.035f * maxf(0, st), 0.02f * st);
    }
    r->face = FACE_DIZZY;
    r->stars = 1;
}

static void anim_sit(const Build* b, float t, float seat_h, Rig* r) {
    float br = sinf(t * 1.4f);
    if (seat_h > 0.05f) {
        // on a seat: thighs along it, shins down toward the ground, hands resting on the thighs
        r->root.y = -(b->hip_y - 0.06f);
        r->root.z = -0.06f;
        r->pitch = 0.05f + 0.008f * br;
        r->head_pitch = -0.06f;
        r->head_yaw = 0.25f * wander(77, t * 0.25f);
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            r->foot[i] = v3(s * b->foot_x * 1.1f, -seat_h, b->thigh * 0.95f);
            r->foot_pitch[i] = 0;
            r->hand[i] = v3(s * (b->hip_x + 0.03f), 0.035f + 0.004f * br, b->thigh * 0.62f);
            r->thumb[i] = v3(s * -0.3f, 0.3f, 1);
            r->elbow_pole[i] = v3(s * 0.8f, -0.4f, -0.3f);
        }
        r->knee_pole = v3(0, 0.4f, 1);
        return;
    }
    // sitting on the ground: feet well out in front so the knees rise clear of the body,
    // hands resting on the knees, a slow breath
    r->root.y = -(b->hip_y - 0.075f);
    r->root.z = -0.05f;
    r->pitch = 0.06f + 0.008f * br;
    r->head_pitch = -0.1f;
    r->head_yaw = 0.25f * wander(77, t * 0.25f);
    float reach = (b->thigh + b->shin) * 0.8f;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        r->foot[i] = v3(s * b->foot_x * 1.25f, sole_lift(-0.15f), reach);
        r->foot_pitch[i] = -0.15f;
        r->hand[i] = v3(s * (b->hip_x + 0.035f), b->thigh * 0.62f + 0.004f * br, b->thigh * 0.85f);
        r->thumb[i] = v3(s * -0.3f, 0.3f, 1);
        r->elbow_pole[i] = v3(s * 0.8f, -0.4f, -0.3f);
    }
    r->knee_pole = v3(0, 1, 0.3f);
}

static void anim_glide(const Build* b, float t, float lean, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float arm = b->upper_arm + b->forearm;
    float wob = sinf(t * 2.1f);
    r->pitch = 0.42f + lean;
    r->roll = 0.06f * wob;
    r->head_pitch = -0.38f;
    r->hair_lean = 0.8f;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        r->hand[i] = v3(s * (sx + arm * 0.95f), sy + 0.03f + 0.03f * s * wob, -0.03f);
        r->thumb[i] = v3(0, 0, 1);
        r->elbow_pole[i] = v3(0, 1, -0.4f);
        r->foot[i] = v3(s * b->foot_x * 0.8f, 0.14f + 0.02f * sinf(t * 3 + i), -0.2f);
        r->foot_pitch[i] = 2.0f;   // hanging off a level shin
    }
    r->knee_pole = v3(0, -0.6f, 1);
    r->face = FACE_HAPPY;
}

static void anim_wave(const Build* b, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float w = sinf(t * TAU_F * 1.6f);
    r->roll = -0.035f + 0.012f * w;
    r->head_roll = 0.08f;
    r->head_pitch = -0.04f;
    r->hand[0] = v3(-sx - 0.11f + 0.05f * w, sy + 0.2f, 0.07f);
    r->thumb[0] = v3(0.4f + 0.6f * w, 0.3f, 1);   // palm toward the viewer
    r->elbow_pole[0] = v3(-1, -0.8f, 0);
    r->face = FACE_HAPPY;
}

static void anim_push(const Build* b, float ph, float speed, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float strain = 0.004f * sinf(t * 37.0f);
    r->pitch = 0.36f;
    r->root.y = -0.05f;
    r->root.z = -0.04f;
    r->head_pitch = -0.3f;
    for (int i = 0; i < 2; i++) {
        float s = i ? 1.0f : -1.0f;
        r->hand[i] = v3(s * (sx - 0.04f), sy + 0.02f + strain, 0.24f);
        r->thumb[i] = v3(s * -1, 1, 0);
        r->elbow_pole[i] = v3(s, -1, 0);
    }
    float stride;
    gait_rate(PEB_PUSH, speed, &stride);
    if (speed > 0.05f) {
        for (int i = 0; i < 2; i++) {
            FootStep f = gait_foot(ph + i * 0.5f, stride, DUTY_PUSH, 0.035f, 0.7f);
            r->foot[i] = v3((i ? 1 : -1) * b->foot_x, f.lift, f.z - 0.08f);
            r->foot_pitch[i] = f.pitch;
        }
    } else {
        r->foot[0] = v3(-b->foot_x, 0, 0.03f);
        r->foot[1] = v3(b->foot_x, sole_lift(0.45f), -0.2f);
        r->foot_pitch[1] = 0.45f;
    }
    r->face = FACE_DETERMINED;
}

static void anim_swim(const Build* b, float ph, float speed, float t, Rig* r) {
    float sy = b->shoulder_y - b->hip_y, sx = b->shoulder_x;
    float bob = 0.014f * sinf(t * 4.2f);
    r->feet_free = 1;
    // shoulders sit just at the waterline (y = 0)
    r->root.y = -(b->shoulder_y - 0.015f) + bob;
    float w = ph * TAU_F;
    if (speed > 0.3f) {
        // front crawl: alternating overhead strokes, body leaning into the water
        r->pitch = 0.55f;
        r->head_pitch = -0.55f;
        r->head_yaw = 0.25f * sinf(w);
        r->root.y -= 0.04f;
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            float a = w + (i ? PI_F : 0);
            r->hand[i] = v3(s * (sx + 0.02f), sy + 0.22f * cosf(a), 0.2f * sinf(a) + 0.05f);
            r->thumb[i] = v3(0, 0, 1);
            r->foot[i] = v3(s * b->foot_x * 0.6f, 0.08f + 0.05f * sinf(w * 2 + i * PI_F), -0.22f);
            r->foot_pitch[i] = 1.6f;
        }
        r->knee_pole = v3(0, -0.6f, 1);
    } else {
        // treading water: hands sculling at the surface, legs pedaling below
        r->pitch = 0.08f;
        for (int i = 0; i < 2; i++) {
            float s = i ? 1.0f : -1.0f;
            float a = t * 3.6f + (i ? PI_F : 0);
            r->hand[i] = v3(s * (sx + 0.13f + 0.04f * cosf(a)), sy - 0.06f, 0.08f + 0.05f * sinf(a));
            r->thumb[i] = v3(0, 0, 1);
            r->foot[i] = v3(s * b->foot_x, 0.08f + 0.05f * sinf(t * 3.2f + i * PI_F), 0.04f * cosf(t * 3.2f + i * PI_F));
            r->foot_pitch[i] = 0.6f;
        }
    }
}

// ------------------------------------------------------------------ blending

static void rig_lerp(Rig* out, const Rig* a, const Rig* b, float t) {
    const float* pa = (const float*)a;
    const float* pb = (const float*)b;
    float* po = (float*)out;
    // every field before `face` is a float (or made of floats)
    int n = (int)(offsetof(Rig, face) / sizeof(float));
    for (int i = 0; i < n; i++) po[i] = lerpf(pa[i], pb[i], t);
    out->face = b->face;
    out->look_x = b->look_x; out->look_y = b->look_y;
    out->dangle = b->dangle;
    out->hair_lean = lerpf(a->hair_lean, b->hair_lean, t);
    out->stars = b->stars;
}

// ------------------------------------------------------------------ instances

#define INST_MAX 96
static PebInst s_inst[INST_MAX];

bool peb_hand_world(const Peb* p, V3 near, int hand, V3* out) {
    u32 fr = gfx_frame_count(), h = peb_hash(p);
    PebInst* best = NULL;
    float bestd = 2.0f;
    for (int i = 0; i < INST_MAX; i++) {
        PebInst* e = &s_inst[i];
        if (!e->used || e->ptr != p || e->hash != h || e->hand_frame + 1 < fr) continue;
        float d = v3_dist(e->wpos, near);
        if (d < bestd) { best = e; bestd = d; }
    }
    if (!best) return false;
    *out = best->hand_w[hand & 1];
    return true;
}

PebInst* inst_get(const Peb* p, u32 hash, V3 wpos) {
    u32 fr = app_steps();
    PebInst* best = NULL;
    float bestd = 1e9f;
    for (int i = 0; i < INST_MAX; i++) {
        PebInst* e = &s_inst[i];
        if (!e->used || e->ptr != p || e->hash != hash) continue;
        float d = v3_dist(e->wpos, wpos);
        // claimed this frame at a different spot: that's another copy of the same peb
        if (e->frame == fr && d > 0.02f) continue;
        if (d < 2.0f && d < bestd) { best = e; bestd = d; }
    }
    if (best) return best;
    PebInst* v = &s_inst[0];
    for (int i = 0; i < INST_MAX; i++) {
        if (!s_inst[i].used) { v = &s_inst[i]; break; }
        if (s_inst[i].frame < v->frame) v = &s_inst[i];
    }
    memset(v, 0, sizeof *v);
    v->used = true;
    v->ptr = p;
    v->hash = hash;
    v->wpos = wpos;
    v->frame = fr - 1;
    v->anim = PEB_ANIM_COUNT;
    return v;
}

// ------------------------------------------------------------------ eval

static PebFace auto_face(PebAnim a) {
    switch (a) {
        case PEB_WAVE: case PEB_GLIDE: return FACE_HAPPY;
        case PEB_CHEER: case PEB_CELEBRATE: return FACE_GRIN;
        case PEB_SAD: return FACE_SAD;
        case PEB_DIZZY: return FACE_DIZZY;
        case PEB_PUSH: return FACE_DETERMINED;
        case PEB_FALL: return FACE_SURPRISED;
        default: return FACE_AUTO;
    }
}

static void eval_target(const Peb* p, const PebPose* pose, const Build* b, float ph, float release_t, bool have_t, Rig* r) {
    u32 seed = peb_hash(p);
    float t = pose->t;
    rest(b, r);
    switch (pose->anim) {
        case PEB_IDLE: anim_idle(p, b, t + (seed % 97) * 0.37f, seed, r); break;
        case PEB_WALK: anim_locomotion(b, ph, maxf(pose->speed, 0.6f), false, r); break;
        case PEB_RUN: anim_locomotion(b, ph, maxf(pose->speed, 2.0f), true, r); break;
        case PEB_JUMP: anim_jump(b, t, r); break;
        case PEB_FALL: anim_fall(b, t, r); break;
        case PEB_THROW: anim_throw(b, pose->charge, release_t, have_t, r); break;
        case PEB_BOWL: anim_bowl(b, pose->charge, release_t, have_t, r); break;
        case PEB_CHEER: anim_cheer(b, t, r); break;
        case PEB_SAD: anim_sad(b, t, r); break;
        case PEB_DIZZY: anim_dizzy(b, t, r); break;
        case PEB_SIT: anim_sit(b, t, pose->seat_h, r); break;
        case PEB_GLIDE: anim_glide(b, t, pose->lean, r); break;
        case PEB_WAVE: anim_wave(b, t, r); break;
        case PEB_PUSH: anim_push(b, ph, pose->speed, t, r); break;
        case PEB_SWIM: anim_swim(b, ph, pose->speed, t, r); break;
        case PEB_CELEBRATE: anim_celebrate(b, t, r); break;
        default: break;
    }
    for (int i = 0; i < 2; i++)
        if (pose->hand_w[i] > 0) r->hand[i] = v3_lerp(r->hand[i], pose->hand_at[i], saturate(pose->hand_w[i]));
    // hops lift the grounded feet with the body
    if (pose->anim == PEB_CHEER || pose->anim == PEB_CELEBRATE)
        for (int i = 0; i < 2; i++) r->foot[i].y += maxf(0, r->root.y);
    if (pose->anim != PEB_GLIDE) r->pitch += pose->lean;
    r->sq += pose->squash;
    if (pose->anim != PEB_THROW && pose->anim != PEB_BOWL && pose->anim != PEB_CHEER && pose->anim != PEB_CELEBRATE && r->face == FACE_AUTO)
        r->face = auto_face(pose->anim);
    // an explicit face from the caller wins, except while dizzy
    if (pose->face != FACE_AUTO && pose->anim != PEB_DIZZY) r->face = pose->face;
    // gaze: the caller's look, or idle glances when they leave it centered
    if (pose->look_x != 0 || pose->look_y != 0) {
        r->look_x = pose->look_x;
        r->look_y = pose->look_y;
    } else {
        float g = app_time() * 0.55f + (seed % 13);
        int k = (int)floorf(g);
        float hx = hash01(seed + k * 31u), hy = hash01(seed + k * 57u);
        bool center = hx < 0.35f;
        r->look_x = center ? 0 : (hx - 0.5f) * 1.4f;
        r->look_y = center ? 0 : (hy - 0.5f) * 0.6f;
    }
}

void rig_eval(const Peb* p, const PebPose* pose, const Build* b, PebInst* inst, Rig* r) {
    if (!inst) {
        float stride;
        float rate = gait_rate(pose->anim, pose->speed, &stride);
        eval_target(p, pose, b, pose->t * rate, 1.0f, false, r);
        r->dangle = v3(0.004f * sinf(pose->t * 1.7f), 0, 0.003f * sinf(pose->t * 1.3f));
        return;
    }
    u32 fr = app_steps();
    float dt = inst->frame == fr ? 0 : clampf((fr - inst->frame) * DT, 0, 0.1f);
    if (dt > 0) {
        float stride;
        inst->phase += dt * gait_rate(pose->anim, pose->speed, &stride);
        if (inst->phase > 1000) inst->phase -= 1000;
        if ((pose->anim == PEB_THROW || pose->anim == PEB_BOWL) && pose->charge < 0 && inst->charge_prev >= 0) inst->release_t = 0;
        else inst->release_t += dt;
        inst->charge_prev = pose->charge;
        if (pose->anim != inst->anim) {
            inst->from = inst->last;
            inst->since_switch = inst->anim == PEB_ANIM_COUNT ? 10 : 0;
            inst->anim = pose->anim;
        } else {
            inst->since_switch += dt;
        }
    }
    Rig target;
    eval_target(p, pose, b, inst->phase, inst->release_t, true, &target);
    // a full turn is where it started: blend the short way round
    if (inst->since_switch == 0) inst->from.spin = target.spin + wrap_pi(inst->from.spin - target.spin);
    float blend = inst->since_switch < 0.22f ? ease_io(inst->since_switch / 0.22f) : 1;
    if (blend < 1) rig_lerp(r, &inst->from, &target, blend);
    else *r = target;
    r->dangle = inst->spring;
    if (dt > 0) inst->last = *r;
}
