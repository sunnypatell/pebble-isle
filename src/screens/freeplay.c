// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// free play: a wrap-around carousel of game cards with medal, solo best and goal, plus
// each game's solo challenge
#include "flow.h"

#include <stdio.h>
#include <stdlib.h>

enum { F_CARD, F_SOLO, F_PREV, F_NEXT, F_PREVCARD, F_NEXTCARD, F_COUNT };
static UiBtn s_btn[F_COUNT];
static UiNav s_nav;
static int s_target;              // unwrapped focus index
static float s_scroll;
static int s_last = 0;
int g_bot_freeplay_focus;

static int wrap_i(int i) { return ((i % g_game_count) + g_game_count) % g_game_count; }
static int focused(void) { return wrap_i(s_target); }

#define CARD_Y UI_TOP
#define CARD_H 268.0f
#define ART_H 118.0f
static float card_w(void) { return UI_W > 700 ? 300 : 272; }
// neighbours peek in from the sides; on 4:3 only their art edge shows
static float spacing(void) { return UI_W > 700 ? 268 : 236; }

static bool solo_ok(const GameDef* g) { return g->min_players <= 1; }

// side cards show a still of each game's art, rendered once into a texture: the live
// emblems are the costliest thing on this screen and only the centered one animates
#define MAX_ART 16
typedef struct { Texture tex; bool ok; float uw, uh; } ArtCache;
static ArtCache s_art[MAX_ART];

static void art_bg(const GameDef* g, float x, float y, float w, float ah, float a) {
    GXColor c = g->color;
    d2_rrect_grad(x, y, w, ah, UI_R, ui_fade(ui_lighten(c, 0.12f), a), ui_fade(ui_darken(c, 0.18f), a));
    d2_rect(x, y + ah - UI_R, w, UI_R, ui_fade(ui_darken(c, 0.18f), a));
    float st[8] = {x + w * 0.52f, y, x + w * 0.74f, y, x + w * 0.5f, y + ah, x + w * 0.28f, y + ah};
    d2_poly(st, 4, rgba(255, 255, 255, (u8)(26 * a)));
}

// draws one game's art at the efb's top-left and copies it out; the backdrop paints over it
static void cache_art(int gi) {
    const GameDef* g = g_games[gi];
    ArtCache* c = &s_art[gi];
    float w = card_w(), ah = ART_H;
    float sx = g_rmode->fbWidth / UI_W, sy = g_rmode->efbHeight / UI_H;
    int ew = ((int)ceilf(w * sx) + 3) & ~3, eh = ((int)ceilf(ah * sy) + 3) & ~3;
    test_exempt_frame();
    d2_begin();
    d2_rect(0, 0, ew / sx + 1, eh / sy + 1, WHITE);
    art_bg(g, 0, 0, w, ah, 1);
    g->draw_icon(w * 0.5f, ah * 0.52f, ah * 0.66f, 0);
    if (!c->tex.data) tex_create(&c->tex, ew, eh, NULL, GX_TF_RGBA8, false, true);
    GX_SetTexCopySrc(0, 0, ew, eh);
    GX_SetTexCopyDst(ew, eh, GX_TF_RGBA8, GX_FALSE);
    GX_CopyTex(c->tex.data, GX_TRUE);
    GX_PixModeSync();
    GX_InvalidateTexAll();
    c->uw = w * sx / ew;
    c->uh = ah * sy / eh;
    c->ok = true;
}

static void layout(void) {
    float cx = UI_W * 0.5f, cw = card_w(), ch = CARD_H;
    ui_btn(&s_btn[F_CARD], "fp.card", cx - cw * 0.5f, CARD_Y, cw, ch, 0.04f);
    ui_btn(&s_btn[F_SOLO], "fp.solo", cx - 120 - 5, CARD_Y + ch + 14, 240, 42, 0.12f);
    float sw = cw * 0.8f, sh = ch * 0.8f, sp = spacing();
    ui_btn(&s_btn[F_PREVCARD], "fp.prevcard", cx - sp - sw * 0.5f, CARD_Y + (ch - sh) * 0.5f, sw * 0.62f, sh, 0.1f);
    ui_btn(&s_btn[F_NEXTCARD], "fp.nextcard", cx + sp - sw * 0.5f + sw * 0.38f, CARD_Y + (ch - sh) * 0.5f, sw * 0.62f, sh, 0.1f);
    float ay = CARD_Y + ch * 0.5f - 24;
    ui_btn(&s_btn[F_PREV], "fp.prev", cx - cw * 0.5f - 58, ay, 44, 48, 0.14f);
    ui_btn(&s_btn[F_NEXT], "fp.next", cx + cw * 0.5f + 14, ay, 44, 48, 0.14f);
}

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    flow_end_solo();
    layout();
    ui_nav_init(&s_nav, s_btn, F_COUNT, F_CARD, -1);
    s_btn[F_CARD].confirm = true;
    s_btn[F_SOLO].confirm = true;
    s_nav.quiet_click = true;   // the carousel has its own cue; the two decisive buttons confirm
    s_target = g_flow.has_result ? g_flow.game : s_last;
    s_scroll = (float)s_target;
    ui_music(MUS_MENU);
    ui_set_time(TIME_DAY);
}

static void scroll(int dir) {
    s_target += dir;
    s_last = focused();
    sfx_play(SFX_UI_CAROUSEL, 0.6f, dir > 0 ? 1.04f : 0.96f, 0);
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    s_scroll = approach(s_scroll, (float)s_target, 12.0f);
    g_bot_freeplay_focus = focused();
    if (app_transitioning()) return;
    if (ui_back_pressed(-1)) {
        sfx_play(SFX_UI_BACK, 0.6f, 1, 0);
        app_goto(&scene_players);
        return;
    }
    // left/right scroll the carousel; up/down move between the card and the solo button
    s_nav.ignore = BTN_LEFT | BTN_RIGHT;
    for (int c = 0; c < MAX_PLAYERS; c++) {
        if (!g_pad[c].connected) continue;
        if (g_pad[c].down & BTN_LEFT) scroll(-1);
        if (g_pad[c].down & BTN_RIGHT) scroll(1);
    }
    const GameDef* g = g_games[focused()];
    s_btn[F_CARD].enabled = flow_game_fits(g, g_flow.setup.count);
    s_btn[F_SOLO].enabled = solo_ok(g);
    int k = ui_nav(&s_nav);
    if (k == F_PREV || k == F_PREVCARD) scroll(-1);
    if (k == F_NEXT || k == F_NEXTCARD) scroll(1);
    if (k == F_CARD) {
        s_last = focused();
        test_log("freeplay: picked %s", g->id);
        flow_play(focused());
    } else if (k == F_SOLO) {
        s_last = focused();
        flow_play_solo(focused());
    }
}

// o is the distance from the middle, 0 to 1: a side card is art over a title, the middle one is open
static void draw_card(int gi, float cx, float cy, float o, float a, float hover) {
    const GameDef* g = g_games[gi];
    float s = 1 - 0.2f * o, open = saturate(1 - o * 2.2f), w = card_w() * s, ah = ART_H * s;
    float h = lerpf(CARD_H, ART_H + 58, ease_in_out(o)) * s, x = cx - w * 0.5f, y = cy - h * 0.5f;
    bool fits = flow_game_fits(g, g_flow.setup.count);
    float t = app_time();
    ui_panel(x, y, w, h, UI_R, a);
    art_bg(g, x, y, w, ah, a);
    bool still = gi < MAX_ART && s_art[gi].ok;
    if (a > 0.2f && (o < 0.5f || !still)) g->draw_icon(cx, y + ah * 0.52f, ah * 0.66f * (1 + 0.03f * hover), t);
    if (still && o > 0.2f) {
        // the still is inset past the rounded corners so the live ones stay crisp
        const ArtCache* ac = &s_art[gi];
        float in = UI_R * s, fx = in / w, fy = in / ah;
        d2_image_uv(&ac->tex, x + in, y + in, w - 2 * in, ah - in, fx * ac->uw, fy * ac->uh, (1 - fx) * ac->uw, ac->uh,
                    ui_fade(WHITE, a * smoothstep(0.2f, 0.45f, o)));
    }
    // the title travels from the strip to its place on the card. near the screen edge it keeps to the margin
    float ts = ui_display_fit(g->title, 34, card_w() - 30) * s, tw = ui_display_width(g->title, ts) * 0.5f;
    float tx = clampf(cx, UI_MX + tw, UI_W - UI_MX - tw);
    ui_display(g->title, tx, y + ah + lerpf(27, 29, 1 - o) * s, ts, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
    if (o > 0.01f) d2_rrect(x, y, w, h, UI_R, rgba(10, 18, 32, (u8)(105 * o * a)));
    if (open <= 0) return;
    a *= open;
    Medal md = progress_medal(g->id);
    if (md != MEDAL_NONE && open > 0.6f) progress_draw_medal(md, x + 26, y + 32, 28, t * 0.5f + gi);
    int rec = save_record(g->id);
    if (rec >= 0) {
        char v[24];
        ui_fmt_record(v, sizeof v, g, rec);
        // a plate along the art's right edge, slanted where it begins
        float vw = ui_display_width(v, 20), lw = ui_caps_width(ui_record_name(g), 11), bw = vw + lw + 40, bh = 26, rx = x + w - bw, ry = y + ah - bh;
        float plate[8] = {rx + 7, ry, x + w, ry, x + w, ry + bh, rx, ry + bh};
        d2_poly(plate, 4, rgba(10, 16, 28, (u8)(200 * a)));
        ui_caps(ui_record_name(g), rx + 16, ry + bh * 0.5f, 11, ALIGN_LEFT, ui_fade(rgba(255, 255, 255, 215), a));
        ui_display(v, x + w - 12, ry + bh * 0.5f, 20, ALIGN_RIGHT, ui_fade(WHITE, a), NO_OUTLINE);
    }
    // two lines of pitch, three when it runs long, always whole sentences. wrapped for the open card, so no
    // word changes lines while it grows
    float gy = y + h - 38, room = card_w() - 40;
    int lines = ui_wrap_count(g->tagline, 15, room);
    float ps = lines > 2 ? 14 : 15, lh = lines > 2 ? 17 : 19;
    const char* pitch = ui_sentences(g->tagline, ps, room, lines > 2 ? 3 : 2);
    lines = ui_wrap_count(pitch, ps, room);
    ui_wrap_n(pitch, cx, (y + ah + 46 + gy - 6) * 0.5f - (lines - 1) * lh * 0.5f, ps, room, lh, ALIGN_CENTER, ui_fade(UI_INK_SOFT, a), 3);
    d2_rect(x + 14, gy - 6, w - 28, 1, ui_fade(UI_LINE, a));
    char goal[64];
    if (!fits) {
        if (g_flow.setup.count < g->min_players) snprintf(goal, sizeof goal, "Needs %d or more players", g->min_players);
        else snprintf(goal, sizeof goal, "Up to %d players", g->max_players);
        text_draw(goal, cx, gy + 16, 15, ALIGN_CENTER, ui_fade(UI_RED, a), NO_OUTLINE);
    } else {
        flow_medal_goal(g, goal, sizeof goal);
        bool all = md >= MEDAL_PLATINUM;
        if (open > 0.6f) progress_draw_medal(all ? MEDAL_PLATINUM : (Medal)(md + 1), x + 29, gy + 18, 19, 0);
        ui_caps(all ? "Complete" : "Next medal", x + 48, gy + 8, 11, ALIGN_LEFT, ui_fade(UI_INK_SOFT, a));
        text_draw(goal, x + 48, gy + 24, ui_fit(goal, 14, w - 64), ALIGN_LEFT, ui_fade(UI_INK, a), NO_OUTLINE);
    }
    if (!fits) d2_rrect(x, y, w, h, UI_R, rgba(240, 242, 246, (u8)(120 * a)));
    ui_focus_ring(x, y, w, h, UI_R, hover * a);
}

static void draw(void) {
    ui_frame_begin();
    // one still per frame until every game has one (before the backdrop paints the efb)
    static int colors = -1;
    if (colors != g_save.colors) {
        colors = g_save.colors;
        for (int i = 0; i < MAX_ART; i++) s_art[i].ok = false;
    }
    for (int i = 0; i < g_game_count && i < MAX_ART; i++)
        if (!s_art[i].ok) { cache_art(i); break; }
    ui_backdrop(0.9f);
    ui_header("Free Play", "Choose a game");
    float la = ui_appear(0.08f);
    // starting a solo run swaps the lineup while this screen still fades
    const MatchSetup* lu = g_flow.solo ? &g_flow.lineup : &g_flow.setup;
    int n = lu->count;
    for (int i = 0; i < n; i++) {
        float px = UI_W - UI_MX - 19 - (n - 1 - i) * 43;
        ui_avatar(&lu->peb[i], FACE_AUTO, px + (1 - ease_out_cubic(la)) * 40, UI_SAFE_Y + 23, 17, PLAYER_COLORS[i], la);
    }
    float ca = ui_appear(0.03f);
    float cx = UI_W * 0.5f, cy = CARD_Y + CARD_H * 0.5f;
    int order[3] = {-1, 1, 0};
    for (int k = 0; k < 3; k++) {
        int rel = order[k];
        if (g_game_count < 2 && rel != 0) continue;
        if (g_game_count == 2 && rel == -1) continue;
        int gi = wrap_i((int)roundf(s_scroll) + rel);
        float o = (float)rel - (s_scroll - roundf(s_scroll));
        float ao = minf(fabsf(o), 1);
        draw_card(gi, cx + o * spacing() + (1 - ease_out_cubic(ca)) * 80, cy, ao, ca * (1 - 0.1f * ao), s_btn[F_CARD].hover * saturate(1 - ao * 3));
    }
    for (int k = 0; k < 2; k++) {
        UiBtn* b = &s_btn[k ? F_NEXT : F_PREV];
        UiXf xf = ui_btn_xf(b);
        // the arrow leans into the way the carousel is moving
        float lead = clampf((float)s_target - s_scroll, -1, 1), nudge = (lead > 0) == k ? lead * 5 : 0;
        ui_skew_shadow(b->x + nudge, b->y, b->w, b->h, 0, xf.a);
        ui_plate(b->x + nudge, b->y, b->w, b->h, k ? UI_NEXT : UI_PREV, false, true, b->hover, xf.a);
    }
    const GameDef* g = g_games[focused()];
    ui_button(&s_btn[F_SOLO], solo_ok(g) ? "Solo Challenge" : "No Solo Mode", UI_DARK_BTN, -1, s_nav.focus == F_SOLO);
    ui_footer("[DPAD] Browse   [A] Play   [B] Back");
    ui_pointers(-1);
}

const Scene scene_freeplay = {"freeplay", enter, update, draw, NULL};
