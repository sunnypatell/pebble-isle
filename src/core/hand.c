// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "hand.h"
#include "gfx.h"
#include "test.h"

// the library keeps these out of its headers
void interpret_ir_data(struct ir_t* ir, struct orient_t* orient);
void calculate_orientation(struct accel_t* cal, struct vec3w_t* accel, struct orient_t* orient, int smooth);
void calculate_gforce(struct accel_t* cal, struct vec3w_t* accel, struct gforce_t* gforce);

#define REPORT_HZ 100.0f
#define REPORT_DT (1.0f / REPORT_HZ)
#define PAST 32
#define CAM_PER_DEG 24.4f          // the camera spreads 1024 pixels over 42 degrees
#define BAR_PX_M 256.0f            // the sensor bar's width in camera pixels from one metre
#define BOX_W 560.0f               // the part of the camera's view the library lays over the screen
#define BOX_H 420.0f
#define ONE_G 104
#define CLIP_G 3.4f

typedef struct {
    const char* name;
    float metres;          // from the tv
    float tremor, drift;   // degrees rms: the 8 to 12 hz shake, and the slow wander around the aim
    float kick;            // degrees a button press knocks the remote
    float miss;            // share of a move's length it lands off by
    float over;            // how far a push toward the edge carries on past it
    float lag;             // seconds the tv shows its picture late
    float drop_every, drop_for;   // seconds between moments the camera loses the bar, and how long each lasts
    float shake_g;
} Grip;

static const Grip GRIPS[] = {
    {"steady", 2.0f, 0.03f, 0.08f, 0.15f, 0.03f, 0.2f, 0.017f, 0, 0, 3.0f},
    {"typical", 2.7f, 0.06f, 0.15f, 0.30f, 0.06f, 0.5f, 0.05f, 25, 0.15f, 2.4f},
    {"shaky", 3.2f, 0.12f, 0.30f, 0.50f, 0.10f, 0.9f, 0.083f, 9, 0.45f, 1.7f},
};

typedef struct { float x, y, vx, vy; } Arm;

typedef struct {
    Rng   rng;
    float wx[PAST], wy[PAST], sx[PAST], sy[PAST];   // wanted and seen pointer, one per frame
    float mx[PAST], my[PAST];      // where the player believes the remote points
    u32   wheld[PAST];
    bool  wshake[PAST];
    int   head;
    Arm   arm, mind;               // where the remote points, and where it would without mistakes
    float gx, gy;                  // where the arm is headed
    float fix_x, fix_y;            // correction for what the eye sees
    float off_x, off_y;            // how far the last move landed off
    float drift_x, drift_y, phase[3], wob;
    float kick_t, kick_x, kick_y;
    float shake_t, drop_t, next_drop;
    float owed;
    u32   held, last;
    int   cue, held_n, since, leap_n, thumb_n;   // the wanted buttons acted on so far, and frames since things
    float roll, ax, ay;            // tilt in the grip, and the g a moving arm puts on the remote
    struct accel_t cal;            // the library keeps its tilt smoothing in here
    WPADData d;
} Hand;

static const Grip* s_grip;
static Hand s_hand[MAX_PLAYERS];

static float gauss(Rng* r) {
    float a = 0;
    for (int i = 0; i < 6; i++) a += rng_f(r);
    return (a - 3.0f) * 1.414f;
}

void hand_init(void) {
    const char* name = test_get("hand", NULL);
    s_grip = NULL;
    for (int i = 0; name && i < ARRAY_LEN(GRIPS); i++)
        if (!strcmp(name, GRIPS[i].name)) s_grip = &GRIPS[i];
    if (name && !s_grip) test_finish_now(false, "unknown hand");
    if (!s_grip) return;
    bool below = !strcmp(test_get("bar", "above"), "below");
    for (int c = 0; c < MAX_PLAYERS; c++) {
        Hand* h = &s_hand[c];
        memset(h, 0, sizeof *h);
        h->rng.s = (u32)test_get_int("hand_seed", 1) * 2654435761u + (u32)c * 40503u + 7u;
        for (int i = 0; i < PAST; i++) {
            h->wx[i] = h->sx[i] = h->mx[i] = UI_W * 0.5f;
            h->wy[i] = h->sy[i] = h->my[i] = UI_H * 0.5f;
        }
        h->arm.x = h->mind.x = h->gx = UI_W * 0.5f;
        h->arm.y = h->mind.y = h->gy = UI_H * 0.5f;
        h->roll = 0.12f * gauss(&h->rng);
        h->next_drop = s_grip->drop_every * (0.3f + rng_f(&h->rng));
        for (int i = 0; i < 3; i++) h->phase[i] = rng_f(&h->rng) * TAU_F;
        h->cal.cal_zero.x = h->cal.cal_zero.y = h->cal.cal_zero.z = 512;
        h->cal.cal_g.x = h->cal.cal_g.y = h->cal.cal_g.z = ONE_G;
        h->cal.st_alpha = 0.3f;
        h->d.exp.type = WPAD_EXP_NONE;
        h->d.data_present = WPAD_DATA_BUTTONS | WPAD_DATA_ACCEL | WPAD_DATA_IR;
        h->d.ir.vres[0] = g_rmode->fbWidth - 1;
        h->d.ir.vres[1] = g_rmode->xfbHeight - 1;
        h->d.ir.pos = below ? WIIUSE_IR_BELOW : WIIUSE_IR_ABOVE;
        h->d.ir.offset[1] = below ? -110 : 110;
    }
    test_log("hand: %s", s_grip->name);
}

bool hand_on(void) { return s_grip != NULL; }
WPADData* hand_data(int c) { return &s_hand[c].d; }

// what the player answers to now: a picture is two frames old when it leaves the console, more behind a tv
static int past(const Hand* h, int more) {
    return (h->head + PAST - 2 - (int)(s_grip->lag * gfx_refresh_hz() + 0.5f) - more) % PAST;
}

static void start_kick(Hand* h, float size) {
    float a = gauss(&h->rng) * 0.6f, k = size * s_grip->kick * CAM_PER_DEG * (0.6f + 0.8f * rng_f(&h->rng));
    h->kick_t = 0.03f;             // the thumb pushes before the contact closes
    h->kick_x = k * sinf(a) * UI_W / BOX_W;
    h->kick_y = k * cosf(a) * UI_H / BOX_H;
}

// a press waits for the arm to arrive, and nobody repeats one before they could see what it did
static void buttons(Hand* h, int at, float miss) {
    const u32 pad = BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT;
    int again = (int)((0.08f + s_grip->lag) * gfx_refresh_hz());
    u32 out = h->held & ~pad;
    h->held_n++;
    h->since++;
    while (h->cue != at) {
        int k = (h->cue + 1) % PAST, behind = (at + PAST - h->cue) % PAST;
        u32 want = h->wheld[k] & ~pad, fresh = want & ~h->wheld[h->cue] & ~(h->since < again ? h->last : 0);
        if (fresh || (out & ~want)) {
            float dx = h->gx - h->mind.x, dy = h->gy - h->mind.y;
            bool there = dx * dx + dy * dy < 12.0f * 12.0f && (h->leap_n <= 0 || miss < 25.0f);
            if (h->held_n < 3 || (!there && behind < 14)) break;
            out = (out & want) | fresh;
            h->cue = k;
            break;
        }
        h->cue = k;
    }
    if (h->cue == at && h->since >= again) out |= h->wheld[at] & ~pad;
    u32 fresh = out & ~h->held;
    if (fresh) h->since = 0, h->last = fresh;
    if ((out ^ h->held) & ~pad) h->held_n = 0;
    if (fresh & (BTN_A | BTN_B)) start_kick(h, 1.0f);
    else if (h->held & ~out & (BTN_A | BTN_B)) start_kick(h, -0.5f);
    // one thumb works the d-pad and a: it cannot be on both
    h->thumb_n = out & BTN_A ? 5 : h->thumb_n > 0 ? h->thumb_n - 1 : 0;
    h->held = out | (h->thumb_n > 0 ? 0 : h->wheld[at] & pad);
}

void hand_frame(int c, const HandWant* w) {
    Hand* h = &s_hand[c];
    h->head = (h->head + 1) % PAST;
    float px = h->wx[(h->head + PAST - 1) % PAST], py = h->wy[(h->head + PAST - 1) % PAST];
    h->wx[h->head] = w->x;
    h->wy[h->head] = w->y;
    h->wheld[h->head] = w->held;
    h->wshake[h->head] = w->shake;
    h->sx[h->head] = w->seen_x;
    h->sy[h->head] = w->seen_y;
    h->mx[h->head] = h->mind.x;
    h->my[h->head] = h->mind.y;
    float leap = sqrtf((w->x - px) * (w->x - px) + (w->y - py) * (w->y - py));
    h->leap_n = leap > 60 ? 24 : h->leap_n - 1;
    h->off_x += gauss(&h->rng) * s_grip->miss * leap;
    h->off_y += gauss(&h->rng) * s_grip->miss * leap;
    int hz = gfx_refresh_hz(), at = past(h, 0), look = past(h, hz / 8);
    // the eye compares where the pointer was with where the hand believed it was
    float ex = h->mx[look] - h->sx[look], ey = h->my[look] - h->sy[look];
    h->fix_x = clampf(h->fix_x + ex * 3.0f / hz, -120, 120);
    h->fix_y = clampf(h->fix_y + ey * 3.0f / hz, -120, 120);
    ex = h->wx[look] - h->sx[look];
    ey = h->wy[look] - h->sy[look];
    // the arm waits for the thumb before it moves on
    int go = h->cue == at ? at : (h->cue + 1) % PAST;
    h->gx = h->wx[go];
    h->gy = h->wy[go];
    buttons(h, at, sqrtf(ex * ex + ey * ey));
    if (h->wshake[at]) h->shake_t = 0.45f;
    h->owed += REPORT_HZ / hz;
}

// about 0.2 s to get somewhere new, without overshooting
static void reach(Arm* a, float x, float y) {
    const float w = 24.0f;
    a->vx += ((x - a->x) * w * w - 2 * w * a->vx) * REPORT_DT;
    a->vy += ((y - a->y) * w * w - 2 * w * a->vy) * REPORT_DT;
    a->x += a->vx * REPORT_DT;
    a->y += a->vy * REPORT_DT;
}

// steady state of a slow random wander with this rms
static float wander(Rng* r, float v, float rms, float tau) {
    float k = REPORT_DT / tau;
    return v * (1 - k) + gauss(r) * rms * sqrtf(2 * k);
}

static void dot(Hand* h, int i, float x, float y, bool seen) {
    struct ir_dot_t* o = &h->d.ir.dot[i];
    x += gauss(&h->rng) * 0.45f;
    y += gauss(&h->rng) * 0.45f;
    o->visible = seen && x >= 0 && x < 1024 && y >= 0 && y < 768;
    o->rx = (s16)clampf(floorf(x + 0.5f), 0, 1023);
    o->ry = (s16)clampf(floorf(y + 0.5f), 0, 767);
}

static s16 counts(float g) { return (s16)(512 + clampf(g, -CLIP_G, CLIP_G) * ONE_G); }

bool hand_report(int c) {
    Hand* h = &s_hand[c];
    if (h->owed < 1) return false;
    h->owed -= 1;
    const Grip* k = s_grip;
    // toward the edge an arm carries on past the screen
    float tx = h->gx, ty = h->gy, cx = UI_W * 0.5f, cy = UI_H * 0.5f;
    float nx = (tx - cx) / cx, ny = (ty - cy) / cy;
    if (fabsf(nx) > 0.6f) tx += signf(nx) * (fabsf(nx) - 0.6f) * k->over * cx;
    if (fabsf(ny) > 0.6f) ty += signf(ny) * (fabsf(ny) - 0.6f) * k->over * cy;
    tx += h->fix_x + h->off_x;
    ty += h->fix_y + h->off_y;
    h->off_x -= h->off_x * 3.0f * REPORT_DT;
    h->off_y -= h->off_y * 3.0f * REPORT_DT;
    float ovx = h->arm.vx, ovy = h->arm.vy;
    reach(&h->arm, tx, ty);
    reach(&h->mind, h->gx, h->gy);
    const float ux = CAM_PER_DEG * UI_W / BOX_W, uy = CAM_PER_DEG * UI_H / BOX_H;
    h->drift_x = wander(&h->rng, h->drift_x, k->drift * ux, 0.6f);
    h->drift_y = wander(&h->rng, h->drift_y, k->drift * uy, 0.6f);
    static const float HZ[3] = {7.9f, 9.4f, 11.3f};
    float jx = 0, jy = 0;
    for (int i = 0; i < 3; i++) {
        h->phase[i] = wrap_pi(h->phase[i] + (HZ[i] + gauss(&h->rng) * 6.0f) * TAU_F * REPORT_DT);
        jx += sinf(h->phase[i]);
        jy += cosf(h->phase[i] + i * 1.3f);
    }
    h->wob = clampf(wander(&h->rng, h->wob, 0.35f, 0.8f), -0.7f, 0.9f);
    float amp = k->tremor * 0.816f * (1 + h->wob);
    float x = h->arm.x + h->drift_x + jx * amp * ux, y = h->arm.y + h->drift_y + jy * amp * uy;
    h->kick_t += REPORT_DT;
    float kt = h->kick_t / 0.05f, kv = kt * expf(1 - kt);
    x += h->kick_x * kv;
    y += h->kick_y * kv;
    float g = 0, s = 0;
    if (h->shake_t > 0) {
        h->shake_t -= REPORT_DT;
        s = sinf((0.45f - h->shake_t) * TAU_F * 5.0f);
        g = s * k->shake_g;
        x += s * 90;
        y += s * 260;
    }
    h->next_drop -= REPORT_DT;
    if (k->drop_every > 0 && h->next_drop <= 0) {
        h->drop_t = k->drop_for * (0.5f + rng_f(&h->rng));
        h->next_drop = k->drop_every * (0.4f + 1.2f * rng_f(&h->rng));
    }
    if (h->drop_t > 0) h->drop_t -= REPORT_DT;

    WPADData* d = &h->d;
    float ax = (1024 - BOX_W) * 0.5f + x / UI_W * BOX_W - 512, ay = (768 - BOX_H) * 0.5f + d->ir.offset[1] + y / UI_H * BOX_H - 384;
    float half = BAR_PX_M / k->metres * 0.5f, cr = cosf(h->roll), sr = sinf(h->roll);
    for (int i = 0; i < 2; i++) {
        float bx = ax + (i ? half : -half);
        dot(h, i, 512 + cr * bx + sr * ay, 384 - sr * bx + cr * ay, h->drop_t <= 0);
    }
    // the sensor sits about 0.2 m from the wrist it turns around
    float lever = 0.2f / 9.81f / 57.3f / REPORT_DT;
    h->ax += ((h->arm.vx - ovx) / ux * lever - h->ax) * 0.3f;
    h->ay += ((h->arm.vy - ovy) / uy * lever - h->ay) * 0.3f;
    float up = 0.15f;
    d->accel.x = counts(sinf(h->roll) + h->ax + 0.15f * g + gauss(&h->rng) * 0.02f);
    d->accel.y = counts(sinf(up) + 0.45f * g + gauss(&h->rng) * 0.02f);
    d->accel.z = counts(cosf(h->roll) * cosf(up) - h->ay + g + gauss(&h->rng) * 0.02f);
    d->btns_h = h->held;
    calculate_orientation(&h->cal, &d->accel, &d->orient, 1);
    calculate_gforce(&h->cal, &d->accel, &d->gforce);
    interpret_ir_data(&d->ir, &d->orient);
    return true;
}
