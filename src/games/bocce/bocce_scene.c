// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// beach bocce scene: the cameras, the players walking up and setting, and the people under the
// umbrellas who lean in, gasp and applaud
#include "bocce.h"

#include "../../core/audio.h"
#include "../../core/crowd.h"
#include "../../core/test.h"
#include "../../core/world.h"

View g_vaim;

#define NSPEC 7

typedef struct {
    const Peb* peb;
    V3 at;
    float yaw, base_yaw;
    bool sit;
    PebPose pose;
    float lean, react_t, delay;
    int react;
} Spec;

static Spec s_spec[NSPEC];
static int s_nspec;
static float s_lean_goal;
static V3 s_cam_eye, s_cam_tgt;
static float s_cam_fov;
static bool s_cam_init;
static int s_peb_shadow[MAX_PLAYERS], s_spec_shadow[NSPEC];

// ---------------------------------------------------------------- views

void view_make(View* v, V3 eye, V3 target, float fovy) {
    v->eye = eye;
    v->target = target;
    v->fovy = fovy;
    v->fwd = v3_norm(v3_sub(target, eye));
    v->right = v3_norm(v3_cross(v->fwd, v3(0, 1, 0)));
    v->up = v3_cross(v->right, v->fwd);
    v->f = 1.0f / tanf(fovy * PI_F / 360.0f);
    v->aspect = UI_W / UI_H;
}

bool view_project(const View* v, V3 p, float* ux, float* uy) {
    V3 d = v3_sub(p, v->eye);
    float z = v3_dot(d, v->fwd);
    if (z < 0.05f) return false;
    *ux = (0.5f + 0.5f * v->f / v->aspect * v3_dot(d, v->right) / z) * UI_W;
    *uy = (0.5f - 0.5f * v->f * v3_dot(d, v->up) / z) * UI_H;
    return true;
}

V3 view_ray(const View* v, float ux, float uy) {
    float nx = ux / UI_W * 2 - 1, ny = 1 - uy / UI_H * 2;
    return v3_norm(v3_add(v->fwd, v3_add(v3_scale(v->right, nx * v->aspect / v->f), v3_scale(v->up, ny / v->f))));
}

// pointer -> a point on the court's sand (court-local)
bool pick_court(const View* v, float ux, float uy, V3* out) {
    V3 o = wc(v->eye), d = wc_dir(view_ray(v, ux, uy));
    if (d.y > -0.01f) return false;
    float t = -o.y / d.y;
    for (int k = 0; k < 3; k++) {
        V3 p = v3_add(o, v3_scale(d, t));
        t = (court_h(p.x, p.z) - o.y) / d.y;
    }
    *out = v3_add(o, v3_scale(d, t));
    return true;
}

static V3 head_centre(void) {
    const Ball* j = &g_ph.ball[0];
    if (j->live && !G.jack_turn) return v3(j->p.x, 0, j->p.z);
    return v3(0, 0, 9.0f);
}

// view 0 looks down the court over the thrower's left shoulder; view 1 stands high behind the
// head on the line of the throw, where a pixel of pointer is a centimetre of sand
void aim_view_of(const Player* P, int view, View* v) {
    V3 h = head_centre();
    V3 spot = thrower_spot(P->aim.x);
    if (view == 1) {
        float bx = h.x * 0.85f + spot.x * 0.15f;
        // nearer balls stay clear of the score chips, and so does the ring: the wetter the sand, the shorter it is laid
        float d = maxf(G.ladder ? ladder_depth() : 0, lerpf(0.9f, 1.7f, smoothstep(0.4f, 1.2f, -h.x)));
        view_make(v, cw(v3(bx + 0.25f, 3.3f, h.z - 5.0f - 0.5f * d)), cw(v3(h.x, -0.05f, h.z + 0.6f - 0.8f * d)), 36);
        return;
    }
    // close enough behind the line that the thrower's own head stays out of the picture
    float tz = clampf(h.z, 6.0f, 12.5f);
    view_make(v, cw(v3(spot.x + 0.6f, 2.45f, -1.75f)), cw(v3(spot.x * 0.25f + h.x * 0.4f, -0.1f, tz * 0.8f + 1.0f)), 41);
}

// ---------------------------------------------------------------- people

void peb_mtx(int i, Mtx w) {
    const Player* P = &G.pl[i];
    float y = ground_y_local(P->at.x, P->at.z);
    mtx_trs(w, cw(v3(P->at.x, y, P->at.z)), P->yaw + court_yaw(), v3(PEB_SCALE, PEB_SCALE, PEB_SCALE));
}

static void spec_mtx(const Spec* s, Mtx w) {
    float y = ground_y_local(s->at.x, s->at.z);
    float sc = 1.08f;
    mtx_trs(w, cw(v3(s->at.x, y + (s->sit ? 0.01f : 0), s->at.z)), s->yaw + court_yaw(), v3(sc, sc, sc));
}

// the ball sits in the fingers of the right hand, wherever the animation put it this frame
V3 hand_ball(int i) {
    const Player* P = &G.pl[i];
    float s = sinf(P->yaw), c = cosf(P->yaw), y = ground_y_local(P->at.x, P->at.z);
    float hip = peb_hip_height(&G.peb[i]);
    V3 shoulder = v3(P->at.x + s * 0.06f - c * 0.16f, y + (hip + 0.19f) * PEB_SCALE, P->at.z + c * 0.06f + s * 0.16f), hand;
    if (!peb_hand_world(&G.peb[i], cw(v3(P->at.x, y, P->at.z)), 0, &hand)) return v3_sub(shoulder, v3(0, 0.36f, 0));
    V3 h = wc(hand);
    // beyond the wrist along the arm, by the length of the palm and most of the ball
    float reach = (G.jack_turn ? JACK_R : BALL_R) * 0.8f + 0.05f;
    return v3_add(h, v3_scale(v3_norm(v3_sub(h, shoulder)), reach));
}

void scene_init(void) {
    memset(s_spec, 0, sizeof s_spec);
    s_cam_init = false;
    s_lean_goal = 0;
    // onlookers under the umbrellas: a few on towels, the others standing on the sand between them
    static const struct { float x, z, yaw; bool sit; } SPOT[NSPEC] = {
        {3.72f, 5.0f, -1.9f, true},  {3.95f, 5.75f, -1.75f, true}, {3.1f, 6.7f, -1.6f, false}, {4.0f, 9.3f, -1.45f, true},
        {3.02f, 8.5f, -1.5f, false}, {3.75f, 11.3f, -1.3f, true},  {3.1f, 12.9f, -1.2f, false},
    };
    int n = peb_guest_count(), at = (int)(G.set.seed % 4096u);
    s_nspec = n > 0 ? NSPEC : 0;
    for (int i = 0; i < s_nspec; i++) {
        Spec* s = &s_spec[i];
        // nobody watches themselves play, or sits beside their twin
        for (int k = 0; k < n; k++) {
            s->peb = peb_guest(at++ % n);
            bool taken = false;
            for (int j = 0; j < MAX_PLAYERS; j++) taken = taken || ((j < G.n || G.ladder) && !strcmp(s->peb->name, G.peb[j].name));
            for (int j = 0; j < i; j++) taken = taken || !strcmp(s->peb->name, s_spec[j].peb->name);
            if (!taken) break;
        }
        s->at = v3(SPOT[i].x, 0, SPOT[i].z);
        s->yaw = s->base_yaw = SPOT[i].yaw;
        s->sit = SPOT[i].sit;
        pose_reset(&s->pose);
        s->pose.anim = s->sit ? PEB_SIT : PEB_IDLE;
        s->pose.t = i * 1.7f;
        s->react = -1;
    }
}

void scene_free(void) { s_nspec = 0; }

void scene_lean(float k) { s_lean_goal = maxf(s_lean_goal, k); }

void scene_react(int kind) {
    for (int i = 0; i < s_nspec; i++) {
        Spec* s = &s_spec[i];
        s->react = kind;
        s->delay = 0.06f * ((i * 5) % 7);
        s->react_t = 0;
    }
    world_life_react(kind);
}

static void set_anim(PebPose* q, PebAnim a) {
    if (q->anim != a) {
        q->anim = a;
        q->t = 0;
    }
}

// what the last picture is centred on; alone, the player stands left of the ladder's card
static V3 finish_centre(void) {
    V3 c = v3(0, 0, 0);
    for (int i = 0; i < G.n; i++) c = v3_add(c, G.pl[i].home);
    c = v3_scale(c, 1.0f / (float)(G.n > 0 ? G.n : 1));
    return G.ladder ? v3_add(c, v3(-0.3f, 0, -0.82f)) : c;
}

static void update_player(int i) {
    Player* P = &G.pl[i];
    PebPose* q = &P->pose;
    PebAnim anim = PEB_IDLE;
    PebFace face = FACE_AUTO;
    float lean = 0, speed = 0, squash = 0, charge = -1;
    bool thrower = i == G.turn;
    P->follow = approach(P->follow, 0, 1.8f);
    // a roll is sent off from down by the sand, a lob from the hip
    static const float STOOP[SHOT_COUNT] = {0.46f, 0.05f, 0.3f};
    if (thrower && G.phase == PH_WALK) {
        anim = PEB_WALK;
        speed = WALK_SPEED;
    } else if (thrower && G.phase == PH_AIM) {
        // the set: step in over the front knee, ball low; the arm swings back as the throw builds
        float c = P->charging || P->swinging ? P->needle : 0;
        P->set_t += DT;
        anim = PEB_BOWL;
        charge = c;
        lean = (0.3f + 0.7f * c) * STOOP[P->shot] * smoothstep(0.0f, 0.4f, P->set_t);
        squash = -0.03f * c;
        face = c > 0.15f ? FACE_DETERMINED : FACE_AUTO;
    } else if (thrower && G.phase == PH_ROLL && P->follow > 0.3f) {
        // the release: the arm swings through low after the ball and holds the follow-through
        anim = PEB_BOWL;
        charge = -saturate(P->follow * 1.3f);
        lean = STOOP[P->shot] * saturate(P->follow * 1.2f);
        face = FACE_DETERMINED;
    } else if (P->mood_t > 0) {
        anim = P->mood_anim;
        face = P->mood_face;

    } else if (G.phase == PH_ROLL || G.phase == PH_LOOK) {
        // everyone watching a ball run leans toward it
        lean = 0.06f;
    }
    P->mood_t -= DT;
    // off the line, the thrower strolls back to the others
    if (!thrower || (G.phase != PH_WALK && G.phase != PH_AIM && P->follow < 0.05f)) {
        float d = v3_dist_xz(P->at, P->home);
        if (d > 0.03f) {
            V3 step = v3_scale(v3_norm(v3_sub(P->home, P->at)), minf(d, WALK_SPEED * DT));
            P->at = v3_add(P->at, step);
            P->yaw = approach_angle(P->yaw, atan2f(step.x, step.z), 8.0f);
            anim = PEB_WALK;
            speed = WALK_SPEED;
        } else if ((anim == PEB_IDLE || anim == PEB_WALK) && G.phase != PH_FINISH) {
            // waiting: face the head of the court
            V3 h = head_centre();
            if (G.phase == PH_ROLL && G.thrown > 0 && g_ph.ball[G.thrown].live) h = g_ph.ball[G.thrown].p;
            P->yaw = approach_angle(P->yaw, atan2f(h.x - P->at.x, h.z - P->at.z), 2.5f);
        }
    }
    if (G.phase == PH_FINISH) {
        // everyone turns to the camera for the final picture
        V3 c = finish_centre();
        V3 e = v3(c.x + 3.0f, 0, c.z - 0.9f);
        if (anim != PEB_WALK) P->yaw = approach_angle(P->yaw, atan2f(e.x - P->at.x, e.z - P->at.z), 4.0f);
    }
    // soft steps in the sand for anyone walking
    if (anim == PEB_WALK) {
        float ph = q->t * 2.1f;
        if ((int)ph != (int)(ph - DT * 2.1f)) sfx_footstep(SURF_SAND, thrower ? 0.45f : 0.3f, pan_x(P->at));
    }
    set_anim(q, anim);
    q->t += DT;
    // the gait plants a foot for 0.58 of its cycle: this keeps it from sliding
    q->speed = speed * 0.58f / PEB_SCALE;
    q->charge = charge;
    q->lean = approach(q->lean, lean, 9.0f);
    q->squash = approach(q->squash, squash, 9.0f);
    q->face = face;
    q->look_y = thrower && G.phase == PH_AIM ? -0.2f : 0;
}

static void update_spec(int i) {
    Spec* s = &s_spec[i];
    PebPose* q = &s->pose;
    PebAnim anim = s->sit ? PEB_SIT : PEB_IDLE;
    PebFace face = FACE_AUTO;
    s->react_t += DT;
    float rt = s->react_t - s->delay;
    float lean = s_lean_goal * (s->sit ? 0.12f : 0.2f);
    if (s->react >= 0 && rt > 0) {
        if (s->react == LIFE_APPLAUSE || s->react == LIFE_CHEER) {
            if (rt < 1.5f) {
                anim = s->sit && s->react == LIFE_APPLAUSE ? PEB_SIT : PEB_CHEER;
                face = FACE_HAPPY;
            }
        } else if (s->react == LIFE_GASP) {
            if (rt < 1.1f) {
                face = FACE_SURPRISED;
                lean = -0.08f;
            }
        }
        if (rt > 1.6f) s->react = -1;
    }
    // they follow the ball with their eyes and a turn of the body
    V3 h = head_centre();
    if (G.phase == PH_ROLL && G.thrown >= 0 && g_ph.ball[G.thrown].live) h = g_ph.ball[G.thrown].p;
    float want = atan2f(h.x - s->at.x, h.z - s->at.z);
    float d = wrap_pi(want - s->base_yaw);
    s->yaw = approach_angle(s->yaw, s->base_yaw + clampf(d, -0.7f, 0.7f), 1.5f);
    q->look_x = clampf((d - clampf(d, -0.7f, 0.7f)) * 1.2f, -1, 1);
    set_anim(q, anim);
    q->t += DT;
    q->lean = approach(q->lean, lean, 4.0f);
    q->face = face;
}

void scene_update(void) {
    for (int i = 0; i < G.n; i++) update_player(i);
    for (int i = 0; i < s_nspec; i++) update_spec(i);
    s_lean_goal = approach(s_lean_goal, 0, 1.5f);
}

// ---------------------------------------------------------------- drawing

void scene_draw_casters(void) {
    for (int i = 0; i < MAX_PLAYERS; i++) s_peb_shadow[i] = -1;
    for (int i = 0; i < NSPEC; i++) s_spec_shadow[i] = -1;
    // a silhouette needs no faces or fingers: the medium build casts the same outline
    for (int i = 0; i < G.n; i++) {
        Mtx w;
        peb_mtx(i, w);
        float y = ground_y_local(G.pl[i].at.x, G.pl[i].at.z);
        s_peb_shadow[i] = gfx_shadow_begin(cw(v3(G.pl[i].at.x, y + 0.62f, G.pl[i].at.z)), 0.8f);
        if (s_peb_shadow[i] < 0) break;
        peb_draw_lod(&G.peb[i], &G.pl[i].pose, w, 1);
        gfx_shadow_end();
    }
    // the onlookers nearest the action get real shadows too while slots remain
    for (int i = 0; i < s_nspec && i < 3; i++) {
        const Spec* s = &s_spec[(i * 3 + 1) % s_nspec];
        Mtx w;
        spec_mtx(s, w);
        float y = ground_y_local(s->at.x, s->at.z);
        int k = (i * 3 + 1) % s_nspec;
        s_spec_shadow[k] = gfx_shadow_begin(cw(v3(s->at.x, y + (s->sit ? 0.35f : 0.58f), s->at.z)), s->sit ? 0.62f : 0.75f);
        if (s_spec_shadow[k] < 0) break;
        peb_draw_lod(s->peb, &s->pose, w, 2);
        gfx_shadow_end();
    }
}

void scene_draw_people(void) {
    for (int i = 0; i < G.n; i++) {
        Mtx w;
        peb_mtx(i, w);
        peb_draw(&G.peb[i], &G.pl[i].pose, w);
        float gy = court_base_y() + ground_y_local(G.pl[i].at.x, G.pl[i].at.z);
        if (s_peb_shadow[i] >= 0) gfx_shadow_cast(s_peb_shadow[i], gy + 0.002f, 0.5f);
        else gfx_shadow_blob(cw(v3(G.pl[i].at.x, gy - court_base_y(), G.pl[i].at.z)), 0.36f, 0.45f);
    }
    for (int i = 0; i < s_nspec; i++) {
        const Spec* s = &s_spec[i];
        Mtx w;
        spec_mtx(s, w);
        // onlookers are never the subject: medium detail at most
        V3 wp = v3(w[0][3], w[1][3], w[2][3]);
        int lod = peb_lod_for(wp);
        peb_draw_lod(s->peb, &s->pose, w, lod < 1 ? 1 : lod);
        float gy = court_base_y() + ground_y_local(s->at.x, s->at.z);
        if (s_spec_shadow[i] >= 0) gfx_shadow_cast(s_spec_shadow[i], gy + 0.002f, 0.45f);
        else gfx_shadow_blob(cw(v3(s->at.x, gy - court_base_y(), s->at.z)), 0.4f, 0.4f);
    }
}

// ---------------------------------------------------------------- camera

static void follow_shot(V3* eye, V3* tgt, float* fov, float* rate) {
    const Ball* b = &g_ph.ball[G.thrown];
    const Ball* j = &g_ph.ball[0];
    float sp = sqrtf(b->v.x * b->v.x + b->v.z * b->v.z);
    V3 focus = b->p;
    // a ball in the air: frame where it will come down, not where it is
    if (b->state == BS_FLY) {
        V3 land = shot_first_bounce(b->p, b->v);
        focus = v3_lerp(v3(b->p.x, 0, b->p.z), land, 0.7f);
        sp = minf(sp, 2.5f);
    }
    // pulls in as the ball slows
    float k = G.phase == PH_LOOK ? 0 : smoothstep(0.3f, 5.0f, sp), near = 0;
    if (!G.jack_turn && j->live) {
        // between the ball and the jack, far enough back that whichever is nearer clears the score chips
        float dj = v3_dist_xz(b->p, j->p), w = 1 - smoothstep(0.7f, 2.6f, dj);
        focus = v3_lerp(focus, v3_lerp(b->p, j->p, 0.5f), w);
        focus.y = 0;
        near = 0.5f * dj * w;
    }
    float back = lerpf(1.3f, 2.3f, k) + near, up = lerpf(0.68f, 1.15f, k) + 0.45f * near;
    *eye = cw(v3(focus.x * 0.8f + 0.15f, up + ground_y_local(focus.x, focus.z - back), focus.z - back));
    *tgt = cw(v3(focus.x, 0.03f, focus.z + lerpf(0.3f, 1.2f, k)));
    *fov = lerpf(36, 44, k);
    *rate = G.ff ? 30 : 5.0f;
}

void scene_camera(void) {
    V3 eye = g_vaim.eye, tgt = g_vaim.target;
    float fov = g_vaim.fovy, rate = 3.5f;
    const Ball* j = &g_ph.ball[0];
    V3 hc = head_centre();
    switch (G.phase) {
        case PH_INTRO: {
            // a slow crane down the court from the backstop toward the sea and the low sun
            float u = ease_in_out(saturate(G.pt / INTRO_TIME));
            eye = v3_lerp(cw(v3(1.9f, 1.3f, 16.2f)), cw(v3(-1.2f, 2.4f, 6.0f)), u);
            tgt = v3_lerp(cw(v3(-0.4f, 0.2f, 7.0f)), cw(v3(1.0f, 0.4f, 0.5f)), u);
            fov = 48;
            rate = 60;
            break;
        }
        case PH_BRIEF: {
            // the jack and what is laid round it sit below the stage's card
            // with nothing laid short of the jack it keeps inside the ropes, where no onlooker's head fills a corner
            eye = cw(v3(hc.x + (ladder_depth() > 0 ? 1.9f : minf(1.9f, 2.1f - hc.x)), 2.4f, hc.z - 3.1f));
            float back = ladder_reach();
            tgt = cw(v3(hc.x - 0.2f, 0, hc.z + 0.05f + (back > 0 ? 0.25f + 0.9f * back : 0)));
            fov = 40;
            rate = 2.5f;
            break;
        }
        case PH_WALK: {
            // the walk to the line, from behind it, the court opening up beyond
            V3 spot = thrower_spot(hc.x);
            eye = cw(v3(spot.x + 0.35f, 1.45f, -2.75f));
            tgt = cw(v3(spot.x * 0.7f + hc.x * 0.15f, 0.55f, 2.6f));
            fov = 44;
            rate = 4.0f;
            break;
        }
        case PH_AIM:
            // a quick glide into the aim view; aiming waits for it
            eye = g_vaim.eye;
            tgt = g_vaim.target;
            fov = g_vaim.fovy;
            rate = 14.0f;
            break;
        case PH_ROLL:
            if (G.pt < RELEASE_SHOT) {
                // the release from behind the throwing arm: the long low step and the ball leaving the hand
                const Player* P = cur();
                eye = cw(v3(P->at.x - 0.8f, 1.05f, P->at.z - 1.65f));
                tgt = cw(v3(P->at.x * 0.6f - 0.35f, 0.42f, P->at.z + 3.5f));
                fov = 46;
                rate = 60;
                break;
            }
            // fall through
        case PH_LOOK:
            if (G.thrown >= 0 && g_ph.ball[G.thrown].live && !(G.phase == PH_LOOK && G.look_head)) {
                follow_shot(&eye, &tgt, &fov, &rate);
            } else {
                eye = cw(v3(hc.x * 0.7f + 0.3f, 1.3f, hc.z - 2.3f));
                tgt = cw(v3(hc.x, 0, hc.z + 0.1f));
                fov = 38;
            }
            break;
        case PH_MEASURE: {
            // down at the jack and both balls, as close as leaves room for their numbers
            V3 c = j->p;
            int n = 1;
            for (int k = 0; k < 2; k++) {
                int i = k ? G.tape_b : G.tape_a;
                if (i > 0) c = v3_add(c, g_ph.ball[i].p), n++;
            }
            c = v3_scale(c, 1.0f / (float)n);
            float r = v3_dist_xz(c, j->p);
            for (int k = 0; k < 2; k++) {
                int i = k ? G.tape_b : G.tape_a;
                if (i > 0) r = maxf(r, v3_dist_xz(c, g_ph.ball[i].p));
            }
            float d = maxf(2.9f * (r + 0.1f), 0.95f);
            eye = cw(v3(c.x + 0.3f * d, 0.72f * d + court_h(c.x, c.z), c.z - 0.66f * d));
            // high enough in the picture for the nearer ball to clear the score chips
            tgt = cw(v3(c.x, 0.02f, c.z - 0.1f * d));
            fov = 40;
            rate = 5.0f;
            break;
        }
        case PH_TALLY: {
            float u = ease_out_cubic(saturate(G.pt / 1.6f));
            eye = cw(v3(hc.x + lerpf(0.4f, 1.1f, u), lerpf(1.5f, 2.3f, u), hc.z - lerpf(1.8f, 2.6f, u)));
            tgt = cw(v3(hc.x, 0, hc.z + 0.2f));
            fov = 40;
            rate = 2.5f;
            break;
        }
        case PH_STAGE: {
            // the jack and the last ball sit between the banner and the score chips
            V3 c = hc;
            if (G.thrown > 0 && g_ph.ball[G.thrown].live) {
                V3 d = v3_sub(v3(g_ph.ball[G.thrown].p.x, 0, g_ph.ball[G.thrown].p.z), hc);
                c = v3_add(hc, v3_scale(d, 0.5f * minf(1, 1.0f / maxf(v3_len(d), 0.01f))));
            }
            eye = cw(v3(c.x + 1.05f, 1.75f, c.z - 2.3f));
            tgt = cw(v3(c.x - 0.33f, 0, c.z + 0.75f));
            fov = 40;
            rate = 2.0f;
            break;
        }
        case PH_FINISH: {
            // the group picture by their homes, from the land side with the court and the sea behind
            V3 p = finish_centre();
            float spread = G.n > 2 ? 3.2f : 2.6f;
            // the wider stand is beyond the umbrellas: cut to it, a swing there goes through the canvas
            if (G.n > 2 && G.pt <= DT * 1.5f) s_cam_init = false;
            eye = cw(v3(p.x + spread, 1.3f, p.z - 0.9f));
            tgt = cw(v3(p.x - 0.1f, 0.6f, p.z + 0.1f));
            fov = 42;
            rate = 2.0f;
            break;
        }
        default: break;
    }
    if (!s_cam_init) {
        s_cam_eye = eye;
        s_cam_tgt = tgt;
        s_cam_fov = fov;
        s_cam_init = true;
    }
    s_cam_eye = v3_lerp(s_cam_eye, eye, 1 - expf(-rate * DT));
    s_cam_tgt = v3_lerp(s_cam_tgt, tgt, 1 - expf(-rate * DT));
    s_cam_fov = approach(s_cam_fov, fov, rate);
    if (G.phase == PH_AIM && G.pt > AIM_SETTLE) {
        // aiming reads the pointer through this exact view, so the camera holds it
        s_cam_eye = g_vaim.eye;
        s_cam_tgt = g_vaim.target;
        s_cam_fov = g_vaim.fovy;
    }
    float sh = G.shake * 0.03f * gfx_sway();
    V3 e = v3_add(s_cam_eye, v3(sinf(G.time * 71) * sh, cosf(G.time * 63) * sh, 0));
    Camera c = {e, s_cam_tgt, {0, 1, 0}, s_cam_fov, 0.08f, 420.0f};
    gfx_camera(&c);
}

// the camera's current shot snaps to the aim view (after a skip or a view toggle)
void scene_camera_snap(void) { s_cam_init = false; }
