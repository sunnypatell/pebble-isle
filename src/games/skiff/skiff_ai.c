// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// cpu skippers: read the water, keep a fighting distance, dodge incoming balls, lead shots,
// and on higher skill look for a bank off the sea walls. the autotest bot is this brain too
#include "skiff.h"

typedef struct {
    float react, think_lo, think_hi, aim_err, lead, fire_p, bank_p, dodge, mine_p, keep;
} Skill;

// easy must lose to a kid, hard should push an adult
static const Skill SKILLS[3] = {
    {0.55f, 0.45f, 0.8f, 0.20f, 0.35f, 0.35f, 0.00f, 0.25f, 0.05f, 7.5f},
    {0.32f, 0.25f, 0.5f, 0.09f, 0.75f, 0.65f, 0.25f, 0.6f, 0.15f, 7.0f},
    {0.18f, 0.12f, 0.3f, 0.035f, 0.95f, 0.9f, 0.5f, 0.9f, 0.3f, 6.5f},
};

typedef struct {
    Rng rng;
    const Skill* k;
    int style, target;
    float think, wx, wz, orbit, err_x, err_z, dodge_t, dodge_x, dodge_z, fire_wait;
    float via_x, via_z;            // the next point on the way there
    float side;                    // which way it is going round whatever is ahead
    float about, about_t;          // coming about: the way it turns, and for how long yet
    float grace;                   // holds fire this long after the start
    float spread;                  // how far a fixed gun's aim strays, 1 = a regular crew
    float ax, az;                  // smoothed aim point, so a cpu turret swings like a hand on the pointer
    int kind, leg;
    float sx, sz, px, pz, mine_t;
    bool have_shot;
    float shot_x, shot_z;
} Brain;

static Brain s_br[MAX_BOATS];
static Skill s_crew[MAX_BOATS];
static int s_seen, s_left, s_row;      // what the route grid was made for, how many of its rows are out of date, the last one done
static const char* STYLE_NAME[ST_COUNT] = {"Hunter", "Sniper", "Trickster", "Brawler"};

const char* ai_style_name(int style) { return STYLE_NAME[clampi(style, 0, ST_COUNT - 1)]; }

static float br(Brain* b, float lo, float hi) { return rng_range(&b->rng, lo, hi); }

void ai_init(int i, int skill, int style, u32 seed) {
    Brain* b = &s_br[i];
    memset(b, 0, sizeof *b);
    b->rng.s = seed * 2654435761u + (u32)i * 40503u + 17u;
    b->k = &SKILLS[clampi(skill, 0, 2)];
    b->style = style;
    b->target = -1;
    b->orbit = b->side = br(b, 0, 1) < 0.5f ? 1.0f : -1.0f;
    b->think = br(b, 0.1f, 0.4f);
    b->mine_t = br(b, 1.5f, 4.0f);
    b->ax = g_boat[i].aim_x;
    b->az = g_boat[i].aim_z;
    s_seen = -1;
    s_row = 0;
}

static bool moored(const Boat* o) { return o->alive && (o->kind == BK_GUNBUOY || o->kind == BK_MORTAR); }

static bool within(float dx, float dz, float r) { return dx * dx + dz * dz < r * r; }

// crates, barrels, closed booms and moored craft stop a hull as well as stone does, and a skipper goes round live mines
static bool hull_fits(const Boat* me, float x, float z, float r) {
    for (int j = 0; j < g_nboats; j++)
        if (&g_boat[j] != me && moored(&g_boat[j]) && within(x - g_boat[j].x, z - g_boat[j].z, r + 1.0f)) return false;
    for (int k = 0; me && k < MAX_MINES; k++)
        if (g_mine[k].used && g_mine[k].t > MINE_ARM - 0.5f && within(x - g_mine[k].x, z - g_mine[k].z, r + 1.2f)) return false;
    return arena_has_room(x, z, r);
}

static bool open_water(const Boat* me, float h, float reach) {
    float s = sinf(h), c = cosf(h);
    for (float d = 1.0f; d < reach + 0.9f; d += 0.9f)
        if (!hull_fits(me, me->x + s * minf(d, reach), me->z + c * minf(d, reach), 0.72f)) return false;
    return true;
}

// ---- the way there: the basin on a grid of one unit

#define COLS 28
#define ROWS 17
static u8 s_shut[ROWS * COLS];     // cells no hull fits in

static int cell_of(float x, float z) { return clampi((int)(z + ROWS * 0.5f), 0, ROWS - 1) * COLS + clampi((int)(x + COLS * 0.5f), 0, COLS - 1); }
static float cell_x(int k) { return k % COLS - COLS * 0.5f + 0.5f; }
static float cell_z(int k) { return k / COLS - ROWS * 0.5f + 0.5f; }

// a row a frame from when a crate goes, a moored craft sinks or a boom moves
void ai_look_around(void) {
    int now = g_arena.nobs;
    for (int i = 0; i < g_arena.nobs; i++) now += g_arena.obs[i].kind == OB_BOOM ? (int)(g_arena.obs[i].yaw * 40) * 1024 : g_arena.obs[i].alive * 64;
    for (int j = 0; j < g_nboats; j++) now += moored(&g_boat[j]) * 7;
    if (now != s_seen) s_seen = now, s_left = ROWS;
    if (s_left <= 0) return;
    s_left--;
    s_row = (s_row + 1) % ROWS;
    for (int k = s_row * COLS; k < (s_row + 1) * COLS; k++) s_shut[k] = !hull_fits(NULL, cell_x(k), cell_z(k), 0.8f);
}

static bool sees(const Boat* me, float x, float z) {
    float dx = x - me->x, dz = z - me->z, l = sqrtf(dx * dx + dz * dz);
    for (float d = 1.0f; d < l; d += 0.5f)
        if (s_shut[cell_of(me->x + dx * d / l, me->z + dz * d / l)]) return false;
    return true;
}

// breadth first from the waypoint back to the boat, then along that as far as it can see
static void find_way(Brain* b, const Boat* me) {
    static const s8 DX[8] = {1, -1, 0, 0, 1, 1, -1, -1}, DZ[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    static s8 came[ROWS * COLS];
    static u16 open[ROWS * COLS];
    b->via_x = b->wx;
    b->via_z = b->wz;
    if (sees(me, b->wx, b->wz)) return;
    memset(came, -1, sizeof came);
    int goal = cell_of(b->wx, b->wz), here = cell_of(me->x, me->z), n = 1;
    open[0] = (u16)goal;
    came[goal] = 8;
    for (int k = 0; k < n && came[here] < 0; k++) {
        int x = open[k] % COLS, z = open[k] / COLS;
        for (int d = 0; d < 8; d++) {
            int a = x + DX[d], c = z + DZ[d], q = c * COLS + a;
            if (a < 0 || c < 0 || a >= COLS || c >= ROWS || came[q] >= 0 || (s_shut[q] && q != here)) continue;
            if (d > 3 && (s_shut[z * COLS + a] || s_shut[c * COLS + x])) continue;
            came[q] = (s8)d;
            open[n++] = (u16)q;
        }
    }
    for (int k = here, step = 0; came[k] >= 0 && came[k] < 8; step++) {
        k -= DZ[came[k]] * COLS + DX[came[k]];
        if (step && !sees(me, cell_x(k), cell_z(k))) break;
        b->via_x = cell_x(k);
        b->via_z = cell_z(k);
    }
}

// the open heading closest to the one wanted, but slow to change sides: it goes round things instead of dithering
static void steer_clear(Brain* b, const Boat* me, float* gx, float* gz, float reach) {
    static const s8 FAN[] = {0, 1, 2, 3, -1, 4, -2, 5, -3, 6, -4, -5};
    float want = atan2f(*gx, *gz);
    for (int k = 0; k < ARRAY_LEN(FAN); k++) {
        float h = want + FAN[k] * 0.42f * b->side;
        if (!open_water(me, h, reach)) continue;
        if (FAN[k] < 0) b->side = -b->side;
        // a bow lying against something can't swing through it: come about the other way, and see it through
        float turn = wrap_pi(h - me->h), s = turn > 0 ? 1.0f : -1.0f, l = me->h + s * 0.4f, r = me->h - s * 0.4f;
        b->about_t -= DT;
        if (fabsf(turn) < 0.9f) b->about_t = 0;
        else if (b->about_t <= 0 && !hull_fits(me, me->x + sinf(l), me->z + cosf(l), 0.7f) && hull_fits(me, me->x + sinf(r), me->z + cosf(r), 0.7f)) b->about = -s, b->about_t = 1.4f;
        if (b->about_t > 0) h = me->h + b->about * 1.3f;
        *gx = sinf(h);
        *gz = cosf(h);
        return;
    }
}

// is the straight path between two points free of anything a ball would hit?
static bool clear_path(float x0, float z0, float x1, float z1) {
    float dx = x1 - x0, dz = z1 - z0, len = sqrtf(dx * dx + dz * dz);
    int n = (int)(len / 0.3f) + 1;
    for (int k = 1; k < n; k++) {
        float t = (float)k / n, nx, nz;
        if (arena_ball_hit(x0 + dx * t, z0 + dz * t, BALL_R, &nx, &nz) >= 0) return false;
    }
    return true;
}

// would this shot come back off the first wall into our own hull? trace it like the ball flies
static bool self_risk(const Boat* me, float mx, float mz, float ax, float az) {
    float dx = ax - mx, dz = az - mz, l = sqrtf(dx * dx + dz * dz) + 1e-5f, nx, nz;
    dx /= l;
    dz /= l;
    float x = mx, z = mz, after = 0;
    int bounce = 0;
    for (int k = 0; k < 160; k++) {
        x += dx * 0.2f;
        z += dz * 0.2f;
        int ob = arena_ball_hit(x, z, BALL_R, &nx, &nz);
        if (ob >= 0) {
            if (bounce || g_arena.obs[ob].kind == OB_CRATES || g_arena.obs[ob].kind == OB_BARRELS) return false;
            float vn = dx * nx + dz * nz;
            dx -= 2 * vn * nx;
            dz -= 2 * vn * nz;
            bounce = 1;
            continue;
        }
        if (bounce) {
            after += 0.2f;
            // where we will roughly be by the time the ball comes back
            float t = (k * 0.2f) / BALL_SPEED, px = me->x + me->vx * t, pz = me->z + me->vz * t;
            if ((x - px) * (x - px) + (z - pz) * (z - pz) < 1.8f * 1.8f) return true;
            if (after > 9) return false;
        }
    }
    return false;
}

// a one-cushion bank off one of the four long sea walls
static bool find_bank(float mx, float mz, float tx, float tz, float* ax, float* az) {
    float best = 1e9f;
    bool found = false;
    for (int w = 0; w < 4; w++) {
        float rx = tx, rz = tz, plane = (w < 2) ? (w == 0 ? -ARENA_HX : ARENA_HX) : (w == 2 ? -ARENA_HZ : ARENA_HZ);
        if (w < 2) rx = 2 * (plane + (w == 0 ? BALL_R : -BALL_R)) - tx;
        else rz = 2 * (plane + (w == 2 ? BALL_R : -BALL_R)) - tz;
        // where the line to the mirrored target meets the wall
        float t;
        if (w < 2) t = (plane + (w == 0 ? BALL_R : -BALL_R) - mx) / (rx - mx + 1e-6f);
        else t = (plane + (w == 2 ? BALL_R : -BALL_R) - mz) / (rz - mz + 1e-6f);
        if (t <= 0.05f || t >= 0.98f) continue;
        float hx = mx + (rx - mx) * t, hz = mz + (rz - mz) * t;
        if (fabsf(hx) > ARENA_HX - 1.4f || fabsf(hz) > ARENA_HZ - 1.4f) {
            if (w < 2 && fabsf(hz) > ARENA_HZ - 1.4f) continue;
            if (w >= 2 && fabsf(hx) > ARENA_HX - 1.4f) continue;
        }
        float pull = 0.08f;
        if (!clear_path(mx, mz, hx - (w < 2 ? (w == 0 ? -pull : pull) : 0), hz - (w >= 2 ? (w == 2 ? -pull : pull) : 0))) continue;
        if (!clear_path(hx, hz, tx, tz)) continue;
        float len = sqrtf((rx - mx) * (rx - mx) + (rz - mz) * (rz - mz));
        if (len > BALL_SPEED * BALL_LIFE * 0.85f || len >= best) continue;
        best = len;
        *ax = hx;
        *az = hz;
        found = true;
    }
    return found;
}

static int pick_target(int i) {
    Brain* b = &s_br[i];
    Boat* me = &g_boat[i];
    int best = -1;
    float bd = 1e9f;
    for (int j = 0; j < g_nboats; j++) {
        Boat* o = &g_boat[j];
        if (j == i || !o->used || !o->alive || o->team == me->team) continue;
        float d = (o->x - me->x) * (o->x - me->x) + (o->z - me->z) * (o->z - me->z);
        // whoever is closest, but nobody drops a mark lightly and hunters hardly at all
        if (j == b->target) d *= b->style == ST_HUNTER ? 0.5f : 0.8f;
        else if (b->target < 0) d *= br(b, 0.7f, 1.4f);
        if (d < bd) {
            bd = d;
            best = j;
        }
    }
    return best;
}

static void think(int i) {
    Brain* b = &s_br[i];
    Boat* me = &g_boat[i];
    b->target = pick_target(i);
    b->think = br(b, b->k->think_lo, b->k->think_hi);
    if (b->target < 0) {
        b->wx = b->via_x = 0;
        b->wz = b->via_z = 0;
        return;
    }
    Boat* t = &g_boat[b->target];
    // hold a fighting distance on a slow orbit around the mark
    float keep = b->k->keep * (b->style == ST_SNIPER ? 1.25f : b->style == ST_BRAWLER ? 0.75f : 1.0f) * (b->kind == BK_HUNTER ? 1.6f : 1.0f);
    float dx = me->x - t->x, dz = me->z - t->z;
    if (br(b, 0, 1) < (b->kind == BK_HUNTER ? 0.3f : 0.15f)) b->orbit = -b->orbit;
    float ang = atan2f(dx, dz) + b->orbit * 0.7f;
    float wx = t->x + sinf(ang) * keep, wz = t->z + cosf(ang) * keep;
    wx = clampf(wx, -ARENA_HX + 2.0f, ARENA_HX - 2.0f);
    wz = clampf(wz, -ARENA_HZ + 2.0f, ARENA_HZ - 2.0f);
    for (int tries = 0; tries < 4 && !hull_fits(me, wx, wz, 1.2f); tries++) {
        wx = clampf(wx + br(b, -3, 3), -ARENA_HX + 2.0f, ARENA_HX - 2.0f);
        wz = clampf(wz + br(b, -3, 3), -ARENA_HZ + 2.0f, ARENA_HZ - 2.0f);
    }
    b->wx = wx;
    b->wz = wz;
    find_way(b, me);
    // aim: lead the mark by its velocity, with a skill-scaled error that refreshes each think
    float mx, mz;
    boat_muzzle(me, &mx, &mz);
    float dist = sqrtf((t->x - mx) * (t->x - mx) + (t->z - mz) * (t->z - mz));
    float lead = dist / BALL_SPEED * b->k->lead;
    float px = t->x + t->vx * lead, pz = t->z + t->vz * lead;
    // snipers settle their aim, brawlers snap off rough shots
    float e = b->k->aim_err * dist * (b->style == ST_SNIPER ? 0.55f : b->style == ST_BRAWLER ? 1.2f : 1.0f);
    b->err_x = br(b, -e, e);
    b->err_z = br(b, -e, e);
    b->have_shot = false;
    if (clear_path(mx, mz, px, pz)) {
        b->have_shot = !self_risk(me, mx, mz, px, pz);
        b->shot_x = px;
        b->shot_z = pz;
    } else {
        float bank = b->k->bank_p * (b->style == ST_TRICKSTER ? 0.95f : 0.8f);
        float ax = 0, az = 0;
        if (br(b, 0, 1) < bank && find_bank(mx, mz, px, pz, &ax, &az)) {
            b->have_shot = !self_risk(me, mx, mz, ax, az);
            b->shot_x = ax;
            b->shot_z = az;
            b->err_x *= 0.3f;
            b->err_z *= 0.3f;
        } else {
            b->shot_x = px;
            b->shot_z = pz;
        }
    }
    b->fire_wait = b->k->react * br(b, 0.6f, 1.4f);
}

// time and distance of closest approach of an enemy ball to this hull
static bool ball_threat(int i, float* away_x, float* away_z) {
    Boat* me = &g_boat[i];
    float best = 1e9f;
    bool found = false;
    for (int k = 0; k < MAX_BALLS; k++) {
        Ball* B = &g_ball[k];
        if (!B->used || (B->owner == i && B->bounces == 0)) continue;
        float rx = me->x - B->x, rz = me->z - B->z;
        float vv = B->vx * B->vx + B->vz * B->vz;
        float t = (rx * B->vx + rz * B->vz) / (vv + 1e-6f);
        if (t < 0 || t > 1.8f) continue;
        float cx = B->x + B->vx * t - me->x, cz = B->z + B->vz * t - me->z;
        float miss = sqrtf(cx * cx + cz * cz);
        if (miss > 1.9f || t >= best) continue;
        best = t;
        // slide out sideways from the ball's line
        float px = -B->vz, pz = B->vx, l = sqrtf(px * px + pz * pz) + 1e-6f;
        float side = (cx * px + cz * pz) < 0 ? 1.0f : -1.0f;
        *away_x = -px / l * side;
        *away_z = -pz / l * side;
        found = true;
    }
    return found;
}

void ai_update(int i, AiOut* out) {
    Brain* b = &s_br[i];
    Boat* me = &g_boat[i];
    memset(out, 0, sizeof *out);
    out->ax = b->ax;
    out->az = b->az;
    if (!me->alive) return;
    b->think -= DT;
    if (b->think <= 0) think(i);
    float dx = b->wx - me->x, dz = b->wz - me->z, d = sqrtf(dx * dx + dz * dz), gx, gz;
    if (d < 1.5f) {
        // never sit still under fire: at the waypoint, keep circling it
        gx = dx - dz * b->orbit;
        gz = dz + dx * b->orbit;
        d = sqrtf(gx * gx + gz * gz);
    } else {
        gx = b->via_x - me->x;
        gz = b->via_z - me->z;
        if (gx * gx + gz * gz < 1.2f) find_way(b, me);
    }
    float gl = sqrtf(gx * gx + gz * gz);
    gx = gl > 0.3f ? gx / gl : 0;
    gz = gl > 0.3f ? gz / gl : 0;
    // mission hunters never slow down: a moving target is a hard target
    float throttle = clampf(d / 2.5f, b->kind == BK_HUNTER ? 0.85f : 0.5f + 0.15f * (b->k->dodge > 0.5f), 1.0f);
    // incoming fire beats everything else
    float ax_, az_;
    if (b->dodge_t > 0) b->dodge_t -= DT;
    // mission hunters read every ball in the water; others notice with a skill-scaled chance
    else if (br(b, 0, 1) < (b->kind == BK_HUNTER ? 1.0f : b->k->dodge * 0.25f) && ball_threat(i, &ax_, &az_)) {
        b->dodge_t = 0.8f;
        b->dodge_x = ax_;
        b->dodge_z = az_;
    }
    if (b->dodge_t > 0) {
        gx = b->dodge_x;
        gz = b->dodge_z;
        throttle = 1;
    }
    // the red rings say where shells will land: get out from under them
    for (int k = 0; k < MAX_SHELLS; k++) {
        Shell* S = &g_shell[k];
        if (!S->used || S->t < 0.25f) continue;
        float sx = me->x - S->x1, sz = me->z - S->z1, sd = sqrtf(sx * sx + sz * sz) + 1e-4f;
        if (sd < 2.8f) {
            gx = sx / sd;
            gz = sz / sd;
            throttle = 1;
        }
    }
    // give armed mines a wide berth, our own included
    for (int k = 0; k < MAX_MINES; k++) {
        Mine* M = &g_mine[k];
        if (!M->used || M->t < MINE_ARM - 0.3f) continue;
        float mx = me->x - M->x, mz = me->z - M->z, md = sqrtf(mx * mx + mz * mz) + 1e-4f;
        if (md < 3.2f) {
            float w = (3.2f - md) / 3.2f * 2.2f;
            gx += mx / md * w;
            gz += mz / md * w;
            float l = sqrtf(gx * gx + gz * gz) + 1e-4f;
            gx /= l;
            gz /= l;
            throttle = maxf(throttle, 0.7f);
        }
    }
    steer_clear(b, me, &gx, &gz, b->dodge_t > 0 ? 2.4f : clampf(gl + 0.5f, 1.2f, 3.2f));
    if (!open_water(me, me->h, 1.6f + me->speed * 0.3f)) throttle = minf(throttle, 0.6f);
    out->dx = gx * throttle;
    out->dz = gz * throttle;
    // swing the aim toward the planned shot like a hand on the pointer
    float tx = b->shot_x + b->err_x, tz = b->shot_z + b->err_z;
    float k = 1 - expf(-DT * (5.0f + 8.0f * (1 - b->k->react)));
    b->ax += (tx - b->ax) * k;
    b->az += (tz - b->az) * k;
    out->ax = b->ax;
    out->az = b->az;
    if (g_live) b->fire_wait -= DT, b->grace -= DT;
    if (b->have_shot && b->target >= 0 && b->fire_wait <= 0 && b->grace <= 0 && me->fire_cd <= 0) {
        float mx, mz;
        boat_muzzle(me, &mx, &mz);
        float want = atan2f(b->ax - mx, b->az - mz);
        bool aligned = fabsf(wrap_pi(want - me->turret)) < 0.12f;
        // never shoot point blank into a wall
        bool safe = clear_path(mx, mz, mx + sinf(me->turret) * 3.2f, mz + cosf(me->turret) * 3.2f);
        float fp = b->k->fire_p * (b->style == ST_BRAWLER ? 1.6f : b->style == ST_SNIPER ? 0.98f : b->style == ST_HUNTER ? 1.2f : 1.1f) * (b->kind == BK_HUNTER ? 0.5f : 1.0f);
        if (aligned && safe && br(b, 0, 1) < fp * 0.25f) {
            out->fire = true;
            b->fire_wait = b->k->react * br(b, 0.5f, 1.2f);
        }
    }
    // a mine for anyone tailing close behind, and tricksters seed the water as they go. only under way: it arms where it drops
    if (g_live && b->kind == BK_SKIFF) b->mine_t -= DT;
    if (b->target >= 0 && me->mine_cd <= 0 && me->speed > 2.6f) {
        Boat* t = &g_boat[b->target];
        float rx = t->x - me->x, rz = t->z - me->z, dd = sqrtf(rx * rx + rz * rz);
        bool behind = rx * sinf(me->h) + rz * cosf(me->h) < -0.3f * dd;
        out->mine = behind && dd < 6 && br(b, 0, 1) < b->k->mine_p * DT * 8;
        if (b->style == ST_TRICKSTER && b->kind == BK_SKIFF && b->mine_t <= 0 && dd < 11) {
            out->mine = true;
            b->mine_t = br(b, 3.5f, 6.0f) / (0.7f + b->k->mine_p);
        }
    }
}

// a crew's skill lies anywhere between two of the skippers'
static Skill blend(float grade) {
    int k = clampi((int)grade, 0, 1);
    const Skill *a = &SKILLS[k], *b = a + 1;
    float t = saturate(grade - k);
#define MIX(f) lerpf(a->f, b->f, t)
    return (Skill){MIX(react), MIX(think_lo), MIX(think_hi), MIX(aim_err), MIX(lead), MIX(fire_p), MIX(bank_p), MIX(dodge), MIX(mine_p), MIX(keep)};
#undef MIX
}

// crew: 0 green, 1 regular, 2 veteran
void ai_init_kind(int i, int kind, float crew, float px, float pz, u32 seed) {
    static const float SK[BK_COUNT] = {1, 0, 0, 1, 1, 0, 1};
    static const int STY[BK_COUNT] = {ST_HUNTER, ST_SNIPER, ST_SNIPER, ST_HUNTER, ST_SNIPER, ST_TRICKSTER, ST_BRAWLER};
    ai_init(i, 0, STY[kind], seed);
    Brain* b = &s_br[i];
    s_crew[i] = blend(maxf(SK[kind] + crew - 1, 0));
    b->k = &s_crew[i];
    b->spread = 1 / (0.6f + 0.4f * crew);
    b->kind = kind;
    b->sx = g_boat[i].x;
    b->sz = g_boat[i].z;
    b->px = px;
    b->pz = pz;
    b->mine_t = br(b, 1.0f, 3.0f);
    // a moment to look around before anyone opens up
    b->grace = br(b, 2.6f, 4.2f);
}

// fixed guns and slow craft get their own simple habits; skippers use the full brain
void enemy_update(int i, AiOut* out) {
    Brain* b = &s_br[i];
    Boat* me = &g_boat[i];
    if (b->kind == BK_HUNTER || b->kind == BK_IRONCLAD || b->kind == BK_SCOUT) {
        ai_update(i, out);
        if (b->kind == BK_SCOUT && me->alive && b->target >= 0) {
            // scouts seed the water behind them
            b->mine_t -= DT;
            if (b->mine_t <= 0 && me->mine_cd <= 0) {
                out->mine = true;
                b->mine_t = br(b, 2.2f, 3.4f);
            }
        }
        return;
    }
    memset(out, 0, sizeof *out);
    out->ax = b->ax;
    out->az = b->az;
    if (!me->alive) return;
    b->think -= DT;
    bool thought = b->think <= 0;
    if (thought) {
        b->target = pick_target(i);
        b->think = br(b, 0.35f, 0.7f);
        if (b->target >= 0) {
            Boat* t = &g_boat[b->target];
            float mx, mz;
            boat_muzzle(me, &mx, &mz);
            float dist = sqrtf((t->x - mx) * (t->x - mx) + (t->z - mz) * (t->z - mz));
            // moored guns aim where you are, not where you're going; dinghies lead a little
            float lead = b->kind == BK_MORTAR ? 1.9f * 0.6f : b->kind == BK_GUNBUOY ? 0.0f : dist / BALL_SPEED * 0.35f;
            float e = b->spread * (b->kind == BK_MORTAR ? 1.1f : (b->kind == BK_GUNBUOY ? 0.22f : 0.3f) * dist);
            b->shot_x = t->x + t->vx * lead + br(b, -e, e);
            b->shot_z = t->z + t->vz * lead + br(b, -e, e);
            b->have_shot = b->kind == BK_MORTAR ? dist < 20 : clear_path(mx, mz, b->shot_x, b->shot_z);
        }
    }
    if (b->kind == BK_DINGHY) {
        // a slow beat between its mooring and the turn point
        b->wx = b->leg ? b->px : b->sx;
        b->wz = b->leg ? b->pz : b->sz;
        if (thought) find_way(b, me);
        if ((b->wx - me->x) * (b->wx - me->x) + (b->wz - me->z) * (b->wz - me->z) < 2) b->leg ^= 1;
        float dx = b->via_x - me->x, dz = b->via_z - me->z, d = sqrtf(dx * dx + dz * dz);
        steer_clear(b, me, &dx, &dz, clampf(d + 0.5f, 1.2f, 3.2f));
        float l = sqrtf(dx * dx + dz * dz) + 1e-4f;
        out->dx = dx / l * 0.8f;
        out->dz = dz / l * 0.8f;
    } else if (b->kind == BK_MORTAR) {
        float dx = b->sx - me->x, dz = b->sz - me->z;
        out->dx = clampf(dx * 0.3f, -0.5f, 0.5f);
        out->dz = clampf(dz * 0.3f, -0.5f, 0.5f);
    }
    float k = 1 - expf(-DT * 3.5f);
    b->ax += (b->shot_x - b->ax) * k;
    b->az += (b->shot_z - b->az) * k;
    out->ax = b->ax;
    out->az = b->az;
    if (g_live) b->fire_wait -= DT, b->grace -= DT;
    if (b->have_shot && b->target >= 0 && me->fire_cd <= 0 && b->fire_wait <= 0 && b->grace <= 0) {
        float mx, mz;
        boat_muzzle(me, &mx, &mz);
        bool aligned = b->kind == BK_MORTAR || fabsf(wrap_pi(atan2f(b->ax - mx, b->az - mz) - me->turret)) < 0.1f;
        if (aligned) {
            out->fire = true;
            b->fire_wait = b->kind == BK_GUNBUOY ? br(b, 0.8f, 1.8f) : br(b, 0.3f, 0.9f);
        }
    }
}
