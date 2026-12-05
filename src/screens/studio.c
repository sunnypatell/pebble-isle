// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb studio: the character creator. a roster of saved pebs, an editor with a live 3d
// preview and rendered part pickers, and import from the console's own miis
#include "studio.h"
#include "studio_roster.h"
#include "studio_ui.h"
#include "ui.h"
#include "../core/audio.h"
#include "../core/crowd.h"
#include "../core/draw2d.h"
#include "../core/input.h"
#include "../core/mii_import.h"
#include "../core/pebs_internal.h"
#include "../core/progress.h"
#include "../core/save.h"
#include "../core/test.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>

extern const Scene scene_title;

typedef enum { V_ROSTER, V_EDIT, V_IMPORT, V_CAST } View;
typedef enum { DLG_NONE, DLG_CARD, DLG_DELETE, DLG_DISCARD } Dlg;
enum { T_BODY, T_FACE, T_EYES, T_BROWS, T_MOUTH, T_HAIR, T_HAT, T_COLORS, T_SIZE, T_NAME, T_COUNT };
static const char* TAB_NAMES[T_COUNT] = {"Body", "Face", "Eyes", "Brows", "Mouth", "Hair", "Hat", "Colors", "Size", "Name"};
enum { G_BODY, G_SKIN, G_TOGGLE, G_EYES, G_BROWS, G_MOUTH, G_HAIR, G_HAIRC, G_HAT, G_OUTFIT, G_SHAPE, G_NOSE, G_EYEC };

// widget ids
#define ID_TAB 100
#define OPT(g, i) (2000 + (g) * 40 + (i))
#define ID_SLIDER_H 400
#define ID_SLIDER_W 401
#define ID_KEY 500                 // + 'A'..'Z', '-', '\''
#define ID_KEY_SHIFT 600
#define ID_KEY_SPACE 601
#define ID_KEY_DEL 602
#define ID_SAVE 700
#define ID_CANCEL 701
#define ID_RANDOM 702
#define ID_PREVIEW 703
#define ID_CARD 800
#define ID_NEW 830
#define ID_IMPORT 831
#define ID_DONE 832
#define ID_BACK 833
#define ID_CAST_BTN 834
#define ID_PAGE_PREV 835
#define ID_PAGE_NEXT 836
#define ID_FOUND 850
#define ID_CAST_CARD 870
#define ID_HAIR_PREV 837
#define ID_HAIR_NEXT 838
#define ID_ADJ 3000
#define ID_DLG 900

static View s_view;
static int s_index = -1;
static bool s_direct, s_pending;
static const Scene* s_return;
static Peb s_edit, s_orig;
static int s_tab;
static float s_yaw, s_t;
static float s_react_t;
static PebAnim s_react_anim;
static PebFace s_react_face;
static PebPose s_pose;
static Dlg s_dlg;
static int s_dlg_card;
static char s_toast[64];
static float s_toast_t = 9;
static bool s_shift = true;
static Peb s_found[ROSTER_MAX];
static int s_nfound;
static bool s_added[ROSTER_MAX];
static Mesh* s_stage;
static int s_cast_page;
static int s_grid_off, s_hair_page;   // option grids can show one page of a longer list

// ------------------------------------------------------------------ helpers

static bool locked(UnlockKind k, int i) {
    // autotest unlocks everything; studio_locked=1 checks the real star costs instead,
    // with studio_stars=N standing in for the medals earned so far
    if (test_get_int("studio_locked", 0)) return progress_unlock_cost(k, i) > test_get_int("studio_stars", progress_stars());
    return !progress_unlocked(k, i);
}

static void toast(const char* s) {
    snprintf(s_toast, sizeof s_toast, "%s", s);
    s_toast_t = 0;
}

static void react(PebAnim a, PebFace f, float dur) {
    s_react_anim = a;
    s_react_face = f;
    s_react_t = dur;
    s_pose.t = 0;
}

static void leave_editor(void) {
    s_dlg = DLG_NONE;
    if (s_direct) {
        app_goto(s_return ? s_return : &scene_title);
    } else {
        s_view = V_ROSTER;
        su_focus(ID_CARD + (s_index >= 0 ? s_index : 0));
    }
}

static void open_editor(int index) {
    s_index = index;
    if (index >= 0 && index < g_save.roster_count) {
        s_edit = g_save.roster[index];
    } else {
        s_index = -1;
        peb_random(&s_edit, (u32)(app_time() * 1000) + g_save.roster_count * 77);
        // fresh pebs start on free parts
        if (locked(UNLOCK_HAT, s_edit.hat)) s_edit.hat = 0;
        if (locked(UNLOCK_HAIR, s_edit.hair)) s_edit.hair = 1;
        if (locked(UNLOCK_OUTFIT, s_edit.outfit)) s_edit.outfit = 4;
        if (locked(UNLOCK_EYES, s_edit.eyes)) s_edit.eyes = 0;
        if (locked(UNLOCK_MOUTH, s_edit.mouth)) s_edit.mouth = 0;
    }
    s_orig = s_edit;
    s_view = V_EDIT;
    s_tab = T_BODY;
    s_yaw = 0;
    s_shift = s_edit.name[0] == 0;
    react(PEB_WAVE, FACE_HAPPY, 1.4f);
    su_focus(ID_TAB);
}

// a new peb that starts from one of the sample cast. their unlockable gear stays on display
// in the cast view but is swapped for free parts here, so the medals still mean something
static void open_editor_from(const Peb* src) {
    open_editor(-1);
    s_edit = *src;
    bool swapped = false;
    if (locked(UNLOCK_HAT, s_edit.hat)) { s_edit.hat = 0; swapped = true; }
    if (locked(UNLOCK_HAIR, s_edit.hair)) { s_edit.hair = 1; swapped = true; }
    if (locked(UNLOCK_OUTFIT, s_edit.outfit)) { s_edit.outfit = 4; swapped = true; }
    if (locked(UNLOCK_EYES, s_edit.eyes)) { s_edit.eyes = 0; swapped = true; }
    if (locked(UNLOCK_MOUTH, s_edit.mouth)) { s_edit.mouth = 0; swapped = true; }
    s_orig = s_edit;
    s_shift = false;
    if (swapped) toast("Locked items swapped for free ones");
}

static void save_edit(void) {
    if (s_index < 0) {
        if (g_save.roster_count >= ROSTER_MAX) { toast("The roster is full"); sfx_play(SFX_UI_ERROR, 0.7f, 1, 0); return; }
        s_index = g_save.roster_count++;
    }
    if (!s_edit.name[0]) snprintf(s_edit.name, sizeof s_edit.name, "%s", peb_random_name(s_index * 13 + 5));
    g_save.roster[s_index] = s_edit;
    save_commit();
    sfx_play(SFX_UI_SELECT, 0.8f, 1.1f, 0);
    test_log("studio: saved slot %d (%s)", s_index, s_edit.name);
    toast("Saved");
    leave_editor();
}

static void delete_card(int i) {
    if (i < 0 || i >= g_save.roster_count) return;
    for (int k = i; k + 1 < g_save.roster_count; k++) {
        g_save.roster[k] = g_save.roster[k + 1];
        g_save.trophies[k] = g_save.trophies[k + 1];
    }
    g_save.roster_count--;
    save_commit();
    toast("Deleted");
}

// ------------------------------------------------------------------ 3d bits

static void light(void) {
    gfx_sun(v3(-0.4f, -0.7f, -0.6f), rgb(255, 250, 242), rgb(118, 122, 134));
    gfx_toon_ramp(rgb(150, 158, 182), rgb(255, 252, 246), 0.42f);
    gfx_fog_off();
}

static void full_body(const Peb* p, const PebPose* pose, float x, float y, float w, float h, float yaw, int flags, bool stage) {
    gfx_inset_begin(x, y, w, h);
    float aspect = w / maxf(h, 1);
    float span = 0.62f / minf(1.0f, aspect * 1.1f);
    float dist = span / tanf(15 * PI_F / 180.0f);
    Camera c = {{0, 0.72f, dist}, {0, 0.53f, 0}, {0, 1, 0}, 30, 0.1f, 30};
    gfx_camera(&c);
    light();
    if (stage) {
        Mtx m;
        mtx_trs(m, v3(0, -0.02f, 0), 0, v3(0.5f, 0.02f, 0.5f));
        gfx_draw_soft(s_stage, m, rgb(236, 240, 246));
    }
    gfx_shadow_blob(v3(0, 0, 0), 0.26f, 0.45f);
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), yaw, v3(1, 1, 1));
    peb_draw_ex(p, pose, m, h > 200 ? PL_HERO : PL_FULL, PL_FULL, flags);
    gfx_inset_end();
}

static void bust(const Peb* p, float x, float y, float w, float h, float t, int flags) {
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    float hy = b.head_y + 0.025f;
    float span = 0.245f;
    float dist = span / tanf(12 * PI_F / 180.0f);
    Camera c = {{dist * 0.15f, hy + 0.04f, dist}, {0, hy, 0}, {0, 1, 0}, 24, 0.05f, 20};
    gfx_camera(&c);
    light();
    PebPose pose;
    pose_reset(&pose);
    pose.t = t;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), 0.2f, v3(1, 1, 1));
    peb_draw_ex(p, &pose, m, PL_FULL, PL_FULL, DRAW_STATELESS | DRAW_BUST | flags);
    gfx_inset_end();
}

// ------------------------------------------------------------------ chrome

// the shared menu look: the island behind, an angled title bar
static void backdrop(const char* title, const char* sub) {
    // the editor and the cast grid hide almost everything, so they skip the 3d island
    if (s_view == V_EDIT || s_view == V_CAST) {
        d2_begin();
        d2_rect_grad(0, 0, UI_W, UI_H, rgb(34, 66, 92), rgb(70, 118, 132));
    } else {
        ui_backdrop(0.45f);
        d2_begin();
    }
    ui_header(title, sub);
}

static void draw_toast(void) {
    if (s_toast_t > 2.0f) return;
    float a = saturate(s_toast_t * 6) * (1 - smoothstep(1.6f, 2.0f, s_toast_t));
    text_font(FONT_UI);
    float w = text_width(s_toast, 19) + 48;
    float x = UI_W * 0.5f - w * 0.5f, y = 66 - 8 * (1 - ease_out_cubic(s_toast_t * 5));
    d2_shadow(x, y + 3, w, 38, 5, 10, rgba(10, 24, 50, (u8)(60 * a)));
    d2_rrect(x, y, w, 38, 5, rgba(44, 50, 62, (u8)(235 * a)));
    d2_rect(x, y, 4, 38, with_alpha(SU_ACCENT, a));
    text_draw(s_toast, UI_W * 0.5f + 2, y + 19, 19, ALIGN_CENTER, with_alpha(WHITE, a), NO_OUTLINE);
}

static void pointer(void) {
    const Pad* p = &g_pad[0];
    if (p->ptr_valid && su_pointer_active()) d2_pointer(p->px, p->py, 0, (p->held & BTN_A) ? 1 : 0, 1);
}

// returns the clicked button (0..n-1) or -1
static int dialog(const char* title, const char* body, const char* const* labels, int n) {
    su_block(false);
    d2_begin();
    d2_rect(0, 0, UI_W, UI_H, rgba(20, 26, 40, 130));
    float w = 420, h = 190, x = UI_W * 0.5f - w * 0.5f, y = UI_H * 0.5f - h * 0.5f;
    su_panel(x, y, w, h);
    d2_rect(x, y, 4, h, SU_ACCENT);
    text_font(FONT_DISPLAY);
    text_draw(title, x + 28, y + 36, 26, ALIGN_LEFT, SU_INK, NO_OUTLINE);
    text_font(FONT_UI);
    if (body) text_draw(body, x + 28, y + 74, 17, ALIGN_LEFT, SU_SUB, NO_OUTLINE);
    int hit = -1;
    float bw = (w - 56 - (n - 1) * 12) / n;
    for (int i = 0; i < n; i++) {
        float bx = x + 28 + i * (bw + 12), by = y + h - 64;
        SuState st = su_item(ID_DLG + i, bx, by, bw, 42);
        su_button(bx, by, bw, 42, &st, labels[i], i == 0 ? 1 : 0);
        if (st.clicked) hit = i;
    }
    return hit;
}

// ------------------------------------------------------------------ editor pieces

typedef void (*Thumb)(int i, float x, float y, float w, float h, bool locked);

static int option_grid(int group, int n, int cols, float x, float y, float w, float h, int selected, Thumb thumb,
                       int kind, float gap) {
    int rows = (n + cols - 1) / cols;
    float cw = (w - gap * (cols - 1)) / cols, ch = (h - gap * (rows - 1)) / rows;
    int picked = -1;
    for (int k = 0; k < n; k++) {
        int i = s_grid_off + k;
        float cx = x + (k % cols) * (cw + gap), cy = y + (k / cols) * (ch + gap);
        bool lk = kind >= 0 && locked((UnlockKind)kind, i);
        SuState st = su_item(OPT(group, i), cx, cy, cw, ch);
        su_card(cx, cy, cw, ch, &st, i == selected);
        if (!test_get_int("studio_nothumbs", 0)) thumb(i, cx + 3, cy + 3, cw - 6, ch - 6, lk);
        if (lk) {
            su_lock_badge(cx + cw - 15, cy + 15, 20);
            d2_rrect(cx + 6, cy + ch - 24, 44, 18, 4, rgba(44, 50, 62, 220));
            su_star_cost(cx + 9, cy + ch - 15, progress_unlock_cost((UnlockKind)kind, i), 13, WHITE);
        }
        if (st.clicked) {
            if (lk) {
                toast("Earn medals to unlock!");
                sfx_play(SFX_UI_ERROR, 0.6f, 1, 0);
            } else {
                picked = i;
                sfx_play(SFX_UI_SELECT, 0.6f, 1.0f + 0.03f * (i % 5), 0);
            }
        }
    }
    return picked;
}

static void th_body(int i, float x, float y, float w, float h, bool lk) {
    static const char* n[PEB_BODIES] = {"Tee & shorts", "Polo & chinos", "Track suit", "Zip jacket"};
    Peb p = s_edit;
    p.body = i;
    PebPose pose;
    pose_reset(&pose);
    pose.t = s_t + i;
    full_body(&p, &pose, x, y, w, h - 22, 0.35f, DRAW_STATELESS, false);
    text_font(FONT_UI);
    text_draw(n[i], x + w * 0.5f, y + h - 11, 16, ALIGN_CENTER, SU_INK, NO_OUTLINE);
}

static void th_hair(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.hair = i;
    p.hat = 0;
    bust(&p, x, y, w, h, s_t, lk ? DRAW_SILHOUETTE : 0);
}

static void th_hat(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.hat = i;
    bust(&p, x, y, w, h, s_t, lk ? DRAW_SILHOUETTE : 0);
}

static void icon_thumb(int kind, int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    if (kind == 0) p.eyes = i;
    else if (kind == 1) p.brows = i;
    else p.mouth = i;
    float iw = minf(w - 8, (h - 8) * 2), ih = iw * 0.5f;
    face_icon_draw(kind, &p, x + w * 0.5f - iw * 0.5f, y + h * 0.5f - ih * 0.5f, iw, ih, lk ? rgb(70, 78, 94) : WHITE);
}
static void th_eyes(int i, float x, float y, float w, float h, bool lk) { icon_thumb(0, i, x, y, w, h, lk); }
static void th_brows(int i, float x, float y, float w, float h, bool lk) { icon_thumb(1, i, x, y, w, h, lk); }
static void th_mouth(int i, float x, float y, float w, float h, bool lk) { icon_thumb(2, i, x, y, w, h, lk); }

// a row of color swatches for items off..off+n-1 of a palette; returns the picked index
static int swatches(int group, const GXColor* pal, int off, int n, float x, float y, float w, int selected, int kind) {
    float d = minf(40, (w - (n - 1) * 8) / n);
    int picked = -1;
    for (int k = 0; k < n; k++) {
        int i = off + k;
        const GXColor* cols = pal;
        float cx = x + k * (d + 8) + d * 0.5f, cy = y + d * 0.5f;
        SuState st = su_item(OPT(group, i), cx - d * 0.5f, cy - d * 0.5f, d, d);
        bool lk = kind >= 0 && locked((UnlockKind)kind, i);
        float r = d * 0.42f * (1 + 0.06f * st.hot - 0.06f * st.press);
        d2_circle(cx, cy + 2, r + 2, rgba(10, 24, 50, 40));
        if (i == selected) d2_circle(cx, cy, r + 5, SU_ACCENT);
        else if (st.hot > 0.02f) d2_circle(cx, cy, r + 4, with_alpha(SU_ACCENT, st.hot * 0.7f));
        d2_circle(cx, cy, r + 2, WHITE);
        d2_circle_grad_at(cx, cy, r, cx, cy - r * 0.35f, color_scale(cols[i], 1.08f), cols[i]);
        if (lk) {
            d2_circle(cx, cy, r, rgba(44, 50, 62, 150));
            su_lock_badge(cx, cy - 2, d * 0.42f);
            su_star_cost(cx - 9, cy + r + 10, progress_unlock_cost((UnlockKind)kind, i), 12, SU_INK);
        }
        if (st.clicked) {
            if (lk) { toast("Earn medals to unlock!"); sfx_play(SFX_UI_ERROR, 0.6f, 1, 0); }
            else { picked = i; sfx_play(SFX_UI_SELECT, 0.55f, 1.0f + 0.02f * i, 0); }
        }
    }
    return picked;
}

static void chip_draw(float x, float y, float w, float h, const SuState* st, bool on, const char* label) {
    float sk = h * 0.24f;
    if (st->hot > 0.02f) d2_skew_rect(x - 3, y - 3, w + 6, h + 6, sk, with_alpha(SU_ACCENT, st->hot * 0.8f));
    if (on) d2_skew_rect_grad(x, y, w, h, sk, UI_ACCENT_LT, UI_ACCENT_DK);
    else d2_skew_rect_grad(x, y, w, h, sk, rgb(255, 255, 255), rgb(234, 238, 243));
    ui_display(label, x + w * 0.5f, y + h * 0.52f, ui_display_fit(label, 15, w - sk * 2 - 6), ALIGN_CENTER, on ? WHITE : SU_INK, NO_OUTLINE);
}

// a row of choice chips; returns the picked index or -1
static int chips(int group, const char* const* labels, int n, float x, float y, float w, float h, int selected) {
    float gap = 6, cw = (w - gap * (n - 1)) / n;
    int picked = -1;
    for (int i = 0; i < n; i++) {
        float cx = x + i * (cw + gap);
        SuState st = su_item(OPT(group, i), cx, y, cw, h);
        chip_draw(cx, y, cw, h, &st, i == selected, labels[i]);
        if (st.clicked) { picked = i; sfx_play(SFX_UI_SELECT, 0.55f, 1.0f + 0.02f * i, 0); }
    }
    return picked;
}

// placement: a pair of nudge buttons per value (down/up, closer/wider, smaller/bigger, tilt)
static void adjust_row(int id, float x, float y, float w, s8** v, int n) {
    static const char* L[4][2] = {{"Down", "Up"}, {"Closer", "Wider"}, {"Smaller", "Bigger"}, {"Tilt -", "Tilt +"}};
    static const char* LM[2][2] = {{"Down", "Up"}, {"Smaller", "Bigger"}};
    float gap = 6, bw = (w - gap * (2 * n - 1)) / (2 * n), bh = 28;
    for (int k = 0; k < n; k++)
        for (int d = 0; d < 2; d++) {
            float bx = x + (k * 2 + d) * (bw + gap);
            SuState st = su_item(id + k * 2 + d, bx, y, bw, bh);
            su_button(bx, y, bw, bh, &st, n == 2 ? LM[k][d] : L[k][d], 0);
            if (st.clicked) {
                int nv = *v[k] + (d ? 1 : -1);
                if (nv >= PEB_ADJ_MIN && nv <= PEB_ADJ_MAX) { *v[k] = (s8)nv; sfx_play(SFX_UI_MOVE, 0.5f, d ? 1.1f : 0.9f, 0); }
                else sfx_play(SFX_UI_ERROR, 0.4f, 1, 0);
            }
        }
}

static void section(const char* s, float x, float y) {
    ui_caps(s, x, y, 13, ALIGN_LEFT, SU_SUB);
}

static void tab_content(float x, float y, float w, float h) {
    int pk;
    switch (s_tab) {
        case T_BODY:
            pk = option_grid(G_BODY, PEB_BODIES, 4, x, y, w, h, s_edit.body, th_body, -1, 8);
            if (pk >= 0) { s_edit.body = pk; react(PEB_IDLE, FACE_HAPPY, 0.9f); }
            break;
        case T_FACE: {
            section("Skin tone", x, y + 6);
            pk = swatches(G_SKIN, PEB_SKIN, 0, PEB_SKINS, x, y + 16, w, s_edit.skin, -1);
            if (pk >= 0) { s_edit.skin = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            static const char* shapes[PEB_FACES] = {"Oval", "Round", "Long", "Square"};
            static const char* noses[PEB_NOSES] = {"1", "2", "3", "4", "5", "6", "7", "8"};
            section("Face shape", x, y + 66);
            pk = chips(G_SHAPE, shapes, PEB_FACES, x + 96, y + 56, w - 96, 26, s_edit.face);
            if (pk >= 0) { s_edit.face = pk; react(PEB_IDLE, FACE_HAPPY, 0.6f); }
            section("Nose", x, y + 98);
            pk = chips(G_NOSE, noses, PEB_NOSES, x + 96, y + 88, w - 96, 26, s_edit.nose);
            if (pk >= 0) { s_edit.nose = pk; react(PEB_IDLE, FACE_AUTO, 0.5f); }
            // two cycling choices and five toggles
            static const char* gl[PEB_GLASSES] = {"No glasses", "Round", "Square", "Thin", "Browline", "Shades"};
            static const char* fh[PEB_FACIAL_HAIRS] = {"Clean shaven", "Moustache", "Full beard", "Stubble", "Goatee",
                                                       "Chin strap", "Goatee + shadow", "Short beard"};
            static const char* tn[5] = {"Blush", "Freckles", "Age lines", "Mole", "Earrings"};
            float cw = (w - 3 * 8) / 4, chh = 30, ty = y + 124;
            for (int i = 0; i < 7; i++) {
                float cx = x + (i % 4) * (cw + 8), cy = ty + (i / 4) * (chh + 8);
                bool on;
                const char* label;
                if (i == 0) { on = peb_glasses(&s_edit) > 0; label = gl[peb_glasses(&s_edit)]; }
                else if (i == 1) { on = peb_facial_hair(&s_edit) > 0; label = fh[peb_facial_hair(&s_edit)]; }
                else {
                    label = tn[i - 2];
                    on = i == 2 ? (s_edit.extra & PEB_EXTRA_BLUSH) : i == 3 ? (s_edit.extra & PEB_EXTRA_FRECKLES)
                       : i == 4 ? (s_edit.extra & PEB_EXTRA_LINES) : i == 5 ? (s_edit.flags & PEB_FLAG_MOLE) : (s_edit.flags & PEB_FLAG_EARRINGS);
                }
                SuState st = su_item(OPT(G_TOGGLE, i), cx, cy, cw, chh);
                chip_draw(cx, cy, cw, chh, &st, on, label);
                if (st.clicked) {
                    if (i == 0) { s_edit.glasses = (u8)((peb_glasses(&s_edit) + 1) % PEB_GLASSES); s_edit.extra &= ~PEB_EXTRA_GLASSES; }
                    else if (i == 1) {
                        s_edit.facial_hair = (u8)((peb_facial_hair(&s_edit) + 1) % PEB_FACIAL_HAIRS);
                        s_edit.extra &= ~(PEB_EXTRA_MUSTACHE | PEB_EXTRA_BEARD | PEB_EXTRA_STUBBLE);
                    }
                    else if (i == 2) s_edit.extra ^= PEB_EXTRA_BLUSH;
                    else if (i == 3) s_edit.extra ^= PEB_EXTRA_FRECKLES;
                    else if (i == 4) s_edit.extra ^= PEB_EXTRA_LINES;
                    else if (i == 5) s_edit.flags ^= PEB_FLAG_MOLE;
                    else s_edit.flags ^= PEB_FLAG_EARRINGS;
                    sfx_play(SFX_UI_TOGGLE, 0.6f, on ? 0.9f : 1.1f, 0);
                    react(PEB_IDLE, FACE_WINK, 0.8f);
                }
            }
            break;
        }
        case T_EYES:
            pk = option_grid(G_EYES, PEB_EYES, 8, x, y, w, h * 0.62f, s_edit.eyes, th_eyes, UNLOCK_EYES, 8);
            if (pk >= 0) { s_edit.eyes = pk; react(PEB_IDLE, FACE_SURPRISED, 0.6f); }
            {
                s8* v[4] = {&s_edit.eye_y, &s_edit.eye_gap, &s_edit.eye_size, &s_edit.eye_tilt};
                adjust_row(ID_ADJ, x, y + h * 0.62f + 10, w, v, 4);
                section("Eye colour", x, y + h - 22);
                static const GXColor IRIS[PEB_EYE_COLORS] = {{146, 98, 66, 255}, {104, 70, 50, 255}, {156, 126, 72, 255}, {112, 138, 90, 255},
                                                             {104, 138, 170, 255}, {134, 142, 150, 255}, {178, 124, 58, 255}, {66, 50, 44, 255}};
                int c = swatches(G_EYEC, IRIS, 0, PEB_EYE_COLORS, x + 110, y + h - 40, w - 110, s_edit.eye_color, -1);
                if (c >= 0) s_edit.eye_color = (u8)c;
            }
            break;
        case T_BROWS:
            pk = option_grid(G_BROWS, PEB_BROWS, 6, x, y, w, h * 0.62f, s_edit.brows, th_brows, -1, 8);
            if (pk >= 0) { s_edit.brows = pk; react(PEB_IDLE, FACE_DETERMINED, 0.7f); }
            {
                s8* v[4] = {&s_edit.brow_y, &s_edit.brow_gap, &s_edit.brow_size, &s_edit.brow_tilt};
                adjust_row(ID_ADJ + 8, x, y + h * 0.62f + 10, w, v, 4);
            }
            break;
        case T_MOUTH:
            pk = option_grid(G_MOUTH, PEB_MOUTHS, 6, x, y, w, h * 0.62f, s_edit.mouth, th_mouth, UNLOCK_MOUTH, 8);
            if (pk >= 0) { s_edit.mouth = pk; react(PEB_IDLE, FACE_AUTO, 0.6f); }
            {
                s8* v[2] = {&s_edit.mouth_y, &s_edit.mouth_size};
                adjust_row(ID_ADJ + 16, x, y + h * 0.62f + 10, w, v, 2);
                s8* nv[2] = {&s_edit.nose_y, &s_edit.nose_size};
                section("Nose", x, y + h - 22);
                adjust_row(ID_ADJ + 24, x + 60, y + h - 40, w - 60, nv, 2);
            }
            break;
        case T_HAIR:
            // twelve styles a page; the page arrows sit beside the colour label
            s_grid_off = s_hair_page * 12;
            pk = option_grid(G_HAIR, minf(12, PEB_HAIRS - s_grid_off), 6, x, y, w, h - 70, s_edit.hair, th_hair, UNLOCK_HAIR, 8);
            s_grid_off = 0;
            {
                SuState pp = su_item(ID_HAIR_PREV, x + w - 92, y + h - 40, 42, 30);
                su_button(x + w - 92, y + h - 40, 42, 30, &pp, "<", 0);
                SuState pn = su_item(ID_HAIR_NEXT, x + w - 44, y + h - 40, 42, 30);
                su_button(x + w - 44, y + h - 40, 42, 30, &pn, ">", 0);
                int pages = (PEB_HAIRS + 11) / 12;
                if (pp.clicked) s_hair_page = (s_hair_page + pages - 1) % pages;
                if (pn.clicked) s_hair_page = (s_hair_page + 1) % pages;
            }
            if (pk >= 0) { s_edit.hair = pk; react(PEB_WAVE, FACE_HAPPY, 1.2f); }
            section("Hair color", x, y + h - 60);
            pk = swatches(G_HAIRC, PEB_HAIR_RGB, 0, PEB_HAIR_COLORS, x, y + h - 44, w - 104, s_edit.hair_color, -1);
            if (pk >= 0) { s_edit.hair_color = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            break;
        case T_HAT:
            pk = option_grid(G_HAT, PEB_HATS, 5, x, y, w, h, s_edit.hat, th_hat, UNLOCK_HAT, 8);
            if (pk >= 0) { s_edit.hat = pk; react(PEB_WAVE, FACE_HAPPY, 1.2f); }
            break;
        case T_COLORS:
            section("Favorite color", x, y + 8);
            pk = swatches(G_OUTFIT, PEB_OUTFIT, 0, 6, x, y + 24, w, s_edit.outfit, UNLOCK_OUTFIT);
            if (pk < 0) pk = swatches(G_OUTFIT, PEB_OUTFIT, 6, 6, x, y + 90, w, s_edit.outfit, UNLOCK_OUTFIT);
            if (pk >= 0) { s_edit.outfit = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            section("Hair color", x, y + 168);
            pk = swatches(G_HAIRC, PEB_HAIR_RGB, 0, PEB_HAIR_COLORS, x, y + 184, w, s_edit.hair_color, -1);
            if (pk >= 0) { s_edit.hair_color = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            break;
        case T_SIZE: {
            float hv = s_edit.height / 255.0f, wv = s_edit.width / 255.0f;
            const char* names[2] = {"Height", "Build"};
            float* vals[2] = {&hv, &wv};
            for (int k = 0; k < 2; k++) {
                float sy = y + 30 + k * 96;
                section(names[k], x, sy - 12);
                float bx = x + 10, bw = w - 20;
                SuState st = su_slider(ID_SLIDER_H + k, bx - 10, sy, bw + 20, 44, vals[k]);
                d2_rrect(bx, sy + 18, bw, 8, 4, rgb(222, 227, 234));
                d2_rrect(bx, sy + 18, bw * *vals[k], 8, 4, SU_ACCENT);
                float kx = bx + bw * *vals[k];
                float kr = 14 + 2 * st.hot;
                d2_circle(kx, sy + 24, kr + 2, rgba(10, 24, 50, 50));
                d2_circle(kx, sy + 22, kr, WHITE);
                d2_ring(kx, sy + 22, kr, 2, 0, TAU_F, st.hot > 0.02f ? SU_ACCENT : SU_RULE);
                text_draw(k ? "slim" : "short", bx, sy + 50, 14, ALIGN_LEFT, SU_SUB, NO_OUTLINE);
                text_draw(k ? "broad" : "tall", bx + bw, sy + 50, 14, ALIGN_RIGHT, SU_SUB, NO_OUTLINE);
            }
            u8 nh = (u8)(hv * 255 + 0.5f), nw = (u8)(wv * 255 + 0.5f);
            if (nh != s_edit.height || nw != s_edit.width) {
                if (s_react_t <= 0) react(PEB_IDLE, FACE_HAPPY, 0.5f);
                s_edit.height = nh;
                s_edit.width = nw;
            }
            break;
        }
        case T_NAME: {
            // name field
            float fy = y;
            d2_rrect(x, fy, w, 36, 5, WHITE);
            d2_rrect_outline(x, fy, w, 36, 5, 2, SU_ACCENT);
            text_font(FONT_UI);
            float tw = text_width(s_edit.name, 24);
            text_draw(s_edit.name, x + 16, fy + 18, 24, ALIGN_LEFT, SU_INK, NO_OUTLINE);
            if (fmodf(s_t, 1.0f) < 0.6f) d2_rect(x + 18 + tw, fy + 6, 2, 24, SU_ACCENT);
            char cnt[16];
            snprintf(cnt, sizeof cnt, "%d/10", (int)strlen(s_edit.name));
            text_draw(cnt, x + w - 12, fy + 18, 14, ALIGN_RIGHT, SU_SUB, NO_OUTLINE);
            static const char* rows[3] = {"QWERTYUIOP", "ASDFGHJKL'", "ZXCVBNM-"};
            float kw = (w - 9 * 5) / 10, kh = minf(38, (h - 44 - 3 * 5) / 4);
            for (int r = 0; r < 3; r++) {
                int n = (int)strlen(rows[r]);
                float rx = x + (10 - n) * (kw + 5) * 0.5f;
                for (int k = 0; k < n; k++) {
                    char ch = rows[r][k];
                    float kx = rx + k * (kw + 5), ky = fy + 44 + r * (kh + 5);
                    SuState st = su_item(ID_KEY + ch, kx, ky, kw, kh);
                    char lab[2] = {ch >= 'A' && ch <= 'Z' && !s_shift ? (char)(ch - 'A' + 'a') : ch, 0};
                    su_button(kx, ky, kw, kh, &st, lab, 0);
                    if (st.clicked) {
                        int len = (int)strlen(s_edit.name);
                        if (len < 10) {
                            s_edit.name[len] = lab[0];
                            s_edit.name[len + 1] = 0;
                            s_shift = false;
                            sfx_play(SFX_UI_MOVE, 0.5f, 1.2f, 0);
                        } else {
                            sfx_play(SFX_UI_ERROR, 0.5f, 1, 0);
                        }
                    }
                }
            }
            float ky = fy + 44 + 3 * (kh + 5);
            float bw3 = (w - 20) / 3;
            SuState s1 = su_item(ID_KEY_SHIFT, x, ky, bw3, kh);
            su_button(x, ky, bw3, kh, &s1, s_shift ? "ABC" : "abc", s_shift ? 1 : 0);
            if (s1.clicked) { s_shift = !s_shift; sfx_play(SFX_UI_TOGGLE, 0.5f, 1, 0); }
            SuState s2 = su_item(ID_KEY_SPACE, x + bw3 + 10, ky, bw3, kh);
            su_button(x + bw3 + 10, ky, bw3, kh, &s2, "Space", 0);
            if (s2.clicked) {
                int len = (int)strlen(s_edit.name);
                if (len > 0 && len < 10 && s_edit.name[len - 1] != ' ') { s_edit.name[len] = ' '; s_edit.name[len + 1] = 0; s_shift = true; }
            }
            SuState s3 = su_item(ID_KEY_DEL, x + 2 * (bw3 + 10), ky, bw3, kh);
            su_button(x + 2 * (bw3 + 10), ky, bw3, kh, &s3, "Delete", 0);
            if (s3.clicked) {
                int len = (int)strlen(s_edit.name);
                if (len > 0) { s_edit.name[len - 1] = 0; sfx_play(SFX_UI_BACK, 0.4f, 1.2f, 0); }
                if (len <= 1) s_shift = true;
            }
            break;
        }
    }
}

// ------------------------------------------------------------------ views

static void draw_editor(void) {
    char sub[48];
    snprintf(sub, sizeof sub, "%s", s_edit.name[0] ? s_edit.name : "New peb");
    backdrop("Peb Studio", sub);
    float px = UI_SAFE_X, py = 76, pw = floorf(UI_W * 0.33f), ph = 300;
    // live preview: drag to turn, eyes follow the pointer
    SuState sp = su_item(ID_PREVIEW, px, py, pw, ph);
    const Pad* pad = &g_pad[0];
    if (sp.held && pad->ptr_valid) s_yaw += pad->pvx * 0.012f;
    su_panel(px, py, pw, ph);
    d2_rrect_grad(px + 1, py + 1, pw - 2, ph - 2, 6, rgb(242, 246, 250), rgb(218, 226, 236));
    s_pose.anim = s_react_t > 0 ? s_react_anim : PEB_IDLE;
    s_pose.face = s_react_t > 0 ? s_react_face : FACE_AUTO;
    float hx = px + pw * 0.5f, hy = py + ph * 0.22f;
    s_pose.look_x = pad->ptr_valid ? clampf((pad->px - hx) / 260.0f, -1, 1) : 0;
    s_pose.look_y = pad->ptr_valid ? clampf(-(pad->py - hy) / 200.0f, -1, 1) : 0;
    if (s_pose.look_x == 0 && s_pose.look_y == 0) s_pose.look_x = 0.01f;
    if (!test_get_int("studio_nopreview", 0)) {
    gfx_inset_begin(px + 2, py + 2, pw - 4, ph - 4);
        Camera c = {{0, 0.7f, 3.05f}, {0, 0.53f, 0}, {0, 1, 0}, 28, 0.1f, 30};
        gfx_camera(&c);
        light();
        Mtx m;
        mtx_trs(m, v3(0, -0.012f, 0), 0, v3(0.55f, 0.012f, 0.55f));
        gfx_draw_soft(s_stage, m, rgb(250, 251, 253));
        gfx_shadow_blob(v3(0, 0, 0), 0.3f, 0.5f);
        mtx_trs(m, v3(0, 0, 0), s_yaw + 0.05f * sinf(s_t * 0.6f), v3(1, 1, 1));
        peb_draw(&s_edit, &s_pose, m);
    gfx_inset_end();
    }
    text_font(FONT_UI);
    text_draw("Drag to turn", px + pw * 0.5f, py + ph - 16, 14, ALIGN_CENTER, with_alpha(SU_SUB, 0.8f), NO_OUTLINE);

    // randomize under the preview
    SuState sr = su_item(ID_RANDOM, px, py + ph + 10, pw, 40);
    su_button(px, py + ph + 10, pw, 40, &sr, "Randomize", 2);
    if (sr.clicked) {
        char keep[11];
        memcpy(keep, s_edit.name, sizeof keep);
        peb_random(&s_edit, (u32)(app_time() * 977) + 31);
        memcpy(s_edit.name, keep, sizeof keep);
        if (locked(UNLOCK_HAT, s_edit.hat)) s_edit.hat = 0;
        if (locked(UNLOCK_HAIR, s_edit.hair)) s_edit.hair = 1;
        if (locked(UNLOCK_OUTFIT, s_edit.outfit)) s_edit.outfit = 3;
        if (locked(UNLOCK_EYES, s_edit.eyes)) s_edit.eyes = 0;
        if (locked(UNLOCK_MOUTH, s_edit.mouth)) s_edit.mouth = 0;
        sfx_play(SFX_UI_SELECT, 0.7f, 1.2f, 0);
        react(PEB_CHEER, FACE_GRIN, 1.1f);
    }

    // tabs: two rows of five
    float rx = px + pw + 16, rw = UI_W - UI_SAFE_X - rx;
    float tw = (rw - 4 * 6) / 5, th = 34;
    for (int i = 0; i < T_COUNT; i++) {
        float tx = rx + (i % 5) * (tw + 6), ty = py + (i / 5) * (th + 6);
        SuState st = su_item(ID_TAB + i, tx, ty, tw, th);
        bool sel = i == s_tab;
        float sk = th * 0.24f;
        if (st.hot > 0.02f && !sel) d2_skew_rect(tx - 3, ty - 3, tw + 6, th + 6, sk, with_alpha(SU_ACCENT, st.hot * 0.8f));
        if (sel) d2_skew_rect_grad(tx, ty, tw, th, sk, UI_ACCENT_LT, UI_ACCENT_DK);
        else d2_skew_rect_grad(tx, ty, tw, th, sk, rgb(255, 255, 255), rgb(234, 238, 243));
        ui_display(TAB_NAMES[i], tx + tw * 0.5f, ty + th * 0.52f, ui_display_fit(TAB_NAMES[i], 17, tw - sk * 2 - 6), ALIGN_CENTER,
                   sel ? WHITE : SU_INK, NO_OUTLINE);
        if (st.clicked && !sel) {
            s_tab = i;
            sfx_play(SFX_UI_SELECT, 0.5f, 1.15f, 0);
        }
    }
    float cy = py + 2 * (th + 6) + 4, ch = ph - (cy - py);
    su_panel(rx, cy, rw, ch);
    tab_content(rx + 14, cy + 12, rw - 28, ch - 24);

    // footer
    float by = py + ph + 10, bw = (rw - 12) / 2;
    SuState sc = su_item(ID_CANCEL, rx, by, bw, 42);
    su_button(rx, by, bw, 42, &sc, "Cancel", 0);
    SuState ss = su_item(ID_SAVE, rx + bw + 12, by, bw, 42);
    su_button(rx + bw + 12, by, bw, 42, &ss, "Save", 1);
    if (ss.clicked) save_edit();
    if (sc.clicked || (!s_dlg && su_focused() != ID_PREVIEW && (pad->down & BTN_B))) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        if (memcmp(&s_edit, &s_orig, sizeof s_edit)) { s_dlg = DLG_DISCARD; su_focus(ID_DLG + 1); }
        else leave_editor();
    }
}

static void draw_roster(void) {
    char sub[32];
    snprintf(sub, sizeof sub, "%d of %d pebs", g_save.roster_count, ROSTER_MAX);
    backdrop("Peb Studio", sub);
    int n = g_save.roster_count + (g_save.roster_count < ROSTER_MAX ? 1 : 0);
    int cols = UI_W > 700 ? 6 : 4;
    float gap = 12, x0 = UI_SAFE_X, y0 = 76;
    float cw = (UI_W - 2 * x0 - gap * (cols - 1)) / cols;
    int rows = (n + cols - 1) / cols;
    float chh = minf(158, (UI_H - UI_SAFE_Y - 52 - y0 - gap * rows) / rows);
    for (int i = 0; i < n; i++) {
        float x = x0 + (i % cols) * (cw + gap), y = y0 + (i / cols) * (chh + gap);
        bool is_new = i == g_save.roster_count;
        SuState st = su_item(is_new ? ID_NEW : ID_CARD + i, x, y, cw, chh);
        su_card(x, y, cw, chh, &st, false);
        text_font(FONT_UI);
        if (is_new) {
            float cx = x + cw * 0.5f, cy = y + chh * 0.42f;
            d2_circle(cx, cy, 24, rgb(232, 238, 244));
            d2_rect(cx - 11, cy - 2, 22, 4, SU_ACCENT);
            d2_rect(cx - 2, cy - 11, 4, 22, SU_ACCENT);
            text_draw("New peb", cx, y + chh - 18, 17, ALIGN_CENTER, SU_INK, NO_OUTLINE);
            if (st.clicked) { sfx_play(SFX_UI_SELECT, 0.6f, 1, 0); open_editor(-1); }
        } else {
            const Peb* p = &g_save.roster[i];
            peb_portrait(p, st.hot > 0.5f ? FACE_HAPPY : FACE_AUTO, x + 4, y + 4, cw - 8, chh - 34, s_t + i * 0.7f);
            d2_rect(x + 10, y + chh - 31, cw - 20, 1, SU_RULE);
            text_draw(p->name, x + cw * 0.5f, y + chh - 15, 17, ALIGN_CENTER, SU_INK, NO_OUTLINE);
            if (st.clicked) {
                sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
                s_dlg = DLG_CARD;
                s_dlg_card = i;
                su_focus(ID_DLG);
            }
        }
    }
    float by = UI_H - UI_SAFE_Y - 44, bw = UI_W > 700 ? 210 : 176;
    SuState sc = su_item(ID_CAST_BTN, UI_SAFE_X + bw + 12, by, bw, 40);
    su_button(UI_SAFE_X + bw + 12, by, bw, 40, &sc, "Sample cast", 0);
    if (sc.clicked) {
        sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
        s_view = V_CAST;
        s_cast_page = 0;
        su_focus(ID_CAST_CARD);
    }
    SuState si = su_item(ID_IMPORT, UI_SAFE_X, by, bw, 40);
    su_button(UI_SAFE_X, by, bw, 40, &si, "Import from Wii", 0);
    if (si.clicked) {
        sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
        memset(s_added, 0, sizeof s_added);
        s_nfound = mii_import_from_wii(s_found, ROSTER_MAX);
        s_view = V_IMPORT;
        su_focus(s_nfound ? ID_FOUND : ID_BACK);
    }
    SuState sd = su_item(ID_DONE, UI_W - UI_SAFE_X - 150, by, 150, 40);
    su_button(UI_W - UI_SAFE_X - 150, by, 150, 40, &sd, "Done", 1);
    if (sd.clicked || (!s_dlg && (g_pad[0].down & BTN_B))) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(s_return ? s_return : &scene_title);
    }
}

static void draw_cast(void) {
    int n = peb_sample_count();
    int cols = UI_W > 700 ? 6 : 4, per = cols * 2, pages = (n + per - 1) / per;
    s_cast_page = clampi(s_cast_page, 0, pages - 1);
    char sub[40];
    snprintf(sub, sizeof sub, "%d everyday people", n);
    backdrop("Sample Cast", sub);
    float gap = 12, x0 = UI_SAFE_X, y0 = 76;
    float cw = (UI_W - 2 * x0 - gap * (cols - 1)) / cols, chh = 150;
    for (int k = 0; k < per; k++) {
        int i = s_cast_page * per + k;
        if (i >= n) break;
        float x = x0 + (k % cols) * (cw + gap), y = y0 + (k / cols) * (chh + gap);
        SuState st = su_item(ID_CAST_CARD + k, x, y, cw, chh);
        su_card(x, y, cw, chh, &st, false);
        const Peb* p = peb_sample(i);
        peb_portrait(p, st.hot > 0.5f ? FACE_HAPPY : FACE_AUTO, x + 4, y + 4, cw - 8, chh - 46, s_t + i * 0.7f);
        text_font(FONT_UI);
        text_draw(p->name, x + cw * 0.5f, y + chh - 30, 17, ALIGN_CENTER, SU_INK, NO_OUTLINE);
        text_draw(peb_sample_role(i), x + cw * 0.5f, y + chh - 12, 13, ALIGN_CENTER, SU_SUB, NO_OUTLINE);
        if (st.clicked) {
            if (g_save.roster_count >= ROSTER_MAX) {
                toast("The roster is full");
                sfx_play(SFX_UI_ERROR, 0.6f, 1, 0);
            } else {
                sfx_play(SFX_UI_SELECT, 0.7f, 1.05f, 0);
                open_editor_from(p);
                return;
            }
        }
    }
    float by = UI_H - UI_SAFE_Y - 44;
    SuState sp = su_item(ID_PAGE_PREV, UI_SAFE_X, by, 56, 40);
    su_button(UI_SAFE_X, by, 56, 40, &sp, "<", s_cast_page > 0 ? 0 : 2);
    SuState sn = su_item(ID_PAGE_NEXT, UI_SAFE_X + 56 + 10 + 120, by, 56, 40);
    su_button(UI_SAFE_X + 56 + 10 + 120, by, 56, 40, &sn, ">", s_cast_page < pages - 1 ? 0 : 2);
    char pg[40];
    snprintf(pg, sizeof pg, "Page %d of %d", s_cast_page + 1, pages);
    text_font(FONT_UI);
    ui_caps(pg, UI_SAFE_X + 56 + 5 + 60, by + 20, 14, ALIGN_CENTER, WHITE);
    if (sp.clicked && s_cast_page > 0) { s_cast_page--; sfx_play(SFX_UI_MOVE, 0.6f, 0.95f, 0); }
    if (sn.clicked && s_cast_page < pages - 1) { s_cast_page++; sfx_play(SFX_UI_MOVE, 0.6f, 1.05f, 0); }
    if (g_pad[0].down & BTN_MINUS && s_cast_page > 0) s_cast_page--;
    if (g_pad[0].down & BTN_PLUS && s_cast_page < pages - 1) s_cast_page++;
    SuState sb = su_item(ID_BACK, UI_W - UI_SAFE_X - 150, by, 150, 40);
    su_button(UI_W - UI_SAFE_X - 150, by, 150, 40, &sb, "Back", 1);
    if (sb.clicked || (g_pad[0].down & BTN_B)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        s_view = V_ROSTER;
        su_focus(ID_CAST_BTN);
    }
}

static void draw_import(void) {
    backdrop("Import from Wii", "Miis on this console");
    if (s_nfound == 0) {
        float w = 460, h = 170, x = UI_W * 0.5f - w * 0.5f, y = 150;
        su_panel(x, y, w, h);
        d2_rect(x, y, 4, h, SU_ACCENT);
        text_font(FONT_DISPLAY);
        text_draw("No Miis found on this Wii", x + w * 0.5f, y + 56, 26, ALIGN_CENTER, SU_INK, NO_OUTLINE);
        text_font(FONT_UI);
        text_draw("Make some in the Mii Channel, then come back.", x + w * 0.5f, y + 96, 17, ALIGN_CENTER, SU_SUB, NO_OUTLINE);
    } else {
        int cols = UI_W > 700 ? 6 : 4;
        float gap = 12, x0 = UI_SAFE_X, y0 = 76, cw = (UI_W - 2 * x0 - gap * (cols - 1)) / cols, chh = 150;
        for (int i = 0; i < s_nfound; i++) {
            float x = x0 + (i % cols) * (cw + gap), y = y0 + (i / cols) * (chh + gap);
            SuState st = su_item(ID_FOUND + i, x, y, cw, chh);
            su_card(x, y, cw, chh, &st, s_added[i]);
            peb_portrait(&s_found[i], FACE_AUTO, x + 4, y + 4, cw - 8, chh - 34, s_t + i);
            text_font(FONT_UI);
            text_draw(s_added[i] ? "Added" : s_found[i].name, x + cw * 0.5f, y + chh - 15, 17, ALIGN_CENTER,
                      s_added[i] ? SU_ACCENT : SU_INK, NO_OUTLINE);
            if (st.clicked && !s_added[i]) {
                if (g_save.roster_count >= ROSTER_MAX) {
                    toast("The roster is full");
                    sfx_play(SFX_UI_ERROR, 0.6f, 1, 0);
                } else {
                    g_save.roster[g_save.roster_count++] = s_found[i];
                    s_added[i] = true;
                    save_commit();
                    char nm[11], b[24];
                    memcpy(nm, s_found[i].name, sizeof nm);
                    nm[10] = 0;
                    snprintf(b, sizeof b, "Added %s", nm);
                    toast(b);
                    sfx_play(SFX_UI_SELECT, 0.7f, 1.1f, 0);
                }
            }
        }
    }
    SuState sb = su_item(ID_BACK, UI_W * 0.5f - 90, UI_H - UI_SAFE_Y - 44, 180, 40);
    su_button(UI_W * 0.5f - 90, UI_H - UI_SAFE_Y - 44, 180, 40, &sb, "Back", 1);
    if (sb.clicked || (g_pad[0].down & BTN_B)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        s_view = V_ROSTER;
        su_focus(ID_IMPORT);
    }
}

// ------------------------------------------------------------------ autotest bot

typedef enum { B_WAIT, B_CLICK, B_SHOT, B_DRAG, B_FN, B_DPAD, B_CLICKDYN } BotOp;
typedef struct { BotOp op; int id; float a; const char* s; } Step;

static int s_step;
static float s_bt;
static int s_bphase;
static float s_bx = 400, s_by = 240, s_fx, s_fy;
static int s_saved_count, s_dyn_id, s_focus_before;
static Peb s_saved1;

static void fn_check(int which);

static const Step BOT_MAIN[] = {
    {B_WAIT, 0, 0.9f, 0}, {B_SHOT, 0, 0, "roster"},
    {B_FN, 0, 12, 0}, {B_DPAD, BTN_RIGHT, 0, 0}, {B_FN, 0, 0, 0},
    {B_CLICK, ID_CARD + 0, 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "card_menu"}, {B_CLICK, ID_DLG + 0, 0, 0},
    {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "tab_body"}, {B_CLICK, OPT(G_BODY, 2), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "body_changed"},
    {B_CLICK, ID_TAB + T_FACE, 0, 0}, {B_CLICK, OPT(G_SKIN, 5), 0, 0}, {B_CLICK, OPT(G_TOGGLE, 0), 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "tab_face"},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_EYES, 3), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_eyes"},
    {B_CLICK, ID_TAB + T_BROWS, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_BROWS, 4), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_brows"},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_MOUTH, 1), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_mouth"},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_CLICK, OPT(G_HAIR, 3), 0, 0}, {B_CLICK, OPT(G_HAIRC, 4), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_hair"},
    {B_CLICK, ID_TAB + T_HAT, 0, 0}, {B_CLICK, OPT(G_HAT, 2), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_hat"},
    {B_CLICK, ID_TAB + T_COLORS, 0, 0}, {B_CLICK, OPT(G_OUTFIT, 5), 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "tab_colors"},
    {B_CLICK, ID_TAB + T_SIZE, 0, 0}, {B_DRAG, ID_SLIDER_H, 0.85f, 0}, {B_DRAG, ID_SLIDER_W, 0.25f, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "tab_size"},
    {B_CLICK, ID_TAB + T_NAME, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY + 'Z', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0}, {B_CLICK, ID_KEY + 'Z', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0},
    {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_name"},
    {B_DRAG, ID_PREVIEW, 0.9f, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "turned"},
    {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 1, 0}, {B_SHOT, 0, 0, "roster_saved"},
    // unsaved changes ask before they're thrown away
    {B_CLICK, ID_CARD + 1, 0, 0}, {B_CLICK, ID_DLG + 0, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_FN, 0, 2, 0},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_CLICK, OPT(G_HAIR, 0), 0, 0}, {B_CLICK, ID_CANCEL, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_SHOT, 0, 0, "discard_dialog"}, {B_CLICK, ID_DLG + 0, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_FN, 0, 3, 0},
    // a brand new random peb
    {B_FN, 0, 4, 0}, {B_CLICK, ID_NEW, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, ID_RANDOM, 0, 0}, {B_WAIT, 0, 0.5f, 0},
    {B_SHOT, 0, 0, "new_random"}, {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 5, 0},
    // import finds nothing in dolphin
    {B_CLICK, ID_IMPORT, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "import_none"}, {B_FN, 0, 6, 0}, {B_CLICK, ID_BACK, 0, 0},
    // the sample cast: browse two pages, start a new peb from one of them, back out
    {B_WAIT, 0, 0.3f, 0}, {B_CLICK, ID_CAST_BTN, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "cast_page1"},
    {B_CLICK, ID_PAGE_NEXT, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "cast_page2"},
    {B_CLICK, ID_CAST_CARD + 2, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 15, 0}, {B_SHOT, 0, 0, "cast_start"},
    {B_CLICK, ID_CANCEL, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_FN, 0, 16, 0},
    // delete the new one again
    {B_WAIT, 0, 0.4f, 0}, {B_FN, 0, 7, 0}, {B_CLICKDYN, 0, 0, 0}, {B_CLICK, ID_DLG + 1, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_SHOT, 0, 0, "delete_confirm"}, {B_CLICK, ID_DLG + 0, 0, 0},
    {B_WAIT, 0, 0.5f, 0}, {B_FN, 0, 8, 0}, {B_SHOT, 0, 0, "roster_final"}, {B_FN, 0, 99, 0},
};

// footage: the owner made from scratch at a watchable pace (studio_demo=1)
static const Step BOT_DEMO[] = {
    {B_FN, 0, 20, 0}, {B_WAIT, 0, 1.4f, 0},
    {B_CLICK, ID_NEW, 0, 0}, {B_WAIT, 0, 0.1f, 0}, {B_FN, 0, 21, 0}, {B_WAIT, 0, 1.1f, 0},
    {B_CLICK, OPT(G_BODY, 3), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_FACE, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_SKIN, 3), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, OPT(G_TOGGLE, 1), 1, 0}, {B_CLICK, OPT(G_TOGGLE, 1), 1, 0}, {B_CLICK, OPT(G_TOGGLE, 1), 1, 0},
    {B_CLICK, OPT(G_TOGGLE, 1), 1, 0}, {B_CLICK, OPT(G_TOGGLE, 1), 1, 0}, {B_CLICK, OPT(G_TOGGLE, 1), 1, 0},
    {B_WAIT, 0, 0.3f, 0}, {B_CLICK, OPT(G_TOGGLE, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_EYES, 4), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_BROWS, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_BROWS, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_MOUTH, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, ID_HAIR_NEXT, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_CLICK, OPT(G_HAIR, 12), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_CLICK, OPT(G_HAIRC, 0), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_SIZE, 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_DRAG, ID_SLIDER_H, 0.63f, 0}, {B_DRAG, ID_SLIDER_W, 0.47f, 0},
    {B_FN, 0, 22, 0}, {B_WAIT, 0, 0.5f, 0},
    {B_CLICK, ID_TAB + T_NAME, 0, 0}, {B_WAIT, 0, 0.4f, 0},
    {B_CLICK, ID_KEY + 'S', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0}, {B_CLICK, ID_KEY + 'N', 0, 0},
    {B_CLICK, ID_KEY + 'N', 0, 0}, {B_CLICK, ID_KEY + 'Y', 0, 0}, {B_WAIT, 0, 0.7f, 0},
    {B_DRAG, ID_PREVIEW, 0.9f, 0}, {B_WAIT, 0, 1.2f, 0},
    {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 2.5f, 0}, {B_FN, 0, 99, 0},
};

static const Step BOT_LOCKED[] = {
    {B_WAIT, 0, 0.9f, 0}, {B_CLICK, ID_CARD + 0, 0, 0}, {B_CLICK, ID_DLG + 0, 0, 0}, {B_WAIT, 0, 0.4f, 0},
    {B_CLICK, ID_TAB + T_HAT, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "locked_hats"},
    {B_FN, 0, 10, 0}, {B_CLICK, OPT(G_HAT, 9), 0, 0}, {B_WAIT, 0, 0.15f, 0}, {B_SHOT, 0, 0, "locked_toast"}, {B_FN, 0, 11, 0},
    {B_FN, 0, 13, 0}, {B_CLICK, OPT(G_HAT, 6), 0, 0}, {B_WAIT, 0, 0.15f, 0}, {B_FN, 0, 14, 0},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "locked_hair"},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.7f, 0}, {B_SHOT, 0, 0, "locked_eyes"},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.7f, 0}, {B_SHOT, 0, 0, "locked_mouth"},
    {B_CLICK, ID_TAB + T_COLORS, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "locked_colors"}, {B_FN, 0, 99, 0},
};

static int s_lock_hat;

static void fn_check(int which) {
    switch (which) {
        case 12: s_focus_before = su_focused(); break;
        case 0:
            test_expect(su_focused() != s_focus_before && su_focused() >= ID_CARD && su_focused() <= ID_DONE,
                        "studio: d-pad moved the roster focus (%d -> %d)", s_focus_before, su_focused());
            break;
        case 1: {
            const Peb* p = &g_save.roster[0];
            test_log("studio: slot 0 now %s body=%d skin=%d eyes=%d brows=%d mouth=%d hair=%d/%d hat=%d outfit=%d h=%d w=%d extra=%d",
                     p->name, p->body, p->skin, p->eyes, p->brows, p->mouth, p->hair, p->hair_color, p->hat, p->outfit,
                     p->height, p->width, p->extra);
            test_expect(!strcmp(p->name, "Zuzu"), "studio: typed name saved ('%s')", p->name);
            test_expect(p->body == 2 && p->skin == 5 && p->eyes == 3 && p->brows == 4 && p->mouth == 1,
                        "studio: face/body parts saved");
            test_expect(p->hair == 3 && p->hair_color == 4 && p->hat == 2 && p->outfit == 5, "studio: hair/hat/color saved");
            test_expect(p->height > 190 && p->width < 90, "studio: sliders saved (h=%d w=%d)", p->height, p->width);
            test_expect(peb_glasses(p) > 0, "studio: glasses picked (%d)", p->glasses);
            test_expect(s_view == V_ROSTER, "studio: save returns to the roster");
            break;
        }
        case 2: s_saved1 = g_save.roster[1]; break;
        case 3:
            test_expect(!memcmp(&g_save.roster[1], &s_saved1, sizeof(Peb)), "studio: discard left slot 1 untouched");
            test_expect(s_view == V_ROSTER, "studio: discard returns to the roster");
            break;
        case 4: s_saved_count = g_save.roster_count; break;
        case 5: test_expect(g_save.roster_count == s_saved_count + 1, "studio: new peb added (%d)", g_save.roster_count); break;
        case 6: test_expect(s_nfound == 0, "studio: dolphin has no miis to import (%d)", s_nfound); break;
        case 7: s_dyn_id = ID_CARD + g_save.roster_count - 1; break;
        case 8: test_expect(g_save.roster_count == s_saved_count, "studio: delete removed it (%d)", g_save.roster_count); break;
        case 10: s_lock_hat = s_edit.hat; break;
        case 11: {
            bool lk = locked(UNLOCK_HAT, 9);
            test_expect(lk ? s_edit.hat == s_lock_hat : s_edit.hat == 9, "studio: crown pick with %s (hat %d)",
                        lk ? "the crown locked" : "the crown earned", s_edit.hat);
            if (lk) test_expect(s_toast_t < 1.0f && !strcmp(s_toast, "Earn medals to unlock!"), "studio: locked pick shows the hint");
            break;
        }
        case 13: s_lock_hat = s_edit.hat; break;
        case 14: {
            bool lk = locked(UNLOCK_HAT, 6);
            test_expect(lk ? s_edit.hat == s_lock_hat : s_edit.hat == 6, "studio: flower crown pick with it %s (hat %d)",
                        lk ? "locked" : "unlocked", s_edit.hat);
            test_log("studio: unlock check with %d stars: crown %s, flower crown %s", test_get_int("studio_stars", progress_stars()),
                     locked(UNLOCK_HAT, 9) ? "locked" : "open", lk ? "locked" : "open");
            break;
        }
        case 15: {
            int per = (UI_W > 700 ? 6 : 4) * 2;
            const Peb* c = peb_sample(per + 2);
            test_expect(s_view == V_EDIT && s_index == -1 && !strcmp(s_edit.name, c->name),
                        "studio: picking a cast member starts a new peb from them (%s)", s_edit.name);
            break;
        }
        case 16: test_expect(s_view == V_ROSTER, "studio: cancelling an untouched cast copy returns to the roster"); break;
        case 20:
            // the demo builds the owner, so the roster starts without them
            peb_random(&g_save.roster[0], 97);
            break;
        case 21: {
            // everything the demo doesn't click is already the owner's, the rest starts plain
            Peb b = *peb_owner();
            b.name[0] = 0;
            b.body = 0; b.skin = 1; b.eyes = 0; b.brows = 0; b.mouth = 0; b.hair = 1; b.hair_color = 3;
            b.facial_hair = 0; b.flags = 0; b.height = 128; b.width = 128;
            s_edit = b;
            s_shift = true;
            break;
        }
        case 22: s_edit.height = peb_owner()->height; s_edit.width = peb_owner()->width; break;
        case 99: test_finish(true, NULL); break;
    }
}

static void bot(void) {
    bool demo = test_get_int("studio_demo", 0);
    const Step* steps = demo ? BOT_DEMO : test_get_int("studio_locked", 0) ? BOT_LOCKED : BOT_MAIN;
    int n = demo ? ARRAY_LEN(BOT_DEMO) : test_get_int("studio_locked", 0) ? ARRAY_LEN(BOT_LOCKED) : ARRAY_LEN(BOT_MAIN);
    sim_connect(0, true);
    if (s_step >= n) { sim_hold(0, 0); return; }
    const Step* st = &steps[s_step];
    // the demo moves like a person; a click step's a > 0 marks a quick repeat
    float pace = demo ? (st->op == B_CLICK && st->a > 0 ? 1.4f : 2.4f) : 1.0f;
    s_bt += DT;
    u32 hold = 0;
    switch (st->op) {
        case B_WAIT:
            if (s_bt >= st->a) { s_step++; s_bt = 0; }
            break;
        case B_SHOT:
            test_shot(st->s);
            s_step++; s_bt = 0;
            break;
        case B_FN:
            fn_check((int)st->a);
            s_step++; s_bt = 0;
            break;
        case B_DPAD:
            hold = s_bt < 0.05f ? (u32)st->id : 0;
            if (s_bt > 0.2f) { s_step++; s_bt = 0; }
            break;
        case B_CLICK:
        case B_CLICKDYN:
        case B_DRAG: {
            // the target is captured once: a successful click usually makes it disappear
            static float tx, ty, rx0, rw;
            int id = st->op == B_CLICKDYN ? s_dyn_id : st->id;
            if (s_bphase == 0) {
                float x, y, w, h;
                if (!su_rect(id, &x, &y, &w, &h)) {
                    if (s_bt > 2.0f) {
                        void su_debug_dump(void);
                        su_debug_dump();
                        test_expect(false, "studio bot: widget %d never appeared", id);
                        s_step++; s_bt = 0;
                    }
                    break;
                }
                tx = st->op == B_DRAG ? x + w * 0.1f : x + w * 0.5f;
                ty = y + h * 0.5f;
                rx0 = x; rw = w;
                s_fx = s_bx; s_fy = s_by; s_bphase = 1; s_bt = 0;
            }
            if (s_bphase == 1) {
                float k = ease_in_out(saturate(s_bt / (0.16f * pace)));
                s_bx = lerpf(s_fx, tx, k); s_by = lerpf(s_fy, ty, k);
                if (s_bt >= 0.18f * pace) { s_bphase = 2; s_bt = 0; }
            } else if (s_bphase == 2) {
                hold = BTN_A;
                if (st->op == B_DRAG) {
                    float k = ease_in_out(saturate(s_bt / (0.35f * pace)));
                    s_bx = lerpf(tx, rx0 + rw * st->a, k);
                    if (s_bt >= 0.42f * pace) { s_bphase = 3; s_bt = 0; }
                } else if (s_bt >= 0.06f) {
                    s_bphase = 3; s_bt = 0;
                }
            } else if (s_bphase == 3) {
                if (s_bt >= 0.1f * pace) { s_bphase = 0; s_step++; s_bt = 0; }
            }
            break;
        }
    }
    sim_point(0, s_bx, s_by);
    sim_hold(0, hold);
}

// ------------------------------------------------------------------ scene

static void enter(void) {
    music_play(MUS_MENU);
    if (!s_stage) {
        mb_begin(0);
        mb_cylinder(NULL, 40, true, WHITE);
        s_stage = mb_end(0);
    }
    if (s_pending) {
        s_pending = false;
        if (s_index < 0 && g_save.roster_count >= ROSTER_MAX) {
            s_view = V_ROSTER;
            s_direct = false;
            toast("The roster is full");
        } else {
            open_editor(s_index);
        }
    } else {
        s_view = V_ROSTER;
        s_direct = false;
        su_focus(ID_CARD);
    }
    s_dlg = DLG_NONE;
    s_step = 0; s_bt = 0; s_bphase = 0;
    pose_reset(&s_pose);
    test_log("studio: %s view, %d pebs on the roster%s", s_view == V_EDIT ? "editor" : "roster", g_save.roster_count,
             test_get_int("studio_locked", 0) ? " (real unlock costs)" : "");
}

static void update(void) {
    s_t += DT;
    s_pose.t += DT;
    s_toast_t += DT;
    if (s_react_t > 0) {
        s_react_t -= DT;
        if (s_react_t <= 0) s_pose.t = 0;
    }
    s_yaw = approach_angle(s_yaw, 0, g_pad[0].held & BTN_A ? 0 : 0.6f);
    // 1 and 2 turn the preview for d-pad players
    if (g_pad[0].held & BTN_1) s_yaw -= 2.4f * DT;
    if (g_pad[0].held & BTN_2) s_yaw += 2.4f * DT;
    if (test_active() && !strcmp(test_get("mode", ""), "studio")) bot();
}

static void draw_inner(void);
static void draw(void) {
    u64 t0 = gettime();
    draw_inner();
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    if (ms > 8.0f && test_active()) test_log("studio: slow draw %.2f ms (view %d tab %d)", ms, s_view, s_tab);
}

static void draw_inner(void) {
    gfx_clear_color(rgb(236, 240, 245));
    su_begin(!app_transitioning());
    su_block(s_dlg != DLG_NONE);
    if (s_view == V_EDIT) draw_editor();
    else if (s_view == V_IMPORT) draw_import();
    else if (s_view == V_CAST) draw_cast();
    else draw_roster();
    if (s_dlg == DLG_CARD) {
        static const char* l[3] = {"Edit", "Delete", "Cancel"};
        int k = dialog(g_save.roster[s_dlg_card].name, "Choose what to do with this peb.", l, 3);
        if (k == 0) { s_dlg = DLG_NONE; sfx_play(SFX_UI_SELECT, 0.6f, 1, 0); open_editor(s_dlg_card); }
        else if (k == 1) { s_dlg = DLG_DELETE; su_focus(ID_DLG + 1); sfx_play(SFX_UI_SELECT, 0.5f, 0.9f, 0); }
        else if (k == 2 || (g_pad[0].down & BTN_B)) { s_dlg = DLG_NONE; sfx_play(SFX_UI_BACK, 0.6f, 1, 0); }
    } else if (s_dlg == DLG_DELETE) {
        static const char* l[2] = {"Delete", "Keep"};
        char nm[11], t[24];
        memcpy(nm, g_save.roster[s_dlg_card % ROSTER_MAX].name, sizeof nm);
        nm[10] = 0;
        snprintf(t, sizeof t, "Delete %s?", nm);
        int k = dialog(t, "This can't be undone.", l, 2);
        if (k == 0) { s_dlg = DLG_NONE; sfx_play(SFX_UI_BACK, 0.7f, 0.8f, 0); delete_card(s_dlg_card); }
        else if (k == 1 || (g_pad[0].down & BTN_B)) { s_dlg = DLG_NONE; sfx_play(SFX_UI_BACK, 0.6f, 1, 0); }
    } else if (s_dlg == DLG_DISCARD) {
        static const char* l[2] = {"Discard", "Keep editing"};
        int k = dialog("Discard changes?", "Your edits to this peb will be lost.", l, 2);
        if (k == 0) { sfx_play(SFX_UI_BACK, 0.6f, 0.9f, 0); leave_editor(); }
        else if (k == 1 || (g_pad[0].down & BTN_B)) { s_dlg = DLG_NONE; sfx_play(SFX_UI_SELECT, 0.5f, 1, 0); }
    }
    su_end();
    d2_begin();
    draw_toast();
    pointer();
}

const Scene scene_studio = {"studio", enter, update, draw, NULL};

void studio_open(int index, const Scene* return_to) {
    s_pending = true;
    s_index = index;
    s_direct = true;
    s_return = return_to;
    app_goto(&scene_studio);
}

void studio_open_roster(const Scene* return_to) {
    s_pending = false;
    s_direct = false;
    s_return = return_to;
    app_goto(&scene_studio);
}
