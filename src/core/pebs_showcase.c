// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// `mode=pebs`: a paged showcase of the character system for screenshots.
// `mode=pebs stress=1`: fifty pebs milling about with automatic lods, for budgets
#include "pebs_internal.h"
#include "crowd.h"
#include "mii_import.h"
#include "app.h"
#include "draw2d.h"
#include "test.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>

static Mesh *s_floor, *s_water;
static int s_page, s_arg;
static float s_pt;
static bool s_stress;

static const char* ANIM_NAMES[PEB_ANIM_COUNT] = {"idle", "walk", "run", "jump", "fall", "throw", "cheer", "sad",
                                                 "dizzy", "sit", "glide", "wave", "push", "swim", "celebrate", "bowl"};
static const char* FACE_NAMES[FACE_COUNT] = {"auto", "happy", "grin", "surprised", "sad", "determined", "dizzy",
                                             "sleepy", "wink", "shout"};

static void golden_light(void);
static bool s_golden;
static void stage_light(void) {
    if (s_golden) { golden_light(); return; }
    gfx_sun(v3(-0.45f, -0.75f, -0.5f), rgb(255, 250, 240), rgb(112, 116, 128));
    gfx_toon_ramp(rgb(150, 158, 182), rgb(255, 252, 246), 0.42f);
    gfx_fog_off();
}

static void golden_light(void) {
    gfx_sun(v3(-0.85f, -0.32f, -0.42f), rgb(255, 200, 138), rgb(118, 100, 112));
    gfx_toon_ramp(rgb(168, 138, 150), rgb(255, 238, 214), 0.42f);
    gfx_fog_off();
}

static void backdrop(void) {
    d2_begin();
    d2_rect_grad(0, 0, UI_W, UI_H, rgb(198, 214, 230), rgb(238, 241, 245));
}

static void floor_at(float y) {
    if (!s_floor) {
        mb_begin(0);
        Mtx m;
        mtx_trs(m, v3(0, 0, 0), 0, v3(80, 1, 80));
        mb_plane(m, 8, 8, rgb(226, 230, 236));
        s_floor = mb_end(0);
        mb_begin(0);
        mtx_trs(m, v3(0, 0, 0), 0, v3(80, 1, 80));
        mb_plane(m, 8, 8, rgb(120, 186, 214));
        s_water = mb_end(0);
    }
    Mtx m;
    mtx_trs(m, v3(0, y, 0), 0, v3(1, 1, 1));
    gfx_draw_soft(s_floor, m, WHITE);
}

static void water(void) {
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0, v3(1, 1, 1));
    gfx_blend(BLEND_ALPHA);
    gfx_depth(true, false);
    gfx_draw_soft(s_water, m, rgba(255, 255, 255, 200));
    gfx_depth(true, true);
    gfx_blend(BLEND_OFF);
}

static void caption(const char* s) {
    d2_begin();
    text_font(FONT_UI);
    d2_rect(0, UI_H - 32, UI_W, 32, rgba(24, 28, 38, 170));
    d2_rect(0, UI_H - 32, 6, 32, hexc(0x29B6EC));
    text_draw(s, 18, UI_H - 16, 17, ALIGN_LEFT, rgb(242, 244, 248), NO_OUTLINE);
}

static void label(V3 p, const char* s) {
    float ux, uy;
    if (gfx_project(p, &ux, &uy)) {
        d2_begin();
        text_font(FONT_UI);
        text_draw(s, ux, uy, 15, ALIGN_CENTER, rgb(52, 58, 72), NO_OUTLINE);
    }
}

static void place(const Peb* p, const PebPose* pose, float x, float z, float yaw, int lod) {
    Mtx m;
    mtx_trs(m, v3(x, 0, z), yaw, v3(1, 1, 1));
    gfx_shadow_blob(v3(x, 0.0f, z), 0.24f, 0.4f);
    peb_draw_lod(p, pose, m, lod);
}

static void mid_camera(float width) {
    float d = width * 0.5f / tanf(0.5f * 30 * PI_F / 180.0f) / 1.6f + 0.6f;
    Camera c = {{0, 0.95f, d}, {0, 0.58f, 0}, {0, 1, 0}, 30, 0.1f, 80};
    gfx_camera(&c);
}

// ------------------------------------------------------------------ portrait grids

typedef void (*Variant)(Peb* p, PebFace* face, int i, char* name);

static void grid(int n, int cols, Variant v, float t, const char* title) {
    backdrop();
    int rows = (n + cols - 1) / cols;
    float gap = 10, top = 10;
    float w = (UI_W - gap * (cols + 1)) / cols, h = (UI_H - 40 - top - gap * (rows - 1)) / rows;
    for (int i = 0; i < n; i++) {
        Peb p;
        PebFace face = FACE_AUTO;
        char name[32] = "";
        v(&p, &face, i, name);
        float x = gap + (i % cols) * (w + gap), y = top + (i / cols) * (h + gap);
        d2_begin();
        d2_shadow(x, y + 2, w, h, 6, 6, rgba(0, 20, 50, 34));
        d2_rrect_grad(x, y, w, h, 6, rgb(252, 252, 253), rgb(226, 231, 238));
        peb_portrait(&p, face, x, y, w, h - 20, t + i * 0.37f);
        text_font(FONT_UI);
        text_draw(name, x + w * 0.5f, y + h - 11, 15, ALIGN_CENTER, rgb(52, 58, 72), NO_OUTLINE);
    }
    caption(title);
}

static Peb base_peb(void) {
    Peb p = *peb_sample(5);   // a calm, neutral look
    p.extra = 0;
    p.hat = 0;
    return p;
}

static void v_cast(Peb* p, PebFace* f, int i, char* name) {
    *p = *peb_sample(s_arg * 8 + i);
    snprintf(name, 32, "%s", p->name);
}
static void v_faces(Peb* p, PebFace* f, int i, char* name) {
    static const int who[3] = {5, 0, 12};
    *p = *peb_sample(who[s_arg]);
    *f = (PebFace)i;
    snprintf(name, 32, "%s", FACE_NAMES[i]);
}
static void v_eyes(Peb* p, PebFace* f, int i, char* name) {
    static const char* n[8] = {"classic", "dot", "round", "almond", "hooded", "lashes", "bright *", "star *"};
    *p = base_peb();
    p->eyes = i;
    snprintf(name, 32, "%s", n[i]);
}
static void v_brows_mouths(Peb* p, PebFace* f, int i, char* name) {
    static const char* bn[5] = {"natural", "strong", "soft", "angled", "bushy"};
    static const char* mn[6] = {"smile", "open", "smirk", "neutral", "grin", "dazzle *"};
    *p = base_peb();
    if (i < 5) { p->brows = i; snprintf(name, 32, "brows: %s", bn[i]); }
    else { p->mouth = i - 5; snprintf(name, 32, "mouth: %s", mn[i - 5]); }
}
static void v_extras(Peb* p, PebFace* f, int i, char* name) {
    static const u8 ex[10] = {0, PEB_EXTRA_GLASSES, PEB_EXTRA_BLUSH, PEB_EXTRA_FRECKLES, PEB_EXTRA_MUSTACHE,
                              PEB_EXTRA_BEARD | PEB_EXTRA_MUSTACHE, PEB_EXTRA_STUBBLE, PEB_EXTRA_LINES,
                              PEB_EXTRA_LINES | PEB_EXTRA_GLASSES | PEB_EXTRA_MUSTACHE, PEB_EXTRA_BEARD};
    static const char* n[10] = {"none", "glasses", "blush", "freckles", "mustache", "full beard", "stubble",
                                "age lines", "lines+glasses", "beard"};
    *p = *peb_sample(i < 4 ? 26 : 13);
    p->hat = 0;
    p->extra = ex[i];
    if (i == 8) { p->hair_color = 7; p->hair = 0; }
    snprintf(name, 32, "%s", n[i]);
}
// the grown-up set added in v2
static void v_new(Peb* p, PebFace* f, int i, char* name) {
    *p = base_peb();
    if (s_arg == 0) { p->eyes = 8 + i; snprintf(name, 32, "eyes %d", 9 + i); }
    else if (i < 7) { p->brows = 5 + i; snprintf(name, 32, "brows %d", 6 + i); }
    else { p->mouth = 6 + (i - 7) % 6; snprintf(name, 32, "mouth %d", 7 + (i - 7) % 6); }
}
static void v_hair(Peb* p, PebFace* f, int i, char* name) {
    static const char* n[10] = {"none", "short", "bob", "ponytail", "side part", "long", "bun", "curls *", "spiky *", "mohawk *"};
    *p = base_peb();
    p->hair = i;
    p->hair_color = (i * 3) % 8;
    snprintf(name, 32, "%s", n[i]);
}
static void v_haircolor(Peb* p, PebFace* f, int i, char* name) {
    static const char* n[10] = {"black", "dark brown", "brown", "auburn", "ginger", "blonde", "grey", "white", "blue", "pink"};
    *p = base_peb();
    p->hair = i % 2 ? 5 : 4;
    p->hair_color = i;
    snprintf(name, 32, "%s", n[i]);
}
static void v_hat(Peb* p, PebFace* f, int i, char* name) {
    static const char* n[10] = {"none", "cap", "beanie", "sun hat", "headband", "bow", "flower crown *",
                                "headphones *", "party hat *", "crown *"};
    *p = base_peb();
    p->hat = i;
    p->hair = (i % 3 == 0) ? 1 : (i % 3 == 1 ? 5 : 3);
    p->outfit = i % 10;
    snprintf(name, 32, "%s", n[i]);
}
static void v_skin(Peb* p, PebFace* f, int i, char* name) {
    *p = base_peb();
    p->skin = i;
    p->hair = 1 + i % 6;
    p->hair_color = i < 4 ? i : 0;
    snprintf(name, 32, "skin %d", i + 1);
}

// ------------------------------------------------------------------ full-body pages

static void page_cast_all(float t) {
    backdrop();
    Camera c = {{0, 2.2f, 8.4f}, {0, 0.62f, -1.4f}, {0, 1, 0}, 33, 0.2f, 60};
    gfx_camera(&c);
    stage_light();
    floor_at(0);
    int n = peb_sample_count();
    PebPose pose;
    pose_reset(&pose);
    pose.t = t;
    for (int i = 0; i < n; i++) {
        int row = i / 12, col = i % 12;
        float x = (col - 5.5f) * 0.56f + (row & 1) * 0.28f;
        float z = -row * 0.85f;
        place(peb_sample(i), &pose, x, z, 0.0f, peb_lod_for(v3(x, 0.5f, z)));
    }
    char buf[64];
    snprintf(buf, sizeof buf, "The sample cast: all %d, standing together", n);
    caption(buf);
}

static void page_cast_row(float t) {
    backdrop();
    mid_camera(6.6f);
    stage_light();
    floor_at(0);
    PebPose pose;
    pose_reset(&pose);
    pose.t = t;
    for (int k = 0; k < 8; k++) {
        int i = s_arg * 8 + k;
        place(peb_sample(i), &pose, (k - 3.5f) * 0.8f, 0, 0.1f * (3.5f - k) / 3.5f, 0);
    }
    for (int k = 0; k < 8; k++) label(v3((k - 3.5f) * 0.8f, -0.08f, 0.2f), peb_sample(s_arg * 8 + k)->name);
    char buf[64];
    snprintf(buf, sizeof buf, "Sample cast %d-%d, full detail", s_arg * 8 + 1, s_arg * 8 + 8);
    caption(buf);
}

static void page_outfits(float t) {
    backdrop();
    mid_camera(7.4f);
    stage_light();
    floor_at(0);
    static const char* bn[3] = {"tee", "polo", "track"};
    for (int k = 0; k < 12; k++) {
        Peb p = base_peb();
        p.outfit = k;
        p.body = k % 3;
        p.hair = 1 + k % 6;
        PebPose pose;
        pose_reset(&pose);
        pose.t = t + k;
        place(&p, &pose, (k - 5.5f) * 0.6f, 0, 0, 0);
    }
    // labels switch to 2d, so they go after every 3d draw
    for (int k = 0; k < 12; k++) label(v3((k - 5.5f) * 0.6f, -0.08f, 0.2f), bn[k % 3]);
    caption("Outfits x bodies (gold and iridescent finishes are unlocks)");
}

static void page_sizes(float t) {
    backdrop();
    mid_camera(6.0f);
    stage_light();
    floor_at(0);
    static const u8 hw[7][2] = {{0, 128}, {255, 128}, {128, 0}, {128, 255}, {0, 0}, {255, 255}, {128, 128}};
    static const char* n[7] = {"short", "tall", "slim", "broad", "small", "big", "average"};
    for (int k = 0; k < 7; k++) {
        Peb p = *peb_sample(k * 5 + 1);
        p.height = hw[k][0];
        p.width = hw[k][1];
        p.hat = 0;
        PebPose pose;
        pose_reset(&pose);
        pose.t = t + k;
        place(&p, &pose, (k - 3) * 0.8f, 0, 0, 0);
    }
    for (int k = 0; k < 7; k++) label(v3((k - 3) * 0.8f, -0.08f, 0.2f), n[k]);
    caption("Height and build sliders");
}

// animations: three pebs per anim, each a little out of phase
static void anim_pose(PebPose* pose, PebAnim a, float t) {
    pose_reset(pose);
    pose->anim = a;
    pose->t = t;
    if (a == PEB_WALK) pose->speed = 1.2f;
    if (a == PEB_RUN) pose->speed = 3.4f;
    if (a == PEB_PUSH) pose->speed = 0.6f;
    if (a == PEB_THROW || a == PEB_BOWL) {
        // wind up for 0.9 s, release, follow through, repeat
        float u = fmodf(t, 1.8f);
        pose->charge = u < 0.9f ? ease_in_out(u / 0.9f) : -(1 - smoothstep(1.2f, 1.75f, u));
        if (u >= 0.9f && pose->charge > -0.02f) pose->charge = -0.02f;
    }
}

static void page_anim(float t) {
    backdrop();
    PebAnim a = (PebAnim)s_arg;
    bool swim = a == PEB_SWIM;
    Camera c = {{0, swim ? 0.7f : 1.0f, 4.2f}, {0, swim ? 0.1f : 0.55f, 0}, {0, 1, 0}, 30, 0.1f, 80};
    if (a == PEB_GLIDE || a == PEB_FALL || a == PEB_JUMP) { c.eye = v3(-1.6f, 1.2f, 3.8f); c.target = v3(0, 0.6f, 0); }
    gfx_camera(&c);
    stage_light();
    if (!swim) floor_at(0);
    for (int k = 0; k < 3; k++) {
        const Peb* p = peb_sample(s_arg * 3 + k + 2);
        PebPose pose;
        anim_pose(&pose, a, t * 0.9f + k * 0.29f);
        float x = (k - 1) * 1.0f;
        float y = 0;
        if (a == PEB_GLIDE) y = 0.6f;
        if (a == PEB_FALL) y = 0.5f + 0.1f * sinf(t * 3 + k);
        if (a == PEB_JUMP) {
            float u = fmodf(pose.t, 1.1f);
            y = u > 0.22f ? 0.42f * sinf(saturate((u - 0.22f) / 0.8f) * PI_F) : 0;
            pose.t = u;
        }
        Mtx m;
        mtx_trs(m, v3(x, y, 0), (a == PEB_WALK || a == PEB_RUN || a == PEB_GLIDE) ? 1.0f : 0.25f, v3(1, 1, 1));
        if (!swim) gfx_shadow_blob(v3(x, 0, 0), 0.24f, 0.4f * (1 - y));
        peb_draw(p, &pose, m);
    }
    if (swim) water();
    char buf[64];
    snprintf(buf, sizeof buf, "Anim: %s", ANIM_NAMES[a]);
    caption(buf);
}

static void page_paint(float t) {
    backdrop();
    mid_camera(4.2f);
    stage_light();
    floor_at(0);
    static const GXColor pc[4] = {{232, 70, 90, 255}, {60, 150, 240, 255}, {250, 200, 50, 255}, {70, 200, 120, 255}};
    for (int k = 0; k < 4; k++) {
        PebPose pose;
        pose_reset(&pose);
        pose.t = t + k;
        pose.paint = pc[k];
        pose.paint.a = (u8)(60 + k * 60);
        place(peb_sample(k + 20), &pose, (k - 1.5f) * 0.9f, 0, 0.2f, 0);
    }
    caption("Paint splats (pose.paint, alpha = how splattered)");
}

static void page_random(float t) {
    backdrop();
    mid_camera(7.2f);
    stage_light();
    floor_at(0);
    for (int k = 0; k < 18; k++) {
        Peb p;
        peb_random(&p, 900 + k * 37 + s_arg * 1000);
        PebPose pose;
        pose_reset(&pose);
        pose.t = t + k;
        float x = (k % 9 - 4) * 0.78f + (k / 9) * 0.39f, z = -(k / 9) * 0.9f;
        place(&p, &pose, x, z, 0, 0);
    }
    caption("peb_random: curated random combos");
}

static void page_hero(float t) {
    backdrop();
    static const int who[6] = {0, 12, 3, 22, 17, 4};
    const Peb* p = peb_sample(who[s_arg % 6]);
    float h = UI_H - 44, w = h * 1.05f;
    peb_portrait(p, s_arg >= 6 ? FACE_HAPPY : FACE_AUTO, UI_W * 0.5f - w * 0.5f, 4, w, h, t);
    char buf[48];
    snprintf(buf, sizeof buf, "Hero close-up: %s", p->name);
    caption(buf);
}

static void page_pair(float t) {
    backdrop();
    static const int who[2][2] = {{26, 38}, {13, 44}};
    float w = UI_W * 0.5f - 18, h = UI_H - 46;
    for (int k = 0; k < 2; k++) {
        const Peb* p = peb_sample(who[s_arg][k]);
        peb_portrait(p, k ? FACE_GRIN : FACE_SURPRISED, 12 + k * (w + 12), 6, w, h, t + k);
    }
    caption("Big expressions are saved for big moments");
}

static void page_grid_wrap(float t);

// fit sheets: one accessory, facial hair or hairstyle on every face shape, front row and
// three-quarter row
static const char* SHAPE_NAMES[PEB_FACES] = {"oval", "round", "long", "square"};
static const char* HAIR_NAMES[PEB_HAIRS] = {"bald", "short", "bob", "ponytail", "side part", "long", "bun", "curls", "spiky", "mohawk",
    "buzz", "crew", "tousled", "long waves", "pixie", "afro", "slicked", "receding", "short curls", "shoulder",
    "locs", "high top", "bowl", "pigtails"};
static const char* HAT_NAMES[PEB_HATS] = {"", "cap", "beanie", "sun hat", "headband", "bow", "flower crown", "headphones", "party hat", "crown"};
static const char* FH_NAMES[PEB_FACIAL_HAIRS] = {"", "moustache", "full beard", "stubble", "goatee", "chin strap", "goatee + shadow", "short beard"};
static void owner_body(const Peb* p, float x, float y, float w, float h, float yaw, float t) {
    gfx_inset_begin(x, y, w, h);
    Camera c = {{0, 0.62f, 3.3f}, {0, 0.5f, 0}, {0, 1, 0}, 26, 0.1f, 30};
    gfx_camera(&c);
    stage_light();
    PebPose pose;
    pose_reset(&pose);
    pose.t = t;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), yaw, v3(1, 1, 1));
    gfx_shadow_blob(v3(0, 0, 0), 0.26f, 0.45f);
    peb_draw_ex(p, &pose, m, PL_HERO, PL_HERO, DRAW_STATELESS);
    gfx_inset_end();
}

// the owner's sheet: arg bit 0 golden hour, bit 1 the lineup
static void page_owner(float t) {
    s_golden = s_arg & 1;
    d2_begin();
    if (s_golden) d2_rect_grad(0, 0, UI_W, UI_H, rgb(244, 186, 140), rgb(252, 226, 196));
    else d2_rect_grad(0, 0, UI_W, UI_H, rgb(198, 214, 230), rgb(238, 241, 245));
    const Peb* o = peb_owner();
    if (!(s_arg & 2)) {
        float w = UI_W / 3.0f, h = UI_H - 40;
        stage_light();
        peb_portrait_yaw(o, 6, 6, w - 12, h - 12, 0.25f);
        owner_body(o, w + 6, 6, w - 12, h - 12, 0.0f, t);
        owner_body(o, 2 * w + 6, 6, w - 12, h - 12, 0.75f, t);
        caption(s_golden ? "Sunny: close-up, front, three-quarter (golden hour)" : "Sunny: close-up, front, three-quarter (day)");
    } else {
        mid_camera(5.2f);
        stage_light();
        floor_at(0);
        static const int who[5] = {0, 1, 4, 12, 22};
        PebPose pose;
        pose_reset(&pose);
        pose.t = t;
        for (int k = 0; k < 6; k++) {
            const Peb* p = k == 2 ? o : peb_sample(who[k < 2 ? k : k - 1]);
            place(p, &pose, (k - 2.5f) * 0.82f, 0, 0.08f * (2.5f - k) / 2.5f, 0);
        }
        for (int k = 0; k < 6; k++) {
            const Peb* p = k == 2 ? o : peb_sample(who[k < 2 ? k : k - 1]);
            label(v3((k - 2.5f) * 0.82f, -0.08f, 0.2f), p->name);
        }
        caption(s_golden ? "Sunny with the cast (golden hour)" : "Sunny with the cast (day)");
    }
    s_golden = false;
}

static void page_fit(float t) {
    (void)t;
    // a diagnostic sheet of eight hero busts: outside the in-game triangle budget by design
    test_exempt_frame();
    backdrop();
    int kind = s_arg / 100, idx = s_arg % 100;
    static const u8 hat_hair[4] = {1, 2, 0, 7};
    static const u8 skin[4] = {3, 1, 5, 6};
    float gap = 8, top = 6, cw = (UI_W - gap * 5) / 4, ch = (UI_H - 40 - top - gap) / 2;
    for (int row = 0; row < 2; row++)
        for (int col = 0; col < 4; col++) {
            Peb p = *peb_sample(kind == 2 ? 0 : 5);
            p.extra &= PEB_EXTRA_LINES;
            p.hat = 0;
            p.face = (u8)col;
            p.skin = skin[col];
            char name[48];
            if (kind == 1) {
                p.hat = (u8)idx;
                p.hair = hat_hair[col];
                snprintf(name, sizeof name, "%s, %s", SHAPE_NAMES[col], HAIR_NAMES[p.hair]);
            } else if (kind == 2) {
                p.facial_hair = (u8)idx;
                p.hair = col == 2 ? 4 : 1;
                snprintf(name, sizeof name, "%s", SHAPE_NAMES[col]);
            } else {
                p.hair = (u8)idx;
                p.hair_color = 2;   // mid brown so shapes read
                snprintf(name, sizeof name, "%s", SHAPE_NAMES[col]);
            }
            float x = gap + col * (cw + gap), y = top + row * (ch + gap);
            d2_begin();
            d2_rrect(x, y, cw, ch, 6, rgb(250, 251, 253));
            peb_portrait_yaw(&p, x + 2, y + 2, cw - 4, ch - 22, row ? 0.75f : 0.0f);
            d2_begin();
            text_font(FONT_UI);
            text_draw(name, x + cw * 0.5f, y + ch - 11, 14, ALIGN_CENTER, rgb(52, 58, 72), NO_OUTLINE);
        }
    char cap[80];
    const char* what = kind == 1 ? HAT_NAMES[idx] : kind == 2 ? FH_NAMES[idx] : HAIR_NAMES[idx];
    snprintf(cap, sizeof cap, "Fit: %s on every face shape (top front, bottom three-quarter)", what);
    caption(cap);
}

typedef struct { const char* name; float dur; void (*draw)(float); int arg; Variant v; int n, cols; const char* title; } Page;
#define FIT(nm, a) {nm, 0.7f, page_fit, a, NULL, 0, 0, NULL}
#define GRID(nm, var, n, cols, title) {nm, 0.55f, page_grid_wrap, 0, var, n, cols, title}
#define GRIDA(nm, var, n, cols, title, a) {nm, 0.55f, page_grid_wrap, a, var, n, cols, title}
static const Page PAGES[] = {
    {"owner_a_day", 0.8f, page_owner, 0, NULL, 0, 0, NULL},
    {"owner_a_gold", 0.8f, page_owner, 1, NULL, 0, 0, NULL},
    {"owner_b_day", 0.8f, page_owner, 2, NULL, 0, 0, NULL},
    {"owner_b_gold", 0.8f, page_owner, 3, NULL, 0, 0, NULL},
    FIT("fit_hat_1", 101), FIT("fit_hat_2", 102), FIT("fit_hat_3", 103), FIT("fit_hat_4", 104), FIT("fit_hat_5", 105),
    FIT("fit_hat_6", 106), FIT("fit_hat_7", 107), FIT("fit_hat_8", 108), FIT("fit_hat_9", 109),
    FIT("fit_fh_1", 201), FIT("fit_fh_2", 202), FIT("fit_fh_3", 203), FIT("fit_fh_4", 204), FIT("fit_fh_5", 205),
    FIT("fit_fh_6", 206), FIT("fit_fh_7", 207),
    FIT("fit_hair_1", 301), FIT("fit_hair_2", 302), FIT("fit_hair_3", 303), FIT("fit_hair_4", 304), FIT("fit_hair_5", 305),
    FIT("fit_hair_6", 306), FIT("fit_hair_7", 307), FIT("fit_hair_8", 308), FIT("fit_hair_9", 309),
    FIT("fit_hair_10", 310), FIT("fit_hair_11", 311), FIT("fit_hair_12", 312), FIT("fit_hair_13", 313),
    FIT("fit_hair_14", 314), FIT("fit_hair_15", 315), FIT("fit_hair_16", 316), FIT("fit_hair_17", 317),
    FIT("fit_hair_18", 318), FIT("fit_hair_19", 319), FIT("fit_hair_20", 320), FIT("fit_hair_21", 321),
    FIT("fit_hair_22", 322), FIT("fit_hair_23", 323),
    {"cast_all", 0.8f, page_cast_all, 0, NULL, 0, 0, NULL},
    {"cast_row1", 0.55f, page_cast_row, 0, NULL, 0, 0, NULL},
    {"cast_row2", 0.55f, page_cast_row, 1, NULL, 0, 0, NULL},
    {"cast_row3", 0.55f, page_cast_row, 2, NULL, 0, 0, NULL},
    {"cast_row4", 0.55f, page_cast_row, 3, NULL, 0, 0, NULL},
    {"cast_row5", 0.55f, page_cast_row, 4, NULL, 0, 0, NULL},
    {"cast_row6", 0.55f, page_cast_row, 5, NULL, 0, 0, NULL},
    GRIDA("closeups1", v_cast, 8, 4, "Close-ups 1-8", 0),
    GRIDA("closeups2", v_cast, 8, 4, "Close-ups 9-16", 1),
    GRIDA("closeups3", v_cast, 8, 4, "Close-ups 17-24", 2),
    GRIDA("closeups4", v_cast, 8, 4, "Close-ups 25-32", 3),
    GRIDA("closeups5", v_cast, 8, 4, "Close-ups 33-40", 4),
    GRIDA("closeups6", v_cast, 8, 4, "Close-ups 41-48", 5),
    GRIDA("faces_a", v_faces, 10, 5, "Every expression (FACE_*)", 0),
    GRIDA("faces_b", v_faces, 10, 5, "Every expression, another face", 1),
    GRIDA("faces_c", v_faces, 10, 5, "Every expression, an older face", 2),
    GRID("eyes", v_eyes, 8, 4, "Eye styles (* = unlock)"),
    GRIDA("new_eyes", v_new, 8, 4, "Eyes 9-16", 0),
    GRIDA("new_brows_mouths", v_new, 13, 5, "Brows 6-12, mouths 7-12", 1),
    GRID("brows_mouths", v_brows_mouths, 10, 5, "Brows and mouths (* = unlock)"),
    GRID("extras", v_extras, 10, 5, "Face extras: glasses, blush, freckles, facial hair, age"),
    GRID("hair", v_hair, 10, 5, "Hair styles (* = unlock)"),
    GRID("hair_colors", v_haircolor, 10, 5, "Hair colors: natural first"),
    GRID("hats", v_hat, 10, 5, "Hats (* = unlock)"),
    GRID("skins", v_skin, 8, 4, "Skin tones"),
    {"hero_marco", 0.6f, page_hero, 0, NULL, 0, 0, NULL},
    {"hero_greta", 0.6f, page_hero, 1, NULL, 0, 0, NULL},
    {"hero_kai", 0.6f, page_hero, 2, NULL, 0, 0, NULL},
    {"hero_zara", 0.6f, page_hero, 3, NULL, 0, 0, NULL},
    {"hero_abe", 0.6f, page_hero, 4, NULL, 0, 0, NULL},
    {"hero_leilani", 0.6f, page_hero, 5, NULL, 0, 0, NULL},
    {"pair_a", 0.6f, page_pair, 0, NULL, 0, 0, NULL},
    {"pair_b", 0.6f, page_pair, 1, NULL, 0, 0, NULL},
    {"outfits", 0.55f, page_outfits, 0, NULL, 0, 0, NULL},
    {"sizes", 0.55f, page_sizes, 0, NULL, 0, 0, NULL},
    {"paint", 0.55f, page_paint, 0, NULL, 0, 0, NULL},
    {"random_a", 0.55f, page_random, 0, NULL, 0, 0, NULL},
    {"random_b", 0.55f, page_random, 1, NULL, 0, 0, NULL},
};

static void page_grid_wrap(float t) {
    const Page* pg = &PAGES[s_page];
    grid(pg->n, pg->cols, pg->v, t, pg->title);
}

// anims come after the static pages: each gets a few shots across its cycle
#define ANIM_SHOTS 3
static int page_count(void) { return ARRAY_LEN(PAGES) + PEB_ANIM_COUNT; }

// ------------------------------------------------------------------ stress

typedef struct { V3 pos; float yaw, speed; PebPose pose; int who; } Walker;
#define WALK_MAX 100
static Walker s_walk[WALK_MAX];

static void stress_init(void) {
    Rng r = {77};
    for (int i = 0; i < WALK_MAX; i++) {
        Walker* w = &s_walk[i];
        w->pos = v3(rng_range(&r, -11, 11), 0, rng_range(&r, -18, 3));
        w->yaw = rng_range(&r, 0, TAU_F);
        w->speed = rng_f(&r) < 0.5f ? 0 : rng_range(&r, 0.8f, 1.6f);
        w->who = i;
        pose_reset(&w->pose);
        w->pose.face = (PebFace)(i % FACE_COUNT);
    }
}

static void stress_update(void) {
    for (int i = 0; i < WALK_MAX; i++) {
        Walker* w = &s_walk[i];
        w->pose.t += DT;
        if (w->speed > 0) {
            w->pose.anim = PEB_WALK;
            w->pose.speed = w->speed;
            w->pos = v3_add(w->pos, v3(sinf(w->yaw) * w->speed * DT, 0, cosf(w->yaw) * w->speed * DT));
            if (fabsf(w->pos.x) > 12 || w->pos.z > 4 || w->pos.z < -20) w->yaw += PI_F;
        } else {
            static const PebAnim idle[5] = {PEB_IDLE, PEB_WAVE, PEB_CHEER, PEB_IDLE, PEB_SAD};
            w->pose.anim = idle[i % 5];
        }
    }
}

static void stress_draw(void) {
    gfx_clear_color(rgb(200, 216, 232));
    backdrop();
    Camera c = {{0, 4.0f, 9.0f}, {0, 0.6f, -4}, {0, 1, 0}, 40, 0.2f, 80};
    gfx_camera(&c);
    stage_light();
    floor_at(0);
    int counts[3] = {0};
    int count = clampi(test_get_int("stress_count", 50), 1, WALK_MAX);
    for (int i = 0; i < count; i++) {
        Walker* w = &s_walk[i];
        int forced = test_get_int("stress_lod", -1);
        int lod = forced >= 0 ? forced : peb_lod_for(v3_add(w->pos, v3(0, 0.5f, 0)));
        counts[lod]++;
        Mtx m;
        mtx_trs(m, w->pos, w->yaw, v3(1, 1, 1));
        gfx_shadow_blob(w->pos, 0.24f, 0.35f);
        // past the cast, random pebs keep a big crowd varied
        static Peb extra[WALK_MAX];
        const Peb* who = peb_sample(w->who);
        if (w->who >= peb_sample_count()) {
            if (!extra[i].name[0]) peb_random(&extra[i], 4000 + i * 17);
            who = &extra[i];
        }
        peb_draw_lod(who, &w->pose, m, lod);
    }
    char buf[96];
    snprintf(buf, sizeof buf, "Crowd stress: %d pebs (lod0 %d, lod1 %d, lod2 %d)", count, counts[0], counts[1], counts[2]);
    caption(buf);
    float t = app_scene_time();
    if (fmodf(t, 1.0f) < DT && t > 0.5f)
        test_log("stress t=%.1f: tris=%u draws=%u lods=%d/%d/%d", t, (unsigned)gfx_tris_last_frame(),
                 (unsigned)gfx_draws_last_frame(), counts[0], counts[1], counts[2]);
    // the lean part path bypasses gfx's counters, so the real totals are checked here
    if (t > 0.5f) {
        u32 tris = gfx_tris_last_frame(), draws = gfx_draws_last_frame();
        static u32 tmax, dmax;
        if (tris > tmax) tmax = tris;
        if (draws > dmax) dmax = draws;
        if (t > 6.0f) {
            test_log("stress totals: max tris %u, max draws %u", (unsigned)tmax, (unsigned)dmax);
            test_expect(tmax <= 60000, "stress: %u triangles in a frame", (unsigned)tmax);
            test_expect(dmax <= 1200, "stress: %u draws in a frame", (unsigned)dmax);
        }
    }
    if (fabsf(t - 2.0f) < DT * 0.5f) test_shot("crowd_stress_a");
    if (fabsf(t - 5.0f) < DT * 0.5f) test_shot("crowd_stress_b");
    if (t > 6.0f) test_finish(true, NULL);
}

// ------------------------------------------------------------------ fuzz

static float pick_extreme(Rng* r, float lo, float hi) {
    switch (rng_int(r, 8)) {
        case 0: return 0;
        case 1: return rng_range(r, -1e6f, 1e6f);
        case 2: return rng_f(r) < 0.5f ? 1e9f : -1e9f;
        case 3: return -rng_range(r, 0, 50);
        case 4: return rng_range(r, 50, 5000);
        default: return rng_range(r, lo, hi);
    }
}

static u32 fnv(u32 h, float f) {
    u32 b;
    memcpy(&b, &f, 4);
    for (int i = 0; i < 4; i++) { h ^= (b >> (i * 8)) & 0xff; h *= 16777619u; }
    return h;
}

// thousands of random pebs in random, often absurd, poses: every part transform has to
// stay finite, non-degenerate and attached to the body. the digest proves the solve is a
// pure function of its inputs (identical across runs)
static void fuzz(void) {
    Rng r = {0xf00d};
    static Mtx out[96];
    u32 digest = 2166136261u;
    int poses = 0, xforms = 0, bad_nan = 0, bad_scale = 0, bad_reach = 0;
    int cases = test_get_int("fuzz_cases", 4000);
    for (int i = 0; i < cases; i++) {
        Peb p;
        u8* b = (u8*)&p;
        for (int k = 0; k < (int)sizeof p; k++) b[k] = (u8)rng_u32(&r);
        p.name[10] = 0;
        if (i % 5 == 0) { p.height = (i / 5) & 1 ? 255 : 0; p.width = (i / 10) & 1 ? 255 : 0; }
        PebPose pose;
        pose_reset(&pose);
        pose.anim = (PebAnim)(i % PEB_ANIM_COUNT);
        pose.face = (PebFace)((i / PEB_ANIM_COUNT) % FACE_COUNT);
        pose.t = pick_extreme(&r, 0, 5);
        pose.speed = pick_extreme(&r, 0, 5);
        pose.charge = pick_extreme(&r, -1, 1);
        pose.squash = pick_extreme(&r, -0.5f, 0.5f);
        pose.lean = pick_extreme(&r, -0.6f, 0.6f);
        pose.look_x = pick_extreme(&r, -1, 1);
        pose.look_y = pick_extreme(&r, -1, 1);
        pose.paint = rgba((u8)rng_u32(&r), (u8)rng_u32(&r), (u8)rng_u32(&r), (u8)rng_u32(&r));
        Mtx world;
        mtx_identity(world);
        int n = peb_solve(&p, &pose, world, i % PL_COUNT, out, ARRAY_LEN(out));
        poses++;
        xforms += n;
        for (int m = 0; m < n; m++) {
            bool finite = true;
            for (int rr = 0; rr < 3; rr++)
                for (int c = 0; c < 4; c++) {
                    float v = out[m][rr][c];
                    if (!isfinite(v)) finite = false;
                    digest = fnv(digest, v);
                    test_digest_f32(v);
                }
            if (!finite) { if (bad_nan++ < 4) test_log("fuzz: non-finite transform (case %d part %d anim %d)", i, m, pose.anim); continue; }
            V3 cx = v3(out[m][0][0], out[m][1][0], out[m][2][0]), cy = v3(out[m][0][1], out[m][1][1], out[m][2][1]),
               cz = v3(out[m][0][2], out[m][1][2], out[m][2][2]);
            float det = v3_dot(cx, v3_cross(cy, cz));
            float lx = v3_len(cx), ly = v3_len(cy), lz = v3_len(cz);
            // splats are tiny on purpose; everything else stays near unit scale
            if (fabsf(det) < 1e-9f || lx < 1e-4f || ly < 1e-4f || lz < 1e-4f || lx > 4 || ly > 4 || lz > 4) {
                if (bad_scale++ < 4) test_log("fuzz: degenerate transform (case %d part %d anim %d det %g)", i, m, pose.anim, det);
            }
            V3 t = v3(out[m][0][3], out[m][1][3], out[m][2][3]);
            if (v3_len(t) > 2.5f) {
                if (bad_reach++ < 4) test_log("fuzz: part %d of case %d (anim %d) detached at %.2f", m, i, pose.anim, v3_len(t));
            }
        }
    }
    test_expect(bad_nan == 0, "fuzz: %d non-finite part transforms", bad_nan);
    test_expect(bad_scale == 0, "fuzz: %d degenerate part transforms", bad_scale);
    test_expect(bad_reach == 0, "fuzz: %d parts out of reach of the body", bad_reach);
    test_log("fuzz: %d poses, %d part transforms, digest %08x", poses, xforms, (unsigned)digest);
}

// ------------------------------------------------------------------ scene

static void skip_unwanted(void);

static void enter(void) {
    s_page = 0;
    s_pt = 0;
    s_stress = test_get_int("stress", 0) != 0;
    if (s_stress) { stress_init(); return; }
    if (test_get_int("fuzz", 0)) {
        mii_selftest();
        face_cache_selftest();
        fuzz();
        test_finish(true, NULL);
        return;
    }
    test_log("pebs showcase: %d pages, cast of %d", page_count(), peb_sample_count());
    mii_selftest();
    skip_unwanted();
    if (s_page >= page_count()) {
        s_page = page_count() - 1;
        test_finish(false, "page_filter matched no page");
    }
}

static float page_dur(int i) { return i < ARRAY_LEN(PAGES) ? PAGES[i].dur : 2.4f; }

// page_filter=<prefix> runs only matching pages ("anim" matches every animation page, "anim_bowl" one)
static bool page_wanted(int i) {
    const char* f = test_get("page_filter", "");
    char an[24];
    if (i >= ARRAY_LEN(PAGES)) snprintf(an, sizeof an, "anim_%s", ANIM_NAMES[(i - ARRAY_LEN(PAGES)) % PEB_ANIM_COUNT]);
    const char* name = i < ARRAY_LEN(PAGES) ? PAGES[i].name : an;
    // fit sheets draw eight hero busts: only on request (page_filter=fit), never in the budgeted run
    if (!f[0]) return strncmp(name, "fit_", 4) != 0;
    return !strncmp(name, f, strlen(f));
}

static void skip_unwanted(void) {
    while (s_page < page_count() && !page_wanted(s_page)) s_page++;
}

static void update(void) {
    if (test_get_int("fuzz", 0)) return;
    if (s_stress) { stress_update(); return; }
    s_pt += DT;
    if (s_pt >= page_dur(s_page)) {
        s_page++;
        skip_unwanted();
        s_pt = 0;
        if (s_page >= page_count()) {
            s_page = page_count() - 1;
            test_finish(true, NULL);
        }
    }
}

extern u32 g_peb_prof_rig_us, g_peb_prof_draw_us, g_peb_prof_n;
static void draw_inner(void);
static void draw(void) {
    g_peb_prof_rig_us = g_peb_prof_draw_us = g_peb_prof_n = 0;
    u64 t0 = gettime();
    draw_inner();
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    if (ms > 8.0f) test_log("slow draw %.2f ms (page %d, t %.2f, rasters %u)", ms, s_page, s_pt, (unsigned)face_rasters_last_frame());
}

static void draw_inner(void) {
    if (s_stress) { stress_draw(); return; }
    gfx_clear_color(rgb(230, 236, 242));
    if (s_page < ARRAY_LEN(PAGES)) {
        const Page* pg = &PAGES[s_page];
        s_arg = pg->arg;
        pg->draw(s_pt + 1.0f);
        if (fabsf(s_pt - (pg->dur - 0.1f)) < DT * 0.5f) {
            test_shot(pg->name);
            test_log("page %s: tris=%u draws=%u pebs=%u rig=%uus draw=%uus", pg->name, (unsigned)gfx_tris_last_frame(),
                     (unsigned)gfx_draws_last_frame(), (unsigned)g_peb_prof_n, (unsigned)g_peb_prof_rig_us,
                     (unsigned)g_peb_prof_draw_us);
        }
    } else {
        s_arg = s_page - ARRAY_LEN(PAGES);
        page_anim(s_pt);
        for (int k = 0; k < ANIM_SHOTS; k++) {
            float at = 0.5f + k * 0.62f;
            if (fabsf(s_pt - at) < DT * 0.5f) {
                char nm[48];
                snprintf(nm, sizeof nm, "anim_%s_%d", ANIM_NAMES[s_arg], k);
                test_shot(nm);
            }
        }
    }
}

const Scene scene_pebs_showcase = {"pebs_showcase", enter, update, draw, NULL};
