// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb studio: the character creator. a roster of saved pebs, an editor with a live 3d
// preview and rendered part pickers, and import from the console's own miis
#include "studio.h"
#include "flow.h"
#include "studio_ui.h"
#include "../core/mii_import.h"
#include "../core/pebs_internal.h"

#include <stdio.h>
#include <ogc/lwp_watchdog.h>

typedef enum { V_ROSTER, V_EDIT, V_IMPORT, V_CAST } View;
enum { DLG_CARD, DLG_DELETE, DLG_DISCARD };
enum { T_BODY, T_SIZE, T_FACE, T_EYES, T_BROWS, T_MOUTH, T_HAIR, T_EXTRAS, T_HAT, T_NAME, T_COUNT };
static const char* TAB_NAMES[T_COUNT] = {"Body", "Size", "Face", "Eyes", "Brows", "Mouth", "Hair", "Extras", "Hat", "Name"};
enum { G_BODY, G_SKIN, G_TOGGLE, G_EYES, G_BROWS, G_MOUTH, G_HAIR, G_HAIRC, G_HAT, G_OUTFIT, G_SHAPE, G_NOSE, G_EYEC, G_GLASSES, G_BEARD };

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
#define ID_BACK 833
#define ID_CAST_BTN 834
#define ID_PAGE_PREV 835
#define ID_PAGE_NEXT 836
#define ID_HAIR_PREV 837
#define ID_HAIR_NEXT 838
#define ID_FOUND 850
#define ID_CAST_CARD 870
#define ID_ADJ 3000

static View s_view, s_next_view;
static int s_next_focus;
static float s_veil;               // a quick dip through dark between views
static int s_veil_dir;             // 1 covering, -1 clearing
static int s_index = -1;
static bool s_direct, s_pending;
static const Scene* s_return;
static Peb s_edit, s_orig;
static int s_tab;
static float s_tab_t, s_yaw, s_zoom, s_t;
static float s_react_t;
static PebAnim s_react_anim;
static PebFace s_react_face;
static PebPose s_pose;
static UiConfirm s_conf;
static int s_dlg, s_dlg_card;
static char s_dlg_title[32];
static char s_toast[64];
static float s_toast_t = 9;
static float s_plate_x, s_plate_end;     // the plate beside the title
static bool s_shift = true;
static Peb s_found[MII_DB_MAX];
static int s_nfound, s_page;
static Mesh* s_stage;
static int s_hair_page;

static bool wide(void) { return UI_W > 700; }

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

static void refuse(const char* why) {
    toast(why);
    sfx_play(SFX_UI_ERROR, 0.6f, 1, 0);
}

static void react(PebAnim a, PebFace f, float dur) {
    s_react_anim = a;
    s_react_face = f;
    s_react_t = dur;
    s_pose.t = 0;
}

static void go(View v, int focus) {
    s_next_view = v;
    s_next_focus = focus;
    s_veil_dir = 1;
}

static void ask(int dlg, const char* title, const char* body, const char* yes, const char* no, const char* alt, bool danger) {
    s_dlg = dlg;
    snprintf(s_dlg_title, sizeof s_dlg_title, "%s", title);
    ui_confirm_open(&s_conf, s_dlg_title, body, yes, no, danger);
    s_conf.alt = alt;
}

static bool roster_full(void) { return g_save.roster_count >= ROSTER_MAX; }

static char s_saved[64];            // said once the card has it
static void saved_toast(const char* what) {
    if (flow_save()) { snprintf(s_saved, sizeof s_saved, "%s", what); return; }
    toast("Kept only until you quit");
    sfx_play(SFX_UI_ERROR, 0.5f, 1, 0);
}

static void settle_save(void) {
    if (!s_saved[0] || flow_saving()) return;
    bool failed = flow_save_failed();
    toast(failed ? "Couldn't save: kept until you quit" : s_saved);
    if (failed) sfx_play(SFX_UI_ERROR, 0.5f, 1, 0);
    s_saved[0] = 0;
}

// swaps unlockable parts that have not been earned for free ones; true if anything changed
static bool free_parts(Peb* p) {
    bool swapped = false;
    if (locked(UNLOCK_HAT, p->hat)) { p->hat = 0; swapped = true; }
    if (locked(UNLOCK_HAIR, p->hair)) { p->hair = 1; swapped = true; }
    if (locked(UNLOCK_OUTFIT, p->outfit)) { p->outfit = 4; swapped = true; }
    if (locked(UNLOCK_EYES, p->eyes)) { p->eyes = 0; swapped = true; }
    if (locked(UNLOCK_MOUTH, p->mouth)) { p->mouth = 0; swapped = true; }
    return swapped;
}

static void leave_editor(void) {
    if (s_direct) app_goto(s_return);
    else go(V_ROSTER, ID_CARD + (s_index >= 0 ? s_index : 0));
}

// one nobody in the roster has yet
static const char* fresh_name(u32 seed, const Peb* p) {
    for (;; seed++) {
        const char* n = peb_random_name(seed, p);
        bool taken = false;
        for (int i = 0; i < g_save.roster_count; i++) taken |= !strcmp(g_save.roster[i].name, n);
        if (!taken) return n;
    }
}

static void open_editor(int index) {
    s_index = index >= 0 && index < g_save.roster_count ? index : -1;
    if (s_index >= 0) {
        s_edit = g_save.roster[index];
    } else {
        u32 seed = (u32)(app_time() * 1000) + g_save.roster_count * 77;
        peb_random(&s_edit, seed);
        snprintf(s_edit.name, sizeof s_edit.name, "%s", fresh_name(seed, &s_edit));
        free_parts(&s_edit);
    }
    s_orig = s_edit;
    s_tab = T_BODY;
    s_tab_t = -10;
    s_yaw = s_zoom = 0;
    s_hair_page = s_edit.hair / 12;
    s_shift = s_edit.name[0] == 0;
    react(PEB_WAVE, FACE_HAPPY, 1.4f);
    go(V_EDIT, ID_TAB);
}

// a new peb that starts from one of the sample cast. their unlockable gear stays on display
// in the cast view but is swapped for free parts here, so the medals still mean something
static void open_editor_from(const Peb* src) {
    open_editor(-1);
    s_edit = *src;
    if (free_parts(&s_edit)) toast("Locked items swapped out");
    s_orig = s_edit;
    s_hair_page = s_edit.hair / 12;
    s_shift = false;
}

static void save_edit(void) {
    bool made = s_index < 0;
    if (made) {
        if (roster_full()) { refuse("No room for another Peb"); return; }
        s_index = g_save.roster_count++;
        g_save.trophies[s_index] = 0;
    }
    for (int n = (int)strlen(s_edit.name); n > 0 && s_edit.name[n - 1] == ' ';) s_edit.name[--n] = 0;
    if (!s_edit.name[0]) snprintf(s_edit.name, sizeof s_edit.name, "%s", fresh_name(s_index * 13 + 5, &s_edit));
    g_save.roster[s_index] = s_edit;
    if (made) flow_made_peb(s_index, su_pad()->chan);
    sfx_play(SFX_UI_CONFIRM, 0.8f, 1, 0);
    test_log("studio: saved slot %d (%s)", s_index, s_edit.name);
    saved_toast("Saved");
    leave_editor();
}

static void delete_card(int i) {
    if (i < 0 || i >= g_save.roster_count) return;
    for (int k = i; k + 1 < g_save.roster_count; k++) {
        g_save.roster[k] = g_save.roster[k + 1];
        g_save.trophies[k] = g_save.trophies[k + 1];
    }
    // the next peb made in this slot starts without somebody else's trophies
    g_save.trophies[--g_save.roster_count] = 0;
    saved_toast("Deleted");
    su_focus(g_save.roster_count ? ID_CARD + clampi(i, 0, g_save.roster_count - 1) : ID_NEW);
}

// ------------------------------------------------------------------ 3d bits

static void light(void) {
    gfx_sun(v3(-0.4f, -0.7f, -0.6f), rgb(255, 250, 242), rgb(118, 122, 134));
    gfx_toon_ramp(rgb(150, 158, 182), rgb(255, 252, 246), 0.42f);
    gfx_fog_off();
}

// one past the last anim is the rest pose, one past the last face is the peb's own, which never blinks
#define POSE_STILL PEB_ANIM_COUNT
#define FACE_STILL FACE_COUNT

// shoes to hair fill the height, whoever is wearing it
static void full_body(const Peb* p, float x, float y, float w, float h, float yaw) {
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    float top = b.head_y + peb_crown(p) * b.head_s, half = maxf(top * 0.5f + 0.055f, 0.27f * h / maxf(w, 1)), mid = top * 0.5f;
    Camera c = {{0, mid + 0.14f, half / tanf(13 * PI_F / 180.0f)}, {0, mid, 0}, {0, 1, 0}, 26, 0.1f, 30};
    gfx_camera(&c);
    light();
    gfx_shadow_blob(v3(0, 0, 0), 0.26f, 0.45f);
    PebPose pose;
    pose_reset(&pose);
    pose.anim = POSE_STILL;
    pose.face = FACE_STILL;
    pose.look_x = 0.01f;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), yaw, v3(1, 1, 1));
    peb_draw_ex(p, &pose, m, PL_FULL, PL_FULL, DRAW_STATELESS);
    gfx_inset_end();
}

// curls, locs and thick fringes cost up to ten times plain hair, which stands in where hair is not the point
static void plain_hair(Peb* p, u32 most, int instead) {
    const Mesh* m = g_pm.hair[p->hair % PEB_HAIRS][0][PL_FULL].tint;
    if (m && m->ntris > most) p->hair = instead;
}

// aim is from the head's middle, span and side are half of what has to fit; a taller tile shows more below
typedef struct { V3 aim; float span, side, yaw; } Shot;

static void head_shot(const Peb* p, float x, float y, float w, float h, Shot s, int flags) {
    gfx_inset_begin(x, y, w, h);
    Build b;
    peb_build(p, &b);
    float half = maxf(s.span, s.side * h / maxf(w, 1)), hy = b.head_y + s.aim.y - (half - s.span), dist = half / tanf(12 * PI_F / 180.0f);
    Camera c = {{s.aim.x + dist * 0.15f, hy + 0.04f, s.aim.z + dist}, {s.aim.x, hy, s.aim.z}, {0, 1, 0}, 24, 0.05f, 20};
    gfx_camera(&c);
    light();
    PebPose pose;
    pose_reset(&pose);
    pose.anim = POSE_STILL;
    pose.face = FACE_STILL;
    pose.look_x = 0.01f;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), s.yaw, v3(1, 1, 1));
    // a bust ends at the waist: a shot wide enough to show that gets the whole peb
    peb_draw_ex(p, &pose, m, PL_FULL, PL_FULL, DRAW_STATELESS | (half < 0.4f ? DRAW_BUST : 0) | flags);
    gfx_inset_end();
}

// ------------------------------------------------------------------ chrome

// the editor and the cast cover nearly all of the island: they spend its triangles on people
static void backdrop(const char* title, const char* sub) {
    if (s_view == V_ROSTER || s_view == V_IMPORT) {
        ui_backdrop(0.95f);
    } else {
        d2_begin();
        d2_rect_grad(0, 0, UI_W, UI_H, rgb(34, 50, 78), rgb(12, 18, 32));
        d2_skew_rect_grad(UI_W * 0.30f, 0, 210, UI_H, 150, rgba(110, 180, 230, 20), rgba(110, 180, 230, 0));
        d2_skew_rect_grad(UI_W * 0.62f, 0, 70, UI_H, 150, rgba(110, 180, 230, 16), rgba(110, 180, 230, 0));
    }
    ui_header(title, sub);
    s_plate_x = UI_MX + ui_display_width(title, 30) + 52;
    s_plate_end = sub ? s_plate_x + text_width(sub, 16) + 42 : 0;
}

static void draw_toast(void) {
    if (s_toast_t > 2.2f) return;
    float e = ease_out_cubic(s_toast_t * 5), a = saturate(s_toast_t * 7) * (1 - smoothstep(1.9f, 2.2f, s_toast_t));
    float w = ui_display_width(s_toast, 21) + 52, h = 38, x = UI_W - UI_MX - w - 9, y = UI_SAFE_Y + 4;
    // on 4:3 it can take the place of the plate beside the title, never half cover it
    bool over = x - 14 < s_plate_end;
    if (over) { w = clampf(w, s_plate_end - s_plate_x, w + x - s_plate_x); x = s_plate_x; }
    else x += (1 - e) * 30;
    ui_skew_shadow(x, y, w, h, 9, a);
    d2_skew_rect(x, y, w, h, 9, ui_fade(UI_DARK, a));
    if (!over) d2_skew_rect(x - 10, y, 6, h, 9, ui_fade(UI_ACCENT, a));
    ui_display(s_toast, x + w * 0.5f + 4, y + h * 0.5f, ui_display_fit(s_toast, 21, w - 32), ALIGN_CENTER, ui_fade(WHITE, a), NO_OUTLINE);
}

static bool plate(int id, float x, float y, float w, float h, int icon, bool light_plate, bool on) {
    SuState st = su_item(id, x, y, w, h);
    ui_plate(x, y + st.press, w, h, icon, light_plate, on, st.hot, 1);
    if (st.clicked && !on) sfx_play(SFX_UI_ERROR, 0.35f, 1, 0);
    return st.fired && on;
}

static bool button(int id, float x, float y, float w, const char* label, int style, int glyph) {
    SuState st = su_item(id, x, y, w, UI_BTN_H);
    su_button(x, y, w, UI_BTN_H, &st, label, style, glyph);
    return st.clicked;
}

// ------------------------------------------------------------------ editor forms

// one tab's controls stack from the top of the panel, each group under a small caption
typedef struct { float x, y, w; } Form;
#define GROUP_GAP 13.0f
#define CAPTION_H 19.0f

static void caption(Form* f, const char* s) {
    ui_caps(s, f->x, f->y + 5, 12, ALIGN_LEFT, UI_INK_SOFT);
    f->y += CAPTION_H;
}

static int choose(int i, bool lk, float pitch) {
    if (lk) { refuse("Earn medals to unlock"); return -1; }
    sfx_play(SFX_UI_SELECT, 0.6f, pitch, 0);
    return i;
}

typedef void (*Art)(int i, float x, float y, float w, float h, bool lk);
static const GXColor LOCK_TINT = {74, 82, 100, 255};

// a grid of rendered options first..first+n-1; returns the picked index or -1
static int tiles(Form* f, int group, int first, int n, int cols, float h, int chosen, Art art, int unlock, GXColor top, GXColor bottom) {
    float gap = 6, w = (f->w - gap * (cols - 1)) / cols;
    int picked = -1, rows = (n + cols - 1) / cols;
    for (int k = 0; k < n; k++) {
        int i = first + k;
        float x = f->x + (k % cols) * (w + gap), y = f->y + (k / cols) * (h + gap), tw = w, th = h;
        bool lk = unlock >= 0 && locked((UnlockKind)unlock, i);
        SuState st = su_item(OPT(group, i), x, y, w, h);
        GXColor t0 = lk ? UI_DARK2 : top, t1 = lk ? UI_DARK : bottom;
        su_tile_begin(&x, &y, &tw, &th, &st, t0, t1);
        if (!test_get_int("studio_nothumbs", 0)) art(i, x, y, tw, th, lk);
        su_tile_end(x, y, tw, th, &st, i == chosen, lk ? progress_unlock_cost((UnlockKind)unlock, i) : 0);
        if (st.clicked) picked = choose(i, lk, 1.0f + 0.03f * (i % 5));
    }
    f->y += rows * (h + gap) - gap + GROUP_GAP;
    return picked;
}

#define STUDIO_TOP rgb(240, 244, 249)
#define STUDIO_BOTTOM rgb(205, 216, 230)

static void art_body(int i, float x, float y, float w, float h, bool lk) {
    static const char* one[PEB_BODIES] = {"Tee & shorts", "Polo & chinos", "Track suit", "Zip jacket"};
    static const char* two[PEB_BODIES] = {"Tee &\nshorts", "Polo &\nchinos", "Track\nsuit", "Zip\njacket"};
    Peb p = s_edit;
    p.body = i;
    float foot = wide() ? 26 : 38;
    full_body(&p, x + 2, y + 2, w - 4, h - foot - 2, 0.3f + 0.16f * sinf(s_t * 0.8f + i * 1.9f));
    d2_rrect(x, y + h - foot, w, foot, 5, rgba(255, 255, 255, 215));
    text_draw(wide() ? one[i] : two[i], x + w * 0.5f, y + h - foot * 0.5f - (wide() ? 0 : 7), 13, ALIGN_CENTER, UI_INK, NO_OUTLINE);
}

static void art_hair(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.hair = i;
    p.hat = 0;
    head_shot(&p, x + 1, y + 1, w - 2, h - 2, (Shot){{0, 0.03f, 0}, 0.22f, 0.18f, 0.04f}, lk ? DRAW_SILHOUETTE : 0);
}

static void art_hat(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.hat = i;
    plain_hair(&p, 2500, 5);
    head_shot(&p, x + 1, y + 1, w - 2, h - 2, (Shot){{0, 0.065f, 0}, 0.285f, i == 3 ? 0.265f : 0.196f, 0.04f}, lk ? DRAW_SILHOUETTE : 0);
}

static void art_glasses(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.glasses = i;
    p.extra &= ~PEB_EXTRA_GLASSES;
    p.hat = 0;
    plain_hair(&p, 2500, 5);
    head_shot(&p, x + 1, y + 1, w - 2, h - 2, (Shot){{0, 0.01f, 0}, 0.2f, 0.158f, 0.04f}, 0);
}

static void art_beard(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.facial_hair = i;
    p.extra &= ~(PEB_EXTRA_MUSTACHE | PEB_EXTRA_BEARD | PEB_EXTRA_STUBBLE);
    p.hat = p.glasses = 0;
    p.extra &= ~PEB_EXTRA_GLASSES;
    plain_hair(&p, 900, 1);
    head_shot(&p, x + 1, y + 1, w - 2, h - 2, (Shot){{0, -0.045f, 0}, 0.13f, 0.12f, 0.04f}, 0);
}

// the bare middle of the face, turned so the bridge and tip read against the cheek
static void art_nose(int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    p.nose = i;
    p.nose_y = 0;
    p.hair = p.hat = p.glasses = p.facial_hair = 0;
    p.extra &= PEB_EXTRA_FRECKLES | PEB_EXTRA_BLUSH;
    head_shot(&p, x + 1, y + 1, w - 2, h - 2, (Shot){{0.066f, -0.022f, 0.09f}, 0.066f, 0.055f, 0.46f}, 0);
}

// eyes, brows and mouths on the peb's own skin, edge to edge and without the player's placement
static void art_part(int kind, int i, float x, float y, float w, float h, bool lk) {
    Peb p = s_edit;
    if (kind == 0) p.eyes = i;
    else if (kind == 1) p.brows = i;
    else p.mouth = i;
    p.eye_y = p.eye_tilt = p.eye_size = p.brow_y = p.brow_tilt = p.brow_size = 0;
    p.eye_gap = p.brow_gap = -7;   // the pair moves together so it can be shown larger
    p.mouth_y = p.mouth_size = 0;
    GXColor tint = lk ? LOCK_TINT : WHITE, skin = peb_skin(&p);
    GXColor ground = rgb((u8)(skin.r * tint.r / 255), (u8)(skin.g * tint.g / 255), (u8)(skin.b * tint.b / 255));
    d2_rrect(x, y, w, h, 5, ground);
    // the art is twice as wide as tall: fit its features to the width, full lips included
    float iw = kind == 2 ? minf(maxf(w * 1.1f, h * 1.7f), (w - 8) * 1.7f) : maxf(w, h * 1.3f), ih = iw * 0.5f;
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    GX_SetScissor((u32)((x + 4) * sx), (u32)((y + 1) * sy), (u32)((w - 8) * sx), (u32)((h - 2) * sy));
    face_icon_draw(kind, &p, x + (w - iw) * 0.5f, y + (h - ih) * 0.5f, iw, ih, tint);
    GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    // a little light from above gives the flat skin a surface
    d2_rrect_grad(x, y, w, h, 5, rgba(255, 255, 255, lk ? 10 : 34), rgba(40, 16, 8, 26));
}
static void art_eyes(int i, float x, float y, float w, float h, bool lk) { art_part(0, i, x, y, w, h, lk); }
static void art_brows(int i, float x, float y, float w, float h, bool lk) { art_part(1, i, x, y, w, h, lk); }
static void art_mouth(int i, float x, float y, float w, float h, bool lk) { art_part(2, i, x, y, w, h, lk); }

// rows of color swatches on one even pitch; returns the picked index
static int swatches(Form* f, int group, const GXColor* pal, int n, int cols, float d, int chosen, int unlock) {
    float pitch = cols > 1 ? (f->w - d) / (cols - 1) : 0, gap = 9;
    int picked = -1, rows = (n + cols - 1) / cols;
    for (int i = 0; i < n; i++) {
        float x = f->x + (i % cols) * pitch, y = f->y + (i / cols) * (d + gap), cx = x + d * 0.5f, cy = y + d * 0.5f;
        bool lk = unlock >= 0 && locked((UnlockKind)unlock, i);
        SuState st = su_item(OPT(group, i), x - 2, y - 2, d + 4, d + 4);
        float r = d * 0.5f - 2 - st.press;
        d2_circle(cx, cy + 1.5f, r + 2, rgba(10, 24, 50, 44));
        if (i == chosen) d2_circle(cx, cy, r + 4.5f, UI_ACCENT);
        else if (st.hot > 0.02f) d2_circle(cx, cy, r + 4.5f, with_alpha(UI_ACCENT, st.hot * 0.6f));
        d2_circle(cx, cy, r + 2, WHITE);
        d2_circle_grad_at(cx, cy, r, cx, cy - r * 0.35f, color_scale(pal[i], 1.08f), pal[i]);
        if (i == chosen && st.hot > 0.02f) d2_ring(cx, cy, r + 7, 2, 0, TAU_F, with_alpha(UI_ACCENT, st.hot * 0.6f));
        if (lk) {
            // the star cost stands in for the colour until it is earned
            char c[12];
            snprintf(c, sizeof c, "%d", progress_unlock_cost((UnlockKind)unlock, i));
            d2_circle(cx, cy, r, rgba(12, 18, 32, 190));
            d2_star(cx, cy - r * 0.32f, r * 0.42f, 0, UI_GOLD);
            ui_display(c, cx, cy + r * 0.42f, r * 0.9f, ALIGN_CENTER, WHITE, NO_OUTLINE);
        }
        if (st.clicked) picked = choose(i, lk, 1.0f + 0.02f * i);
    }
    f->y += rows * (d + gap) - gap + GROUP_GAP;
    return picked;
}

// choice chips, cols to a row, all in one text size. on is a bit per chip; returns the pressed one
static int chips(Form* f, int group, const char* const* labels, int n, int cols, u32 on) {
    float gap = 7, h = 28, w = (f->w - gap * (cols - 1)) / cols, size = ui_row_display_fit(labels, n, 17, w - h * 0.24f - 12);
    int pressed = -1, rows = (n + cols - 1) / cols;
    for (int i = 0; i < n; i++) {
        float x = f->x + (i % cols) * (w + gap), y = f->y + (i / cols) * (h + gap);
        SuState st = su_item(OPT(group, i), x, y, w, h);
        su_chip(x, y, w, h, &st, on & (1u << i), labels[i], size);
        if (st.clicked) pressed = i;
    }
    f->y += rows * (h + gap) - gap + GROUP_GAP;
    return pressed;
}

// a labelled value between a minus and a plus, one step a press and more while held
typedef struct { const char* label; s8* v; } Step;
static void steppers(Form* f, int id, const Step* s, int n, int cols) {
    bool track = wide();
    float gap = track ? 18 : 14, h = 26, w = (f->w - gap * (cols - 1)) / cols, lw = 0;
    int rows = (n + cols - 1) / cols;
    for (int i = 0; i < n; i++) lw = maxf(lw, ui_caps_width(s[i].label, 12));
    for (int i = 0; i < n; i++) {
        float x = f->x + (i % cols) * (w + gap), y = f->y + (i / cols) * (h + 9), cy = y + h * 0.5f;
        ui_caps(s[i].label, x, cy, 12, ALIGN_LEFT, UI_INK_SOFT);
        float bw = track ? 28 : 25, x0 = x + lw + (track ? 10 : 7), x1 = x + w - bw;
        int nv = *s[i].v;
        if (plate(id + i * 2, x0, y, bw, h, UI_MINUS, false, nv > PEB_ADJ_MIN)) nv--;
        if (plate(id + i * 2 + 1, x1, y, bw, h, UI_PLUS, false, nv < PEB_ADJ_MAX)) nv++;
        if (nv != *s[i].v) {
            sfx_play(SFX_UI_SLIDE, 0.5f, 1.0f + 0.025f * nv, 0);
            *s[i].v = (s8)nv;
        }
        if (!track) {
            // too narrow for a track that says anything: the number does
            char n[8];
            snprintf(n, sizeof n, nv > 0 ? "+%d" : "%d", nv);
            text_draw(n, (x0 + bw + x1) * 0.5f, cy, 15, ALIGN_CENTER, UI_INK, NO_OUTLINE);
            continue;
        }
        float t0 = x0 + bw + 9, t1 = x1 - 9, k = (float)(nv - PEB_ADJ_MIN) / (PEB_ADJ_MAX - PEB_ADJ_MIN), mid = (t0 + t1) * 0.5f, mx = lerpf(t0, t1, k);
        d2_rrect(t0, cy - 1.5f, t1 - t0, 3, 1.5f, UI_BORDER);
        d2_rect(mid - 1, cy - 4.5f, 2, 9, UI_BORDER);
        if (fabsf(mx - mid) > 1) d2_rect(minf(mx, mid), cy - 1.5f, fabsf(mx - mid), 3, UI_ACCENT);
        d2_circle(mx, cy, 5.5f, UI_ACCENT);
        d2_circle(mx, cy, 2.5f, WHITE);
    }
    f->y += rows * (h + 9) - 9 + GROUP_GAP;
}

static void slider(Form* f, int id, const char* name, const char* lo, const char* hi, u8* v) {
    caption(f, name);
    float val = *v / 255.0f, x = f->x + 12, w = f->w - 24, y = f->y + 6, cy = y + 16;
    SuState st = su_slider(id, x, y, w, 32, &val);
    u8 nv = (u8)(val * 255 + 0.5f);
    if (nv != *v) {
        // a tick for every sixteenth of the way
        if (nv >> 4 != *v >> 4) sfx_play(SFX_UI_SLIDE, 0.4f, 0.9f + 0.3f * val, 0);
        if (s_react_t <= 0) react(PEB_IDLE, FACE_HAPPY, 0.5f);
        *v = nv;
    }
    d2_rrect(x, cy - 3, w, 6, 3, UI_BORDER);
    d2_rrect(x, cy - 3, maxf(6, w * val), 6, 3, UI_ACCENT);
    d2_rect(x + w * 0.5f - 1, cy + 7, 2, 6, UI_BORDER);
    float kx = x + w * val, r = 12 + 1.5f * st.hot;
    if (st.hot > 0.02f) d2_circle(kx, cy, r + 5, with_alpha(UI_ACCENT, 0.35f * st.hot));
    d2_circle(kx, cy + 2, r + 1, rgba(10, 24, 50, 60));
    d2_circle(kx, cy, r, WHITE);
    d2_ring(kx, cy, r - 1.5f, 3, 0, TAU_F, UI_ACCENT);
    text_draw(lo, f->x, cy + 26, 14, ALIGN_LEFT, UI_INK_SOFT, NO_OUTLINE);
    text_draw(hi, f->x + f->w, cy + 26, 14, ALIGN_RIGHT, UI_INK_SOFT, NO_OUTLINE);
    f->y = cy + 26 + 12 + GROUP_GAP;
}

static void type(char c) {
    int n = (int)strlen(s_edit.name);
    if (n >= 10 || (c == ' ' && (n == 0 || s_edit.name[n - 1] == ' '))) { sfx_play(SFX_UI_ERROR, 0.4f, 1, 0); return; }
    s_edit.name[n] = c;
    s_edit.name[n + 1] = 0;
    s_shift = c == ' ';
    sfx_play(SFX_UI_MOVE, 0.5f, 1.2f, 0);
}

static void erase(void) {
    int n = (int)strlen(s_edit.name);
    if (!n) { sfx_play(SFX_UI_ERROR, 0.4f, 1, 0); return; }
    s_edit.name[n - 1] = 0;
    s_shift = n == 1;
    sfx_play(SFX_UI_BACK, 0.4f, 1.2f, 0);
}

static void key_cap(float x, float y, float w, float h, const SuState* st, const char* label, float size, bool on) {
    float dy = st->press * 1.5f;
    d2_rrect(x, y + 2, w, h, 4, rgba(0, 16, 40, 60));
    d2_rrect_grad(x, y + dy, w, h, 4, on ? UI_ACCENT_LT : WHITE, on ? UI_ACCENT_DK : rgb(232, 236, 242));
    ui_outline(x, y + dy, w, h, 4, 1, UI_BORDER);
    if (st->hot > 0.02f) ui_outline(x - 2.5f, y + dy - 2.5f, w + 5, h + 5, 6, 3, with_alpha(UI_ACCENT, st->hot));
    ui_display(label, x + w * 0.5f, y + dy + h * 0.5f, size, ALIGN_CENTER, on ? WHITE : UI_INK, NO_OUTLINE);
}

static void form_name(Form* f, float bottom) {
    float h = 42;
    d2_rrect(f->x, f->y, f->w, h, 5, WHITE);
    ui_outline(f->x, f->y, f->w, h, 5, 2, UI_ACCENT);
    text_draw(s_edit.name, f->x + 14, f->y + h * 0.5f, 25, ALIGN_LEFT, UI_INK, NO_OUTLINE);
    if (fmodf(s_t, 1.0f) < 0.6f) d2_rect(f->x + 16 + text_width(s_edit.name, 25), f->y + 9, 2, h - 18, UI_ACCENT);
    char cnt[16];
    snprintf(cnt, sizeof cnt, "%d / 10", (int)strlen(s_edit.name));
    text_draw(cnt, f->x + f->w - 12, f->y + h * 0.5f, 14, ALIGN_RIGHT, UI_INK_SOFT, NO_OUTLINE);
    static const char* rows[3] = {"QWERTYUIOP", "ASDFGHJKL'", "ZXCVBNM-"};
    float gap = 5, top = f->y + h + 12, kw = (f->w - 9 * gap) / 10, kh = (bottom - top - 3 * gap) / 4, size = minf(22, kw * 0.75f);
    for (int r = 0; r < 3; r++) {
        int n = (int)strlen(rows[r]);
        float rx = f->x + (10 - n) * (kw + gap) * 0.5f, ky = top + r * (kh + gap);
        for (int k = 0; k < n; k++) {
            char ch = rows[r][k], lab[2] = {ch, 0};
            float kx = rx + k * (kw + gap);
            SuState st = su_item(ID_KEY + ch, kx, ky, kw, kh);
            key_cap(kx, ky, kw, kh, &st, lab, size, false);
            if (st.clicked) type(ch >= 'A' && ch <= 'Z' && !s_shift ? (char)(ch + 'a' - 'A') : ch);
        }
    }
    static const char* names[3] = {"Shift", "Space", "Delete"};
    static const int ids[3] = {ID_KEY_SHIFT, ID_KEY_SPACE, ID_KEY_DEL};
    float ky = top + 3 * (kh + gap), side = kw * 2.4f + gap, mid = f->w - 2 * side - 2 * gap, kx = f->x;
    for (int k = 0; k < 3; k++) {
        float w = k == 1 ? mid : side;
        SuState st = su_item(ids[k], kx, ky, w, kh);
        key_cap(kx, ky, w, kh, &st, names[k], minf(18, size), k == 0 && s_shift);
        if (k == 0 && st.clicked) { s_shift = !s_shift; sfx_play(SFX_UI_TOGGLE, 0.5f, 1, 0); }
        if (k == 1 && st.clicked) type(' ');
        if (k == 2 && st.fired) erase();
        kx += w + gap;
    }
}

static void tab_content(float x, float y, float w, float h) {
    Form f = {x, y, w};
    bool ws = wide();
    int pk;
    switch (s_tab) {
        case T_BODY:
            caption(&f, "Outfit");
            pk = tiles(&f, G_BODY, 0, PEB_BODIES, 4, h - 2 * CAPTION_H - GROUP_GAP - (ws ? 28 : 69), s_edit.body, art_body, -1, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) { s_edit.body = pk; react(PEB_IDLE, FACE_HAPPY, 0.9f); }
            caption(&f, "Favorite color");
            pk = swatches(&f, G_OUTFIT, PEB_OUTFIT, PEB_OUTFITS, ws ? PEB_OUTFITS : 7, ws ? 26 : 30, s_edit.outfit, UNLOCK_OUTFIT);
            if (pk >= 0) { s_edit.outfit = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            break;
        case T_SIZE:
            f.y += 24;
            slider(&f, ID_SLIDER_H, "Height", "Short", "Tall", &s_edit.height);
            f.y += 24;
            slider(&f, ID_SLIDER_W, "Build", "Slim", "Broad", &s_edit.width);
            break;
        case T_FACE: {
            caption(&f, "Skin tone");
            pk = swatches(&f, G_SKIN, PEB_SKIN, PEB_SKINS, PEB_SKINS, ws ? 34 : 28, s_edit.skin, -1);
            if (pk >= 0) { s_edit.skin = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            static const char* shapes[PEB_FACES] = {"Oval", "Round", "Long", "Square"};
            caption(&f, "Face shape");
            pk = chips(&f, G_SHAPE, shapes, PEB_FACES, PEB_FACES, 1u << peb_face_shape(&s_edit));
            if (pk >= 0) { s_edit.face = choose(pk, false, 1.0f + 0.02f * pk); react(PEB_IDLE, FACE_HAPPY, 0.6f); }
            caption(&f, "Nose");
            pk = tiles(&f, G_NOSE, 0, PEB_NOSES, 4, (h - (ws ? 190 : 184)) * 0.5f, peb_nose_style(&s_edit), art_nose, -1, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) { s_edit.nose = pk; react(PEB_IDLE, FACE_AUTO, 0.5f); }
            Step v[2] = {{"Height", &s_edit.nose_y}, {"Size", &s_edit.nose_size}};
            steppers(&f, ID_ADJ + 24, v, 2, 2);
            break;
        }
        case T_EYES: {
            pk = tiles(&f, G_EYES, 0, PEB_EYES, 4, (h - 134) * 0.25f, s_edit.eyes, art_eyes, UNLOCK_EYES, WHITE, WHITE);
            if (pk >= 0) { s_edit.eyes = pk; react(PEB_IDLE, FACE_SURPRISED, 0.6f); }
            static const GXColor IRIS[PEB_EYE_COLORS] = {{146, 98, 66, 255}, {104, 70, 50, 255}, {156, 126, 72, 255}, {112, 138, 90, 255},
                                                         {104, 138, 170, 255}, {134, 142, 150, 255}, {178, 124, 58, 255}, {66, 50, 44, 255}};
            pk = swatches(&f, G_EYEC, IRIS, PEB_EYE_COLORS, PEB_EYE_COLORS, 26, s_edit.eye_color, -1);
            if (pk >= 0) { s_edit.eye_color = (u8)pk; react(PEB_IDLE, FACE_SURPRISED, 0.5f); }
            Step v[4] = {{"Height", &s_edit.eye_y}, {"Gap", &s_edit.eye_gap}, {"Size", &s_edit.eye_size}, {"Tilt", &s_edit.eye_tilt}};
            f.y += 3;
            steppers(&f, ID_ADJ, v, 4, 2);
            break;
        }
        case T_BROWS: {
            pk = tiles(&f, G_BROWS, 0, PEB_BROWS, 4, (h - 92) / 3, s_edit.brows, art_brows, -1, WHITE, WHITE);
            if (pk >= 0) { s_edit.brows = pk; react(PEB_IDLE, FACE_DETERMINED, 0.7f); }
            Step v[4] = {{"Height", &s_edit.brow_y}, {"Gap", &s_edit.brow_gap}, {"Size", &s_edit.brow_size}, {"Tilt", &s_edit.brow_tilt}};
            f.y += 6;
            steppers(&f, ID_ADJ + 8, v, 4, 2);
            break;
        }
        case T_MOUTH: {
            pk = tiles(&f, G_MOUTH, 0, PEB_MOUTHS, 4, (h - 57) / 3, s_edit.mouth, art_mouth, UNLOCK_MOUTH, WHITE, WHITE);
            if (pk >= 0) { s_edit.mouth = pk; react(PEB_IDLE, FACE_AUTO, 0.6f); }
            Step v[2] = {{"Height", &s_edit.mouth_y}, {"Size", &s_edit.mouth_size}};
            f.y += 6;
            steppers(&f, ID_ADJ + 16, v, 2, 2);
            break;
        }
        case T_HAIR: {
            // twelve styles a page, the pager on the caption's line
            int pages = (PEB_HAIRS + 11) / 12, first = s_hair_page * 12, n = PEB_HAIRS - first < 12 ? PEB_HAIRS - first : 12;
            char pg[16];
            snprintf(pg, sizeof pg, "%d / %d", s_hair_page + 1, pages);
            ui_caps("Style", f.x, f.y + 12, 12, ALIGN_LEFT, UI_INK_SOFT);
            text_draw(pg, f.x + f.w - 58, f.y + 12, 15, ALIGN_CENTER, UI_INK, NO_OUTLINE);
            if (plate(ID_HAIR_PREV, f.x + f.w - 116, f.y, 30, 24, UI_PREV, false, true)) { s_hair_page = (s_hair_page + pages - 1) % pages; sfx_play(SFX_UI_CAROUSEL, 0.5f, 0.96f, 0); }
            if (plate(ID_HAIR_NEXT, f.x + f.w - 30, f.y, 30, 24, UI_NEXT, false, true)) { s_hair_page = (s_hair_page + 1) % pages; sfx_play(SFX_UI_CAROUSEL, 0.5f, 1.04f, 0); }
            f.y += 32;
            pk = tiles(&f, G_HAIR, first, n, ws ? 6 : 4, ws ? (h - 85) * 0.5f : (h - 83) / 3, s_edit.hair, art_hair, UNLOCK_HAIR, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) { s_edit.hair = pk; react(PEB_IDLE, FACE_HAPPY, 1.2f); }
            pk = swatches(&f, G_HAIRC, PEB_HAIR_RGB, PEB_HAIR_COLORS, PEB_HAIR_COLORS, ws ? 32 : 24, s_edit.hair_color, -1);
            if (pk >= 0) { s_edit.hair_color = pk; react(PEB_IDLE, FACE_HAPPY, 0.8f); }
            break;
        }
        case T_EXTRAS: {
            int beard = peb_facial_hair(&s_edit);
            if (!beard && (s_edit.extra & PEB_EXTRA_STUBBLE)) beard = 3;
            caption(&f, "Glasses");
            pk = tiles(&f, G_GLASSES, 0, PEB_GLASSES, 6, ws ? (h - 113) * 0.5f : 52, peb_glasses(&s_edit), art_glasses, -1, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) { s_edit.glasses = (u8)pk; s_edit.extra &= ~PEB_EXTRA_GLASSES; react(PEB_IDLE, FACE_WINK, 0.8f); }
            caption(&f, "Facial hair");
            pk = tiles(&f, G_BEARD, 0, PEB_FACIAL_HAIRS, ws ? 8 : 4, ws ? (h - 113) * 0.5f : (h - 188) * 0.5f, beard, art_beard, -1, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) {
                s_edit.facial_hair = (u8)pk;
                s_edit.extra &= ~(PEB_EXTRA_MUSTACHE | PEB_EXTRA_BEARD | PEB_EXTRA_STUBBLE);
                react(PEB_IDLE, FACE_WINK, 0.8f);
            }
            static const char* tn[5] = {"Blush", "Freckles", "Age lines", "Mole", "Earrings"};
            static const u8 bit[5] = {PEB_EXTRA_BLUSH, PEB_EXTRA_FRECKLES, PEB_EXTRA_LINES, PEB_FLAG_MOLE, PEB_FLAG_EARRINGS};
            u32 on = 0;
            for (int i = 0; i < 5; i++) if ((i < 3 ? s_edit.extra : s_edit.flags) & bit[i]) on |= 1u << i;
            if (ws) caption(&f, "Details");
            pk = chips(&f, G_TOGGLE, tn, 5, ws ? 5 : 3, on);
            if (pk >= 0) {
                if (pk < 3) s_edit.extra ^= bit[pk];
                else s_edit.flags ^= bit[pk];
                sfx_play(SFX_UI_TOGGLE, 0.6f, on & (1u << pk) ? 0.9f : 1.1f, 0);
                react(PEB_IDLE, FACE_WINK, 0.8f);
            }
            break;
        }
        case T_HAT:
            pk = ws ? tiles(&f, G_HAT, 0, PEB_HATS, 5, (h - 6) / 2, s_edit.hat, art_hat, UNLOCK_HAT, STUDIO_TOP, STUDIO_BOTTOM)
                    : tiles(&f, G_HAT, 0, PEB_HATS, 4, (h - 12) / 3, s_edit.hat, art_hat, UNLOCK_HAT, STUDIO_TOP, STUDIO_BOTTOM);
            if (pk >= 0) { s_edit.hat = pk; react(PEB_IDLE, FACE_HAPPY, 1.2f); }
            break;
        case T_NAME: form_name(&f, y + h); break;
    }
}

// ------------------------------------------------------------------ the editor

static void preview(float x, float y, float w, float h) {
    // drag to turn; the eyes follow the pointer
    SuState st = su_zone(ID_PREVIEW, x, y, w, h);
    const SuPad* in = su_pad();
    if (st.held) s_yaw += in->vx * 0.012f;
    ui_panel(x, y, w, h, UI_R, 1);
    d2_rrect_grad(x + 1, y + 1, w - 2, h - 2, UI_R - 1, rgb(244, 247, 251), rgb(204, 216, 231));
    // the tabs above the shoulders bring the camera in to the face
    s_zoom = approach(s_zoom, s_tab >= T_FACE && s_tab <= T_HAT ? 1 : 0, 6);
    Build b;
    peb_build(&s_edit, &b);
    float half = tanf(14 * PI_F / 180.0f), aspect = minf(1, w / h);
    float near = (s_tab == T_HAT ? 0.29f : 0.225f) / (half * aspect), far = maxf(3.05f, 0.42f / (half * aspect));
    static float s_near;
    s_near = s_zoom < 0.02f ? near : approach(s_near, near, 6);
    s_pose.anim = s_react_t > 0 ? s_react_anim : PEB_IDLE;
    s_pose.face = s_react_t > 0 ? s_react_face : FACE_AUTO;
    s_pose.look_x = s_pose.look_y = 0;
    if (in->valid && su_by_pointer()) {
        s_pose.look_x = clampf((in->x - x - w * 0.5f) / 260.0f, -1, 1);
        s_pose.look_y = clampf((y + h * lerpf(0.25f, 0.45f, s_zoom) - in->y) / 200.0f, -1, 1);
        if (s_pose.look_x == 0 && s_pose.look_y == 0) s_pose.look_x = 0.01f;
    }
    if (!test_get_int("studio_nopreview", 0)) {
        gfx_inset_begin(x + 2, y + 2, w - 4, h - 4);
        float dist = lerpf(far, s_near, s_zoom), ty = lerpf(0.53f, b.head_y - 0.015f, s_zoom);
        Camera c = {{0, ty + lerpf(0.17f, 0.02f, s_zoom), dist}, {0, ty, 0}, {0, 1, 0}, 28, 0.1f, 30};
        gfx_camera(&c);
        light();
        Mtx m;
        float r = minf(0.5f, 0.9f * far * half * aspect);
        mtx_trs(m, v3(0, -0.012f, 0), 0, v3(r, 0.012f, r));
        gfx_draw_soft(s_stage, m, rgb(250, 251, 253));
        gfx_shadow_blob(v3(0, 0, 0), 0.3f, 0.5f);
        mtx_trs(m, v3(0, 0, 0), s_yaw + 0.05f * sinf(s_t * 0.6f), v3(1, 1, 1));
        peb_draw_ex(&s_edit, &s_pose, m, PL_HERO, PL_HERO, 0);
        gfx_inset_end();
    }
    const char* hint = su_by_pointer() ? "Drag to turn" : "[1] [2] Turn";
    float hw = hud_glyph_text_width(hint, 14);
    d2_rrect(x + (w - hw) * 0.5f - 10, y + h - 30, hw + 20, 22, 4, rgba(255, 255, 255, 235));
    hud_glyph_text(hint, x + w * 0.5f, y + h - 19, 14, ALIGN_CENTER, UI_INK_SOFT, NO_OUTLINE);
}

// the tabs run down the left of the form as angled bars, the open one points at it
static void rail(float x, float y, float w, float h) {
    float gap = 3, th = (h - (T_COUNT - 1) * gap) / T_COUNT, sk = th * 0.24f, bw = w - sk, size = ui_row_display_fit(TAB_NAMES, T_COUNT, 18, bw - 14);
    for (int i = 0; i < T_COUNT; i++) {
        float ty = y + i * (th + gap);
        SuState st = su_item(ID_TAB + i, x, ty, w, th);
        bool on = i == s_tab;
        ui_slab_focus(x, ty, bw, th, sk, st.hot);
        if (on) {
            d2_skew_rect_grad(x, ty, bw, th, sk, UI_ACCENT_LT, UI_ACCENT_DK);
            d2_tri(x + w + 1, ty + th * 0.5f - 5, x + w + 7, ty + th * 0.5f, x + w + 1, ty + th * 0.5f + 5, UI_ACCENT);
        } else {
            d2_skew_rect_grad(x, ty, bw, th, sk, rgb(56, 70, 96), rgb(38, 49, 70));
        }
        ui_display(TAB_NAMES[i], x + sk + 9, ty + th * 0.5f, size, ALIGN_LEFT, on ? WHITE : rgb(214, 224, 238), NO_OUTLINE);
        if (st.clicked && !on) {
            s_tab = i;
            s_tab_t = s_t;
            sfx_play(SFX_UI_SELECT, 0.5f, 1.15f, 0);
        }
    }
}

static void draw_editor(void) {
    backdrop("Peb Studio", s_edit.name[0] ? s_edit.name : "New Peb");
    bool ws = wide();
    float by = UI_BOTTOM - UI_BTN_H, y = UI_TOP, h = by - 12 - y, gap = ws ? 12 : 9;
    float pw = ws ? 236 : 168, rx = UI_MX + pw + gap, rw = ws ? 94 : 76, cx = rx + rw + gap + 2, cw = UI_W - UI_MX - cx, pad = ws ? 16 : 13;
    preview(UI_MX, y, pw, h);
    ui_panel(cx, y, cw, h, UI_R, 1);
    tab_content(cx + pad, y + pad, cw - 2 * pad, h - 2 * pad);
    // a new tab dissolves in over the bare panel
    float k = 1 - ease_out_cubic(saturate((s_t - s_tab_t) / 0.16f));
    if (k > 0.01f) d2_rrect(cx + 1, y + 1, cw - 2, h - 2, UI_R - 1, rgba(250, 251, 252, (u8)(255 * k)));
    // after the form, so that a tab and its form change on the same frame
    rail(rx, y, rw, h);

    if (button(ID_RANDOM, UI_MX, by, pw, "Randomize", UI_SECONDARY, -1)) {
        char keep[sizeof s_edit.name];
        memcpy(keep, s_edit.name, sizeof keep);
        peb_random(&s_edit, (u32)(app_time() * 977) + 31);
        memcpy(s_edit.name, keep, sizeof keep);
        free_parts(&s_edit);
        sfx_play(SFX_UI_SELECT, 0.7f, 1.2f, 0);
        react(PEB_CHEER, FACE_GRIN, 1.1f);
    }
    float bw = (UI_W - UI_MX - rx - gap) * 0.5f;
    bool cancel = button(ID_CANCEL, rx, by, bw, "Cancel", UI_SECONDARY, BTN_GLYPH_B);
    if (button(ID_SAVE, rx + bw + gap, by, bw, "Save", UI_PRIMARY, -1)) { save_edit(); return; }
    if (cancel || su_pressed(BTN_B | BTN_HOME)) {
        if (memcmp(&s_edit, &s_orig, sizeof s_edit)) {
            ask(DLG_DISCARD, "Discard your changes?", "Everything you changed on this Peb will be lost.", "Discard", "Keep Editing", NULL, true);
        } else {
            sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
            leave_editor();
        }
    }
}

// ------------------------------------------------------------------ people: roster, cast, import

typedef struct { int cols, rows; float w, h; } Grid;
#define GRID_GAP 12.0f

static Grid grid_of(int cols, int rows) {
    Grid g = {cols, rows, (UI_W - 2 * UI_MX - GRID_GAP * (cols - 1)) / cols, 0};
    g.h = minf(151, (UI_BOTTOM - UI_BTN_H - 12 - UI_TOP - GRID_GAP * (rows - 1)) / rows);
    return g;
}
static float grid_x(const Grid* g, int k) { return UI_MX + (k % g->cols) * (g->w + GRID_GAP); }
static float grid_y(const Grid* g, int k) { return UI_TOP + (k / g->cols) * (g->h + GRID_GAP); }

// one person on a card: portrait on their favorite color, name, and a line about them if there is one
static bool person(int id, const Grid* g, int k, const Peb* p, const char* name, const char* line, float size, bool chosen) {
    float x = grid_x(g, k), y = grid_y(g, k), w = g->w, h = g->h;
    SuState st = su_item(id, x, y, w, h);
    su_tile_begin(&x, &y, &w, &h, &st, WHITE, rgb(238, 241, 246));
    float foot = line ? 44 : 28, pw = w - 8, ph = h - foot - 4;
    GXColor fav = peb_favorite_color(p);
    d2_rrect_grad(x + 4, y + 4, pw, ph, 3, color_lerp(ui_lighten(fav, 0.35f), rgb(170, 184, 204), 0.15f), color_lerp(ui_darken(fav, 0.12f), rgb(120, 136, 160), 0.2f));
    peb_portrait(p, st.hot > 0.5f ? FACE_HAPPY : FACE_AUTO, x + 4, y + 4, pw, ph, s_t + k * 0.7f);
    ui_display(name, x + w * 0.5f, y + h - (line ? 31 : 14), size, ALIGN_CENTER, UI_INK, NO_OUTLINE);
    if (line) text_draw(line, x + w * 0.5f, y + h - 13, 13, ALIGN_CENTER, UI_INK_SOFT, NO_OUTLINE);
    su_tile_end(x, y, w, h, &st, chosen, 0);
    return st.clicked;
}

static void draw_roster(void) {
    char sub[32];
    snprintf(sub, sizeof sub, "%d of %d Pebs", g_save.roster_count, ROSTER_MAX);
    backdrop("Peb Studio", sub);
    int have = g_save.roster_count, n = have + !roster_full(), cols = wide() ? 6 : 4;
    Grid g = grid_of(cols, n > cols * 2 ? 3 : 2);
    const char* names[ROSTER_MAX];
    for (int i = 0; i < have; i++) names[i] = g_save.roster[i].name;
    float size = ui_row_display_fit(names, have, 20, g.w - 16);
    for (int i = 0; i < have; i++) {
        if (person(ID_CARD + i, &g, i, &g_save.roster[i], names[i], NULL, size, false)) {
            s_dlg_card = i;
            ask(DLG_CARD, names[i], "What would you like to do with this Peb?", "Edit", "Cancel", "Delete", false);
        }
        if (g_save.trophies[i]) {
            char tr[12];
            snprintf(tr, sizeof tr, "%d", g_save.trophies[i]);
            float tw = ui_display_width(tr, 16) + 32, tx = grid_x(&g, i) + g.w - tw - 5, ty = grid_y(&g, i) + 9;
            d2_skew_rect(tx, ty, tw, 21, 5, rgba(14, 22, 36, 215));
            ui_trophy(tx + 15, ty + 10.5f, 17, 1);
            ui_display(tr, tx + 26, ty + 10.5f, 16, ALIGN_LEFT, WHITE, NO_OUTLINE);
        }
    }
    if (!roster_full()) {
        float x = grid_x(&g, have), y = grid_y(&g, have), w = g.w, h = g.h, cx = x + w * 0.5f, cy = y + (h - 28) * 0.5f + 4;
        SuState st = su_item(ID_NEW, x, y, w, h);
        d2_rrect(x, y, w, h, 5, color_lerp(rgba(14, 22, 36, 200), UI_ACCENT, st.hot));
        ui_outline(x, y, w, h, 5, 1.5f, rgba(255, 255, 255, 130));
        ui_focus_ring(x, y, w, h, 5, st.hot);
        d2_rect(cx - 13, cy - 2, 26, 4, WHITE);
        d2_rect(cx - 2, cy - 13, 4, 26, WHITE);
        ui_display("New Peb", cx, y + h - 14, 20, ALIGN_CENTER, WHITE, NO_OUTLINE);
        if (st.clicked) { sfx_play(SFX_UI_SELECT, 0.6f, 1, 0); open_editor(-1); }
    }
    float by = UI_BOTTOM - UI_BTN_H, bw = wide() ? 220 : 204;
    bool back = button(ID_BACK, UI_MX, by, 134, "Back", UI_SECONDARY, BTN_GLYPH_B);
    if (button(ID_CAST_BTN, UI_W - UI_MX - 2 * bw - 13, by, bw, "Guest Cast", UI_SECONDARY, -1)) {
        sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
        s_page = 0;
        go(V_CAST, ID_CAST_CARD);
    }
    if (button(ID_IMPORT, UI_W - UI_MX - bw, by, bw, "Import from Wii", UI_SECONDARY, -1)) {
        sfx_play(SFX_UI_SELECT, 0.6f, 1, 0);
        s_nfound = mii_import_from_wii(s_found, ARRAY_LEN(s_found));
        s_page = 0;
        go(V_IMPORT, s_nfound ? ID_FOUND : ID_BACK);
    }
    if (back || su_pressed(BTN_B | BTN_HOME)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(s_return);
    }
}

// the bottom row of a paged list: back on the left, the pager on the right. true to go back
static bool list_footer(int pages, int first_id) {
    float by = UI_BOTTOM - UI_BTN_H, w = 46, mid = 126, x1 = UI_W - UI_MX - w, x0 = x1 - mid - w;
    bool back = button(ID_BACK, UI_MX, by, 134, "Back", UI_SECONDARY, BTN_GLYPH_B);
    if (pages > 1) {
        char pg[32];
        snprintf(pg, sizeof pg, "Page %d of %d", s_page + 1, pages);
        d2_skew_rect(x0 + w + 5, by + 6, mid - 16, UI_BTN_H - 12, 6, rgba(14, 22, 36, 205));
        text_draw(pg, x0 + w + mid * 0.5f, by + UI_BTN_H * 0.5f, 15, ALIGN_CENTER, WHITE, NO_OUTLINE);
        int d = 0;
        if (plate(ID_PAGE_PREV, x0, by, w, UI_BTN_H, UI_PREV, true, s_page > 0)) d = -1;
        if (plate(ID_PAGE_NEXT, x1, by, w, UI_BTN_H, UI_NEXT, true, s_page < pages - 1)) d = 1;
        if (su_pressed(BTN_MINUS) && s_page > 0) d = -1;
        if (su_pressed(BTN_PLUS) && s_page < pages - 1) d = 1;
        if (d) {
            s_page += d;
            sfx_play(SFX_UI_CAROUSEL, 0.6f, d > 0 ? 1.05f : 0.95f, 0);
            // the last page may be shorter than the card the d-pad was on
            if (!su_by_pointer() && su_focused() >= first_id && su_focused() < first_id + 20) su_focus(first_id);
        }
    }
    if (back || su_pressed(BTN_B | BTN_HOME)) { sfx_play(SFX_UI_BACK, 0.6f, 1, 0); return true; }
    return false;
}

static void draw_cast(void) {
    int n = peb_sample_count(), cols = wide() ? 6 : 4, per = cols * 2, pages = (n + per - 1) / per;
    char sub[40];
    snprintf(sub, sizeof sub, "%d everyday people", n);
    backdrop("Guest Cast", sub);
    Grid g = grid_of(cols, 2);
    for (int k = 0; k < per && s_page * per + k < n; k++) {
        int i = s_page * per + k;
        const Peb* p = peb_sample(i);
        if (!person(ID_CAST_CARD + k, &g, k, p, p->name, peb_sample_role(i), 20, false)) continue;
        if (roster_full()) refuse("No room for another Peb");
        else { sfx_play(SFX_UI_SELECT, 0.7f, 1.05f, 0); open_editor_from(p); }
    }
    if (list_footer(pages, ID_CAST_CARD)) go(V_ROSTER, ID_CAST_BTN);
}

static bool in_roster(const Peb* p) {
    for (int i = 0; i < g_save.roster_count; i++) if (!memcmp(&g_save.roster[i], p, sizeof *p)) return true;
    return false;
}

// why there is nobody to import, and what helps
static void draw_no_miis(void) {
    static const char* const SAY[3][3] = {
        {"No Miis on this Wii yet", "Make some in the Mii Channel, then come back.", "Or put an exported RFL_DB.dat in the pebble folder on your card or drive."},
        {"This Wii's Miis can't be read", "The console doesn't share them with this app.", "Put an exported RFL_DB.dat in the pebble folder on your card or drive."},
        {"The Mii data is damaged", "RFL_DB.dat is cut off or was changed.", "Export it again into the pebble folder on your card or drive."},
    };
    MiiDbStatus st = mii_last_status();
    const char* const* say = SAY[st == MII_DB_OK || st == MII_DB_MISSING ? 0 : st == MII_DB_DENIED || st == MII_DB_UNREADABLE ? 1 : 2];
    float w = 520, h = 136, x = UI_W * 0.5f - w * 0.5f, y = 170, cx = x + w * 0.5f + 2;
    ui_panel(x, y, w, h, UI_R, 1);
    d2_rect(x, y, 5, h, UI_ACCENT);
    ui_display(say[0], cx, y + 42, ui_display_fit(say[0], 30, w - 40), ALIGN_CENTER, UI_INK, NO_OUTLINE);
    text_draw(say[1], cx, y + 78, 17, ALIGN_CENTER, UI_INK_SOFT, NO_OUTLINE);
    text_draw(say[2], cx, y + 104, 15, ALIGN_CENTER, UI_INK_SOFT, NO_OUTLINE);
}

static void draw_import(void) {
    int cols = wide() ? 6 : 4, per = cols * 2, pages = (s_nfound + per - 1) / per;
    char sub[48];
    if (s_nfound) snprintf(sub, sizeof sub, "%d Mii%s found", s_nfound, s_nfound == 1 ? "" : "s");
    else snprintf(sub, sizeof sub, "From this Wii, an SD card or a USB drive");
    backdrop("Import from Wii", sub);
    if (!s_nfound) draw_no_miis();
    Grid g = grid_of(cols, 2);
    const char* names[12];
    int first = s_page * per, shown = s_nfound - first < per ? s_nfound - first : per;
    for (int k = 0; k < shown; k++) names[k] = s_found[first + k].name;
    float size = ui_row_display_fit(names, shown, 20, g.w - 16);
    for (int k = 0; k < shown; k++) {
        const Peb* p = &s_found[first + k];
        bool added = in_roster(p);
        if (!person(ID_FOUND + k, &g, k, p, names[k], NULL, size, added)) continue;
        if (added) {
            refuse("You already have this Peb");
        } else if (roster_full()) {
            refuse("No room for another Peb");
        } else {
            g_save.trophies[g_save.roster_count] = 0;
            g_save.roster[g_save.roster_count++] = *p;
            flow_made_peb(g_save.roster_count - 1, su_pad()->chan);
            char b[24];
            snprintf(b, sizeof b, "Added %.10s", p->name);
            sfx_play(SFX_UI_SELECT, 0.7f, 1.1f, 0);
            saved_toast(b);
        }
    }
    if (list_footer(pages, ID_FOUND)) go(V_ROSTER, ID_IMPORT);
}

// ------------------------------------------------------------------ autotest bot

typedef enum { B_WAIT, B_CLICK, B_SHOT, B_DRAG, B_FN, B_DPAD, B_CLICKDYN } BotOp;
typedef struct { BotOp op; int id; float a; const char* s; } StepOp;

static int s_step;
static float s_bt;
static int s_bphase;
static float s_bx = 400, s_by = 240, s_fx, s_fy;
static int s_saved_count, s_dyn_id, s_focus_before;
static Peb s_saved1;

static void fn_check(int which);

// dialog answers, by the shared dialog's own targets
enum { DLG_YES = -1, DLG_NO = -2, DLG_ALT = -3 };

static const StepOp BOT_MAIN[] = {
    {B_WAIT, 0, 0.9f, 0}, {B_SHOT, 0, 0, "roster"},
    {B_FN, 0, 12, 0}, {B_DPAD, BTN_RIGHT, 0, 0}, {B_FN, 0, 0, 0},
    {B_CLICK, ID_CARD + 0, 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "card_menu"}, {B_CLICK, DLG_YES, 0, 0},
    {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "tab_body"}, {B_CLICK, OPT(G_BODY, 2), 0, 0}, {B_CLICK, OPT(G_OUTFIT, 5), 0, 0},
    {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "body_changed"},
    {B_CLICK, ID_TAB + T_SIZE, 0, 0}, {B_DRAG, ID_SLIDER_H, 0.85f, 0}, {B_DRAG, ID_SLIDER_W, 0.25f, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "tab_size"},
    {B_CLICK, ID_TAB + T_FACE, 0, 0}, {B_CLICK, OPT(G_SKIN, 5), 0, 0}, {B_CLICK, ID_ADJ + 25, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_face"},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_EYES, 3), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_eyes"},
    {B_CLICK, ID_TAB + T_BROWS, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_BROWS, 4), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_brows"},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_MOUTH, 1), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_mouth"},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_FN, 0, 17, 0}, {B_CLICK, OPT(G_HAIR, 3), 0, 0}, {B_CLICK, OPT(G_HAIRC, 4), 0, 0},
    {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_hair"},
    {B_CLICK, ID_TAB + T_EXTRAS, 0, 0}, {B_CLICK, OPT(G_GLASSES, 2), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_extras"},
    {B_CLICK, ID_TAB + T_HAT, 0, 0}, {B_CLICK, OPT(G_HAT, 2), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "tab_hat"},
    {B_CLICK, ID_TAB + T_NAME, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY_DEL, 0, 0}, {B_CLICK, ID_KEY_DEL, 0, 0},
    {B_CLICK, ID_KEY + 'Z', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0}, {B_CLICK, ID_KEY + 'Z', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0},
    {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "tab_name"},
    {B_DRAG, ID_PREVIEW, 0.9f, 0}, {B_WAIT, 0, 0.4f, 0}, {B_SHOT, 0, 0, "turned"},
    {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 1, 0}, {B_SHOT, 0, 0, "roster_saved"},
    // unsaved changes ask before they're thrown away
    {B_CLICK, ID_CARD + 1, 0, 0}, {B_CLICK, DLG_YES, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_FN, 0, 2, 0},
    {B_CLICK, ID_TAB + T_HAT, 0, 0}, {B_FN, 0, 18, 0}, {B_CLICKDYN, 0, 0, 0}, {B_CLICK, ID_CANCEL, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_SHOT, 0, 0, "discard_dialog"}, {B_CLICK, DLG_YES, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_FN, 0, 3, 0},
    // a brand new random peb
    {B_FN, 0, 4, 0}, {B_CLICK, ID_NEW, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_CLICK, ID_RANDOM, 0, 0}, {B_WAIT, 0, 0.5f, 0},
    {B_SHOT, 0, 0, "new_random"}, {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 5, 0},
    // import finds nothing in dolphin
    {B_CLICK, ID_IMPORT, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "import_none"}, {B_FN, 0, 6, 0}, {B_CLICK, ID_BACK, 0, 0},
    // the sample cast: browse two pages, start a new peb from one of them, back out
    {B_WAIT, 0, 0.5f, 0}, {B_CLICK, ID_CAST_BTN, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "cast_page1"},
    {B_CLICK, ID_PAGE_NEXT, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "cast_page2"},
    {B_CLICK, ID_CAST_CARD + 2, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 15, 0}, {B_SHOT, 0, 0, "cast_start"},
    {B_CLICK, ID_CANCEL, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_FN, 0, 16, 0},
    // delete the new one again
    {B_WAIT, 0, 0.4f, 0}, {B_FN, 0, 7, 0}, {B_CLICKDYN, 0, 0, 0}, {B_CLICK, DLG_ALT, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_SHOT, 0, 0, "delete_confirm"}, {B_CLICK, DLG_YES, 0, 0},
    {B_WAIT, 0, 0.5f, 0}, {B_FN, 0, 8, 0}, {B_SHOT, 0, 0, "roster_final"}, {B_FN, 0, 99, 0},
};

// footage: the owner made from scratch at a watchable pace (studio_demo=1)
static const StepOp BOT_DEMO[] = {
    {B_FN, 0, 20, 0}, {B_WAIT, 0, 1.4f, 0},
    {B_CLICK, ID_NEW, 0, 0}, {B_WAIT, 0, 0.1f, 0}, {B_FN, 0, 21, 0}, {B_WAIT, 0, 1.1f, 0},
    {B_CLICK, OPT(G_BODY, 3), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_SIZE, 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_DRAG, ID_SLIDER_H, 0.63f, 0}, {B_DRAG, ID_SLIDER_W, 0.47f, 0},
    {B_FN, 0, 22, 0}, {B_WAIT, 0, 0.5f, 0},
    {B_CLICK, ID_TAB + T_FACE, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_CLICK, OPT(G_SKIN, 3), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_EYES, 4), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_BROWS, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_BROWS, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_MOUTH, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, ID_HAIR_NEXT, 0, 0}, {B_WAIT, 0, 0.3f, 0},
    {B_CLICK, OPT(G_HAIR, 12), 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_CLICK, OPT(G_HAIRC, 0), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_EXTRAS, 0, 0}, {B_WAIT, 0, 0.4f, 0}, {B_CLICK, OPT(G_BEARD, 6), 0, 0}, {B_WAIT, 0, 0.6f, 0},
    {B_CLICK, OPT(G_TOGGLE, 4), 0, 0}, {B_WAIT, 0, 0.8f, 0},
    {B_CLICK, ID_TAB + T_NAME, 0, 0}, {B_WAIT, 0, 0.4f, 0},
    {B_CLICK, ID_KEY + 'S', 0, 0}, {B_CLICK, ID_KEY + 'U', 0, 0}, {B_CLICK, ID_KEY + 'N', 0, 0},
    {B_CLICK, ID_KEY + 'N', 0, 0}, {B_CLICK, ID_KEY + 'Y', 0, 0}, {B_WAIT, 0, 0.7f, 0},
    {B_DRAG, ID_PREVIEW, 0.9f, 0}, {B_WAIT, 0, 1.2f, 0},
    {B_CLICK, ID_SAVE, 0, 0}, {B_WAIT, 0, 2.5f, 0}, {B_FN, 0, 99, 0},
};

static const StepOp BOT_LOCKED[] = {
    {B_WAIT, 0, 0.9f, 0}, {B_CLICK, ID_CARD + 0, 0, 0}, {B_CLICK, DLG_YES, 0, 0}, {B_WAIT, 0, 0.5f, 0}, {B_SHOT, 0, 0, "locked_colors"},
    {B_CLICK, ID_TAB + T_HAT, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_SHOT, 0, 0, "locked_hats"},
    {B_FN, 0, 10, 0}, {B_CLICK, OPT(G_HAT, 9), 0, 0}, {B_WAIT, 0, 0.3f, 0}, {B_SHOT, 0, 0, "locked_toast"}, {B_FN, 0, 11, 0},
    {B_FN, 0, 13, 0}, {B_CLICK, OPT(G_HAT, 6), 0, 0}, {B_WAIT, 0, 0.15f, 0}, {B_FN, 0, 14, 0},
    {B_CLICK, ID_TAB + T_HAIR, 0, 0}, {B_WAIT, 0, 0.6f, 0}, {B_FN, 0, 17, 0}, {B_WAIT, 0, 0.2f, 0}, {B_SHOT, 0, 0, "locked_hair"},
    {B_CLICK, ID_TAB + T_EYES, 0, 0}, {B_WAIT, 0, 0.7f, 0}, {B_SHOT, 0, 0, "locked_eyes"},
    {B_CLICK, ID_TAB + T_MOUTH, 0, 0}, {B_WAIT, 0, 0.7f, 0}, {B_SHOT, 0, 0, "locked_mouth"}, {B_FN, 0, 99, 0},
};

static int s_lock_hat;

static void fn_check(int which) {
    switch (which) {
        case 12: s_focus_before = su_focused(); break;
        case 0:
            test_expect(su_focused() != s_focus_before && su_focused() >= ID_CARD && su_focused() <= ID_CAST_BTN,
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
            test_expect(peb_glasses(p) == 2, "studio: glasses picked (%d)", p->glasses);
            test_expect(p->nose_y == s_orig.nose_y + 1, "studio: one press nudged the nose once (%d from %d)", p->nose_y, s_orig.nose_y);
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
            if (lk) test_expect(s_toast_t < 1.0f && !strcmp(s_toast, "Earn medals to unlock"), "studio: locked pick shows the hint");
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
            int per = (wide() ? 6 : 4) * 2;
            const Peb* c = peb_sample(per + 2);
            test_expect(s_view == V_EDIT && s_index == -1 && !strcmp(s_edit.name, c->name),
                        "studio: picking a cast member starts a new peb from them (%s)", s_edit.name);
            break;
        }
        case 16: test_expect(s_view == V_ROSTER, "studio: cancelling an untouched cast copy returns to the roster"); break;
        case 17: s_hair_page = 0; break;
        case 18: s_dyn_id = OPT(G_HAT, s_edit.hat == 1 ? 2 : 1); break;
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
            s_hair_page = 0;
            break;
        }
        case 22: s_edit.height = peb_owner()->height; s_edit.width = peb_owner()->width; break;
        case 99: test_finish(true, NULL); break;
    }
}

static bool bot_target(int id, float* x, float* y, float* w, float* h) {
    static const char* dlg[3] = {"confirm.yes", "confirm.no", "confirm.alt"};
    return id < 0 ? ui_target_find(dlg[-1 - id], x, y, w, h) : su_rect(id, x, y, w, h);
}

static void bot(void) {
    bool demo = test_get_int("studio_demo", 0);
    const StepOp* steps = demo ? BOT_DEMO : test_get_int("studio_locked", 0) ? BOT_LOCKED : BOT_MAIN;
    int n = demo ? ARRAY_LEN(BOT_DEMO) : test_get_int("studio_locked", 0) ? ARRAY_LEN(BOT_LOCKED) : ARRAY_LEN(BOT_MAIN);
    sim_connect(0, true);
    if (s_step >= n) { sim_hold(0, 0); return; }
    const StepOp* st = &steps[s_step];
    float pace = demo ? 2.4f : 1.0f;   // the demo moves like a person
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
                if (s_veil_dir > 0 || !bot_target(id, &x, &y, &w, &h)) {
                    if (s_bt > 2.0f) {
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
    s_saved[0] = 0;
    ui_whoosh();
    ui_music(MUS_MENU);
    ui_ambience(AMB_MENU);
    if (!s_return) s_return = &scene_title;
    if (!s_stage) {
        mb_begin(0);
        mb_cylinder(NULL, 40, true, WHITE);
        s_stage = mb_end();
    }
    su_reset(flow_lead_pad());
    s_conf.open = false;
    s_toast_t = 9;
    s_step = 0; s_bt = 0; s_bphase = 0;
    pose_reset(&s_pose);
    if (s_pending && (s_index >= 0 || !roster_full())) {
        open_editor(s_index);
    } else {
        s_direct = false;
        go(V_ROSTER, g_save.roster_count ? ID_CARD : ID_NEW);
        if (s_pending) toast("No room for another Peb");
    }
    // the scene's own fade covers the first view
    s_pending = false;
    s_view = s_next_view;
    su_focus(s_next_focus);
    s_veil = 0;
    s_veil_dir = 0;
    test_log("studio: %s view, %d pebs on the roster%s", s_view == V_EDIT ? "editor" : "roster", g_save.roster_count,
             test_get_int("studio_locked", 0) ? " (real unlock costs)" : "");
}

static void answer(int k) {
    if (s_dlg == DLG_CARD) {
        if (k == 1) open_editor(s_dlg_card);
        if (k == 2) {
            char t[32];
            snprintf(t, sizeof t, "Delete %.10s?", g_save.roster[clampi(s_dlg_card, 0, ROSTER_MAX - 1)].name);
            ask(DLG_DELETE, t, "This can't be undone.", "Delete", "Keep", NULL, true);
        }
    } else if (s_dlg == DLG_DELETE) {
        if (k == 1) delete_card(s_dlg_card);
    } else if (k == 1) {
        leave_editor();
    }
}

static void update(void) {
    if (bot_on()) bot_tick();
    s_t += DT;
    s_pose.t += DT;
    s_toast_t += DT;
    settle_save();
    if (s_react_t > 0) {
        s_react_t -= DT;
        if (s_react_t <= 0) s_pose.t = 0;
    }
    su_update();
    // it swings back to the front by itself, slowly; 1 and 2 turn it for d-pad players
    const SuPad* in = su_pad();
    bool turning = in->held & (BTN_A | BTN_1 | BTN_2);
    s_yaw = approach_angle(s_yaw, 0, turning ? 0 : 0.6f);
    if (in->held & BTN_1) s_yaw -= 2.4f * DT;
    if (in->held & BTN_2) s_yaw += 2.4f * DT;
    if (s_veil_dir > 0) {
        s_veil += DT / 0.1f;
        if (s_veil >= 1) { s_veil = 1; s_veil_dir = -1; s_view = s_next_view; su_focus(s_next_focus); }
    } else if (s_veil_dir < 0) {
        s_veil -= DT / 0.16f;
        if (s_veil <= 0) { s_veil = 0; s_veil_dir = 0; }
    }
    if (s_conf.open && !app_transitioning()) {
        int k = ui_confirm_update(&s_conf);
        // the press that answered must not also click whatever is behind the dialog
        su_drop();
        if (k >= 0) answer(k);
    }
    if (test_active() && !strcmp(test_get("mode", ""), "studio")) bot();
}

static void draw(void) {
    u64 t0 = gettime();
    ui_frame_begin();
    su_begin(!app_transitioning() && s_veil_dir <= 0 && !s_conf.open);
    if (s_view == V_EDIT) draw_editor();
    else if (s_view == V_IMPORT) draw_import();
    else if (s_view == V_CAST) draw_cast();
    else draw_roster();
    su_end();
    if (s_veil > 0) d2_rect(0, 0, UI_W, UI_H, rgba(12, 18, 34, (u8)(255 * ease_in_out(s_veil))));
    draw_toast();
    ui_confirm_draw(&s_conf);
    ui_remote_overlays();
    if (su_pad()->chan >= 0) ui_pointer_slot(su_pad()->chan, su_pad()->chan);
    float ms = ticks_to_microsecs(gettime() - t0) / 1000.0f;
    if (ms > 8.0f && test_active()) test_log("studio: slow draw %.2f ms (view %d tab %d)", ms, s_view, s_tab);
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
