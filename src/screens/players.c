// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// player setup: remotes press A to join, each human picks a peb from a carousel
// (their roster, then the sample cast, then random); cpus fill the other seats.
#include "flow.h"

#include <stdio.h>

// shared controls
enum { C_CARD, C_MINUS, C_PLUS, C_LVL0, C_LVL1, C_LVL2, C_LESS, C_MORE, C_START, C_COUNT };
static UiBtn s_btn[C_COUNT];
static UiNav s_nav;
// per-human carousel arrows
static UiBtn s_arrow[MAX_PLAYERS][2];
static UiNav s_anav[MAX_PLAYERS];

static int s_nh;                       // humans, seated in slots 0..s_nh-1
static int s_pad[MAX_PLAYERS];
static int s_pick[MAX_PLAYERS];        // carousel entry per human
static int s_cpu[MAX_PLAYERS];         // sample index per cpu seat
static float s_join_t[MAX_PLAYERS], s_pick_t[MAX_PLAYERS];
static int s_pick_dir[MAX_PLAYERS];
static int s_was[MAX_PLAYERS];         // what each seat last showed (open, a cpu, a human) and since when
static float s_was_t[MAX_PLAYERS];
static int s_count = 4, s_skill = 1, s_len = 1;
static int s_last_p1;                  // p1's last pick, see pick_key
static int s_kept_key[MAX_PLAYERS];    // every seat's pick as it was when this screen was left
static Peb s_kept[MAX_PLAYERS];
static float s_cx, s_cw, s_cy, s_ch;   // slot card geometry
static float s_panel_x, s_panel_y, s_panel_w, s_panel_h;
static float s_group_x[3];             // caption x per settings group

static const char* ARROW_ID[MAX_PLAYERS][2] = {
    {"players.p0.prev", "players.p0.next"}, {"players.p1.prev", "players.p1.next"},
    {"players.p2.prev", "players.p2.next"}, {"players.p3.prev", "players.p3.next"}};

static int entry_total(void) { return g_save.roster_count + peb_sample_count() + 1; }
static int entry_random(void) { return g_save.roster_count + peb_sample_count(); }
static const Peb* entry_peb(int e) {
    if (e < g_save.roster_count) return &g_save.roster[e];
    return peb_sample(e - g_save.roster_count);
}

// the same peb whatever the roster's size: guests sit behind all the slots it could have
static int pick_key(int e) { return e < g_save.roster_count ? e : e - g_save.roster_count + ROSTER_MAX; }
static int pick_of(int key) {
    if (key < ROSTER_MAX) return key < g_save.roster_count ? key : 0;
    return clampi(key - ROSTER_MAX, 0, peb_sample_count()) + g_save.roster_count;
}

static bool entry_taken(int e, int except) {
    if (e == entry_random()) return false;
    for (int i = 0; i < s_nh; i++)
        if (i != except && s_pick[i] == e) return true;
    return false;
}

// an entry's place after the roster changed: the same peb if it is still there, else the same slot
static int find_again(const Peb* p, int e) {
    for (int i = 0; i < g_save.roster_count; i++)
        if (!memcmp(&g_save.roster[i], p, sizeof *p)) return i;
    return clampi(e, 0, entry_random());
}

static int next_free(int from, int dir, int slot) {
    int n = entry_total();
    int e = from;
    for (int k = 0; k < n; k++) {
        e = ((e + dir) % n + n) % n;
        if (!entry_taken(e, slot)) return e;
    }
    return from;
}

static int range_lo(void) { int lo, hi; g_flow.party ? flow_party_range(&lo, &hi) : flow_freeplay_range(&lo, &hi); return lo; }
static int range_hi(void) { int lo, hi; g_flow.party ? flow_party_range(&lo, &hi) : flow_freeplay_range(&lo, &hi); return hi; }

// a quick one, an evening's worth, every game
static int len_option(int i) {
    static const int len[] = {3, 6};
    return i < 2 && len[i] < g_game_count ? len[i] : g_game_count;
}

static bool cpu_ok(int sample, int seat) {
    const Peb* p = peb_sample(sample);
    for (int i = 0; i < s_nh; i++) {
        if (s_pick[i] == g_save.roster_count + sample) return false;
        if (s_pick[i] != entry_random() && !strcmp(entry_peb(s_pick[i])->name, p->name)) return false;
    }
    for (int i = s_nh; i < MAX_PLAYERS; i++)
        if (i != seat && s_cpu[i] == sample) return false;
    return true;
}

static void fix_cpus(void) {
    int n = peb_sample_count();
    for (int i = s_nh; i < MAX_PLAYERS; i++) {
        if (s_cpu[i] >= 0 && cpu_ok(s_cpu[i], i)) continue;
        int start = rng_int(&g_rng, n);
        for (int k = 0; k < n; k++) {
            int c = (start + k) % n;
            if (cpu_ok(c, i)) { s_cpu[i] = c; break; }
        }
    }
}

// a seat's carousel arrows answer only the remote that sits there, and only its pointer
static void arrow_nav(int i) {
    ui_nav_init(&s_anav[i], s_arrow[i], 2, -1, s_pad[i]);
    s_anav[i].dpad_pad = MAX_PLAYERS;   // the d-pad turns the card itself
    s_anav[i].silent = s_anav[i].quiet_click = true;
}

static void join(int pad) {
    if (s_nh >= MAX_PLAYERS) return;
    int i = s_nh++;
    s_pad[i] = pad;
    s_pick[i] = i < g_save.roster_count && !entry_taken(i, i) ? i : next_free(i == 0 ? -1 : s_pick[i - 1], 1, i);
    if (i == 0) s_pick[0] = pick_of(s_last_p1);
    s_join_t[i] = app_time();
    s_pick_t[i] = -10;
    if (s_count < s_nh) s_count = s_nh;
    arrow_nav(i);
    s_anav[i].mute = 1u << pad;
    fix_cpus();
    if (app_scene_time() > 0.1f) sfx_play(SFX_UI_SELECT, 0.8f, 1.0f + 0.05f * i, 0);
    test_log("players: pad %d joined as P%d", pad, i + 1);
}

static void leave(int slot) {
    for (int i = slot; i < s_nh - 1; i++) {
        s_pad[i] = s_pad[i + 1];
        s_pick[i] = s_pick[i + 1];
        s_join_t[i] = s_join_t[i + 1];
        s_pick_t[i] = -10;
        arrow_nav(i);
    }
    s_nh--;
    s_cpu[s_nh] = -1;
    fix_cpus();
    sfx_play(SFX_UI_BACK, 0.7f, 1, 0);
}

static void cycle(int slot, int dir) {
    s_pick[slot] = next_free(s_pick[slot], dir, slot);
    s_pick_t[slot] = app_time();
    s_pick_dir[slot] = dir;
    if (slot == 0) s_last_p1 = pick_key(s_pick[0]);
    fix_cpus();
    sfx_play(SFX_UI_CAROUSEL, 0.6f, dir > 0 ? 1.06f : 0.95f, 0);
}

#define PORTRAIT_H 150.0f

// 4:3 needs the room for the level buttons
static const char* cpu_caption(void) { return UI_W > 700 ? "CPU level" : "CPU"; }

static float seat_gap(void) { return UI_W > 700 ? 14 : 11; }

static const char* const LEVEL[3] = {"Easy", "Normal", "Hard"};
static bool lengths(void) { return g_flow.party && g_game_count > 3; }

static float s_seg_size;

static void layout(void) {
    float m = UI_MX, gap = seat_gap();
    s_cw = minf(190, (UI_W - 2 * m - 3 * gap) / 4);
    s_cx = UI_W * 0.5f - (4 * s_cw + 3 * gap) * 0.5f;
    s_cy = UI_TOP + 6; s_ch = 244;   // the seat bar rises 6 above the card
    ui_btn(&s_btn[C_CARD], "players.card0", s_cx, s_cy, s_cw, s_ch, 0.05f);
    for (int i = 0; i < MAX_PLAYERS; i++) {
        float x = s_cx + i * (s_cw + gap);
        // in the picture's lower corners: over the shoulders, never over a face
        float ay = s_cy + 40 + PORTRAIT_H - 42;
        ui_btn(&s_arrow[i][0], ARROW_ID[i][0], x + 6, ay, 32, 42, 0.1f + i * 0.05f);
        ui_btn(&s_arrow[i][1], ARROW_ID[i][1], x + s_cw - 38, ay, 32, 42, 0.1f + i * 0.05f);
    }
    // settings bar: a segment is as wide as its word. one size for all, smaller when 4:3 runs short
    s_panel_x = s_cx; s_panel_w = 4 * s_cw + 3 * gap; s_panel_y = s_cy + s_ch + 12; s_panel_h = 56;
    bool ws = UI_W > 700, games = lengths();
    float cy = s_panel_y + s_panel_h * 0.5f, bh = 36, lg = ws ? 14 : 9, step = ws ? 34 : 28, numw = ws ? 36 : 28, pad = ws ? 40 : 25;
    float c0 = ui_caps_width("Players", 13), c1 = ui_caps_width(cpu_caption(), 13), c2 = games ? ui_caps_width("Games", 13) : 0;
    float words = 0, fixed = 40 + c0 + lg + step * 2 + numw + c1 + lg + pad * 3 + (games ? c2 + lg + step * 2 + numw : 0);
    for (int i = 0; i < 3; i++) words += ui_display_width(LEVEL[i], 20);
    float minG = ws ? 26 : 12, room = s_panel_w - fixed - minG * (games ? 2 : 1), k = minf(1, room / words), sw[3];
    s_seg_size = 20 * k;
    for (int i = 0; i < 3; i++) sw[i] = ui_display_width(LEVEL[i], s_seg_size) + pad;
    float G = games ? (s_panel_w - fixed - words * k) * 0.5f : 40;
    float x = s_panel_x + 20;
    s_group_x[0] = x;
    x += c0 + lg;
    ui_btn(&s_btn[C_MINUS], "players.minus", x, cy - bh * 0.5f, step, bh, 0.2f);
    x += step + numw;
    ui_btn(&s_btn[C_PLUS], "players.plus", x, cy - bh * 0.5f, step, bh, 0.22f);
    x += step + G;
    s_group_x[1] = x;
    x += c1 + lg;
    static const char* ids[3] = {"players.lvl0", "players.lvl1", "players.lvl2"};
    for (int i = 0; i < 3; i++) {
        ui_btn(&s_btn[C_LVL0 + i], ids[i], x, cy - bh * 0.5f, sw[i], bh, 0.24f + i * 0.02f);
        x += sw[i];
    }
    x = games ? x + G : -1000;
    s_group_x[2] = x;
    x += c2 + lg;
    ui_btn(&s_btn[C_LESS], "players.fewer", x, cy - bh * 0.5f, step, bh, 0.3f);
    ui_btn(&s_btn[C_MORE], "players.more", x + step + numw, cy - bh * 0.5f, step, bh, 0.32f);
    ui_btn(&s_btn[C_START], "players.start", s_panel_x, UI_BOTTOM - UI_BTN_H, 250, UI_BTN_H, 0.3f);
}

static int seat_of(int pad) {
    for (int i = 0; i < s_nh; i++) if (s_pad[i] == pad) return i;
    return -1;
}

static void keep(void) {
    for (int i = 0; i < s_nh; i++) {
        s_kept_key[i] = pick_key(s_pick[i]);
        if (s_pick[i] != entry_random()) s_kept[i] = *entry_peb(s_pick[i]);
    }
}

// everyone still holding a remote keeps their seat and their peb, whatever the studio did to the roster
static void take_seats(void) {
    for (int i = 0; i < s_nh; i++) s_pick[i] = -1;
    for (int i = 0; i < s_nh; i++) {
        int e = s_kept_key[i] < ROSTER_MAX ? find_again(&s_kept[i], s_kept_key[i]) : pick_of(s_kept_key[i]);
        s_pick[i] = entry_taken(e, i) ? next_free(e, 1, i) : e;
    }
    for (int i = s_nh - 1; i >= 0; i--)
        if (!g_pad[s_pad[i]].connected && s_nh > 1) leave(i);
    for (int i = 0; i < s_nh; i++) {
        s_join_t[i] = -10;
        arrow_nav(i);
    }
    // whoever sat down between two games has a seat here too, as the peb they took over
    for (int i = 0; i < g_flow.setup.count; i++) {
        int c = g_flow.setup.pad[i];
        if (!(g_flow.sat_down & (1u << i)) || !g_pad[c].connected || seat_of(c) >= 0) continue;
        join(c);
        for (int e = g_save.roster_count; e < entry_random(); e++)
            if (!memcmp(entry_peb(e), &g_flow.setup.peb[i], sizeof(Peb)) && !entry_taken(e, s_nh - 1)) s_pick[s_nh - 1] = e;
        fix_cpus();
    }
    g_flow.sat_down = 0;
    if (g_pad[g_flow.lead_pad].connected && seat_of(g_flow.lead_pad) < 0) join(g_flow.lead_pad);
}

// a peb fresh from the studio goes to whoever made it
static void seat_made(void) {
    if (!g_flow.made) return;
    int e = find_again(&g_flow.made_peb, g_flow.made - 1), seat = seat_of(g_flow.made_by);
    g_flow.made = 0;
    if (e >= g_save.roster_count) return;
    if (seat < 0) seat = 0;
    s_pick[seat] = e;
    if (seat == 0) s_last_p1 = pick_key(e);
    for (int i = 0; i < s_nh; i++)
        if (i != seat && s_pick[i] == e) s_pick[i] = next_free(e, 1, i);
}

static void update_enabled(void);

static void enter(void) {
    ui_whoosh();
    ui_ambience(AMB_MENU);
    layout();
    if (g_flow.fresh || s_nh == 0) {
        s_nh = 0;
        for (int i = 0; i < MAX_PLAYERS; i++) s_cpu[i] = -1;
        // gentle rivals until this console has its first medal
        s_skill = progress_stars() > 0;
        join(g_flow.lead_pad);
    } else take_seats();
    g_flow.fresh = false;
    seat_made();
    fix_cpus();
    for (int i = 0; i < MAX_PLAYERS; i++) { s_was[i] = -1; s_was_t[i] = -10; }
    // anyone may point at the shared settings; the d-pad belongs to p1, whoever sits there
    ui_nav_init(&s_nav, s_btn, C_COUNT, C_START, -1);
    s_btn[C_START].confirm = true;
    s_btn[C_CARD].dpad_only = true;
    update_enabled();
    ui_music(MUS_MENU);
}

static void update_enabled(void) {
    int lo = range_lo(), hi = range_hi();
    if (lo < s_nh) lo = s_nh;
    s_count = clampi(s_count, lo, hi);
    s_btn[C_MINUS].enabled = s_count > lo;
    s_btn[C_PLUS].enabled = s_count < hi;
    bool cpus = s_count > s_nh;
    for (int i = 0; i < 3; i++) s_btn[C_LVL0 + i].enabled = cpus;
    s_btn[C_LESS].enabled = lengths() && s_len > 0;
    s_btn[C_MORE].enabled = lengths() && s_len < 2;
}

static void start(void) {
    MatchSetup* s = &g_flow.setup;
    memset(s, 0, sizeof *s);
    s->count = s_count;
    s->cpu_skill = s_skill;
    s->seed = rng_u32(&g_rng);
    s->party = g_flow.party;
    // resolve random picks to untaken entries
    for (int i = 0; i < s_nh; i++) {
        if (s_pick[i] != entry_random()) continue;
        int n = entry_random();
        int st = rng_int(&g_rng, n);
        for (int k = 0; k < n; k++) {
            int e = (st + k) % n;
            if (!entry_taken(e, i)) { s_pick[i] = e; break; }
        }
    }
    fix_cpus();
    for (int i = 0; i < s->count; i++) {
        if (i < s_nh) {
            s->human[i] = true;
            s->pad[i] = s_pad[i];
            s->peb[i] = *entry_peb(s_pick[i]);
            g_flow.src[i] = s_pick[i] < g_save.roster_count ? s_pick[i] : -2 - (s_pick[i] - g_save.roster_count);
        } else {
            s->human[i] = false;
            s->pad[i] = i;
            s->peb[i] = *peb_sample(s_cpu[i]);
            g_flow.src[i] = -1;
        }
    }
    int humans = 0;
    for (int i = 0; i < s->count; i++) {
        humans += s->human[i];
        test_expect(s->peb[i].name[0] != 0, "slot %d has a named peb", i);
        for (int j = 0; j < i; j++)
            test_expect(strcmp(s->peb[i].name, s->peb[j].name) != 0, "slots %d and %d share the name %s", i, j, s->peb[i].name);
    }
    test_expect(s->count >= 1 && s->count <= MAX_PLAYERS, "setup count %d in 1..4", s->count);
    test_expect(humans >= 1 && humans <= s->count, "humans %d within count %d", humans, s->count);
    test_expect(s->cpu_skill >= 0 && s->cpu_skill <= 2, "cpu skill %d", s->cpu_skill);
    test_log("players: start %s with %d participants (%d human), skill %d", g_flow.party ? "party" : "free play",
             s->count, humans, s->cpu_skill);
    if (g_flow.party) flow_party_start(len_option(s_len));
    else app_goto(&scene_freeplay);
}

static void update(void) {
    if (bot_on()) bot_tick();
    layout();
    update_enabled();
    if (app_transitioning()) return;
    // joins from new remotes
    for (int c = 0; c < MAX_PLAYERS; c++) {
        if (!g_pad[c].connected || !(g_pad[c].down & BTN_A)) continue;
        bool in = false;
        for (int i = 0; i < s_nh; i++) in |= s_pad[i] == c;
        if (!in) { join(c); s_nav.mute |= 1u << c; }   // the press that joined must not press a button too
    }
    // a seat whose remote dropped is freed; with nobody seated the next remote takes P1
    for (int i = s_nh - 1; i >= 0; i--)
        if (!g_pad[s_pad[i]].connected) { test_log("players: P%d's remote dropped", i + 1); leave(i); }
    if (s_nh == 0)
        for (int c = 0; c < MAX_PLAYERS; c++)
            if (g_pad[c].connected) { join(c); break; }
    // leaving / backing out: P1 (or a remote with no seat) backs out to the menu
    for (int c = 0; c < MAX_PLAYERS; c++) {
        if (!g_pad[c].connected || !(g_pad[c].down & (BTN_B | BTN_HOME))) continue;
        int seat = -1;
        for (int i = 0; i < s_nh; i++) if (s_pad[i] == c) seat = i;
        if (seat > 0) { leave(seat); continue; }
        sfx_play(SFX_UI_BACK, 0.7f, 1, 0);
        app_goto(&scene_menu);
        return;
    }
    // carousels
    for (int i = 0; i < s_nh; i++) {
        int k = ui_nav(&s_anav[i]);
        if (k == 0) cycle(i, -1);
        if (k == 1) cycle(i, 1);
        if (i > 0) {
            u32 d = g_pad[s_pad[i]].down;
            if (d & BTN_LEFT) cycle(i, -1);
            if (d & BTN_RIGHT) cycle(i, 1);
        }
    }
    // p1's d-pad on the card cycles; elsewhere it walks the settings
    s_nav.ignore = 0;
    s_nav.dpad_pad = s_pad[0];
    if (s_nav.dpad && s_nav.focus == C_CARD) {
        u32 d = g_pad[s_pad[0]].down;
        if (d & BTN_LEFT) cycle(0, -1);
        if (d & BTN_RIGHT) cycle(0, 1);
        s_nav.ignore = BTN_LEFT | BTN_RIGHT;
    }
    int k = ui_nav(&s_nav);
    switch (k) {
        case C_CARD: if (s_nav.dpad) s_nav.focus = C_START; break;
        case C_MINUS: s_count--; fix_cpus(); break;
        case C_PLUS: s_count++; fix_cpus(); break;
        case C_LVL0: case C_LVL1: case C_LVL2: s_skill = k - C_LVL0; break;
        case C_LESS: s_len--; break;
        case C_MORE: s_len++; break;
        case C_START: start(); break;
    }
    update_enabled();
}


// ---------------------------------------------------------------- drawing

static void entry_caption(int slot, char* out, int n) {
    int e = s_pick[slot], R = g_save.roster_count;
    if (e == entry_random()) snprintf(out, n, "Random pick");
    else if (e < R) snprintf(out, n, "My Peb  %d / %d", e + 1, R);
    else snprintf(out, n, "Guest  %d / %d", e - R + 1, peb_sample_count());
}

static const char* seat_name(int i) {
    if (i < s_nh) return s_pick[i] == entry_random() ? "Random" : entry_peb(s_pick[i])->name;
    return i < s_count && s_cpu[i] >= 0 ? peb_sample(s_cpu[i])->name : NULL;
}

static void draw_slot(int i, float name_size) {
    float x = s_cx + i * (s_cw + seat_gap()), y = s_cy, w = s_cw, h = s_ch;
    float ap = ui_appear(0.03f + i * 0.05f);
    if (ap <= 0) return;
    float e = ease_out_cubic(ap);
    x += (1 - e) * 60;
    float a = saturate(ap * 1.8f);
    bool human = i < s_nh, playing = i < s_count, cpu = playing && !human;
    float jt = human ? app_time() - s_join_t[i] : 10;
    GXColor col = PLAYER_COLORS[i], dk = PLAYER_COLORS_DARK[i];
    char tag[8];
    snprintf(tag, sizeof tag, "P%d", (i + 1) % 10);
    // the seat bar overhangs its card by the same 3 px on both sides, slant included
    float sk = 8, bar_x = x - 3, bar_w = w + 6 - sk;
    // a seat that changes hands settles in instead of switching over
    int now = human ? 2 : cpu;
    if (now != s_was[i]) { s_was_t[i] = s_was[i] < 0 ? -10 : app_time(); s_was[i] = now; }
    float fresh = ease_out_cubic(saturate((app_time() - s_was_t[i]) / 0.22f));
    // the card stays solid: a portrait cannot fade with it
    if (fresh < 1) { y += (1 - fresh) * 8; if (!playing) a *= 0.35f + 0.65f * fresh; }
    if (!playing) {
        d2_rrect(x, y, w, h, UI_R, rgba(14, 22, 36, (u8)(150 * a)));
        ui_outline(x, y, w, h, UI_R, 1, rgba(255, 255, 255, (u8)(60 * a)));
        d2_skew_rect(bar_x, y - 6, bar_w, 34, sk, ui_fade(with_alpha(col, 0.35f), a));
        ui_display(tag, x + 14, y + 11, 26, ALIGN_LEFT, rgba(255, 255, 255, (u8)(140 * a)), NO_OUTLINE);
        float cy = y + h * 0.46f;
        float pulse = 0.6f + 0.4f * sinf(app_time() * 2.6f + i);
        d2_ring(x + w * 0.5f, cy, 24, 2, 0, TAU_F, rgba(255, 255, 255, (u8)(120 * a * pulse)));
        d2_rect(x + w * 0.5f - 9, cy - 1.5f, 18, 3, rgba(255, 255, 255, (u8)(200 * a)));
        d2_rect(x + w * 0.5f - 1.5f, cy - 9, 3, 18, rgba(255, 255, 255, (u8)(200 * a)));
        ui_caps("Open", x + w * 0.5f, cy + 46, 13, ALIGN_CENTER, rgba(255, 255, 255, (u8)(200 * a)));
        float jw = hud_glyph_text_width("[A] to join", 15);
        hud_glyph_text("[A] to join", x + w * 0.5f - jw * 0.5f, y + h - 28, 15, ALIGN_LEFT, rgba(255, 255, 255, (u8)(220 * a)), NO_OUTLINE);
        return;
    }
    ui_panel(x, y + 10, w, h - 10, UI_R, a);   // its corner would show beside the slant of the bar
    // seat bar: color = seat, text says who sits there
    GXColor bar = human ? col : UI_DARK2;
    ui_skew_shadow(bar_x, y - 6, bar_w, 34, sk, a);
    d2_skew_rect_grad(bar_x, y - 6, bar_w, 34, sk, ui_fade(ui_lighten(bar, 0.08f), a), ui_fade(ui_darken(bar, 0.08f), a));
    if (!human) d2_skew_rect(bar_x, y - 6, 12, 34, sk, ui_fade(col, a));
    ui_display(human ? tag : "CPU", x + (human ? 14 : 20), y + 11, 26, ALIGN_LEFT, ui_fade(ink_on(bar), a), NO_OUTLINE);
    if (cpu) ui_caps(LEVEL[s_skill], x + w - 12, y + 11, 12, ALIGN_RIGHT, ui_fade(rgba(255, 255, 255, 220), a));
    if (jt < 0.5f) ui_outline(x - 2, y - 2, w + 4, h + 4, UI_R + 2, 3, with_alpha(col, (1 - jt / 0.5f) * a));
    // portrait stage in the seat color
    float px = x + 6, py = y + 40, pw = w - 12, ph = PORTRAIT_H;
    GXColor g0 = human ? ui_lighten(col, 0.3f) : rgb(196, 204, 216), g1 = human ? dk : rgb(120, 130, 148);
    d2_rrect_grad(px, py, pw, ph, 4, ui_fade(g0, a), ui_fade(g1, a));
    d2_circle(px + pw * 0.5f, py + ph * 0.42f, ph * 0.36f, rgba(255, 255, 255, (u8)(40 * a)));
    const Peb* p = NULL;
    bool rnd = human && s_pick[i] == entry_random();
    if (human && !rnd) p = entry_peb(s_pick[i]);
    if (cpu && s_cpu[i] >= 0) p = peb_sample(s_cpu[i]);
    float ct = human ? app_time() - s_pick_t[i] : 10;
    float slide = ct < 0.2f ? (1 - ease_out_cubic(ct / 0.2f)) * s_pick_dir[i] * 22 : 0;
    float pa = ct < 0.2f ? 0.4f + 0.6f * ct / 0.2f : 1;
    if (ap >= 0.5f && e > 0.95f) {
        if (rnd) {
            ui_dice(px + pw * 0.5f - 16 + slide, py + ph * 0.5f + 8, 40, -0.25f, pa);
            ui_dice(px + pw * 0.5f + 18 + slide, py + ph * 0.5f - 12, 40, 0.3f, pa);
        } else if (p) {
            PebFace face = (human && (jt < 1.0f || ct < 0.8f)) ? FACE_HAPPY : FACE_AUTO;
            // the portrait is square: as big as the stage allows, centered in it
            float sq = minf(pw, ph);
            peb_portrait(p, face, px + (pw - sq) * 0.5f + slide, py + (ph - sq), sq, sq, app_time() + i * 1.7f);
        }
    }
    // name plate
    float ny = py + ph + 20;
    if (seat_name(i)) ui_display(seat_name(i), x + w * 0.5f, ny, name_size, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
    char cap[32];
    if (human) entry_caption(i, cap, sizeof cap);
    else snprintf(cap, sizeof cap, "Guest");
    ui_caps(cap, x + w * 0.5f, ny + 22, 12, ALIGN_CENTER, ui_fade(UI_INK_SOFT, a));
    if (human) {
        for (int k = 0; k < 2; k++) {
            UiBtn* b = &s_arrow[i][k];
            // the arrow nudges the way it was last turned
            float nudge = ct < 0.2f && (s_pick_dir[i] > 0) == k ? sinf(ct / 0.2f * PI_F) * (k ? 3 : -3) : 0;
            ui_plate(b->x + (1 - e) * 60 + nudge, b->y + (1 - fresh) * 8, b->w, b->h, k ? UI_NEXT : UI_PREV, false, true, b->hover, ui_btn_xf(b).a * a);
        }
    }
    if (i == 0 && s_nav.focus == C_CARD) ui_focus_ring(x, y - 6, w, h + 6, UI_R, s_btn[C_CARD].hover * a);
}

static void draw_segment(int idx, const char* label, bool on) {
    UiBtn* b = &s_btn[idx];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    float sk = 8, w = b->w - 7 - sk, h = b->h, x = b->x + xf.slide, y = b->y;
    if (b->enabled) ui_slab_focus(x, y, w, h, sk, b->hover * xf.a);
    if (on) d2_skew_rect_grad(x, y, w, h, sk, ui_fade(UI_ACCENT_LT, xf.a), ui_fade(UI_ACCENT_DK, xf.a));
    else d2_skew_rect(x, y, w, h, sk, ui_fade(UI_FILL, xf.a));
    GXColor fg = on ? WHITE : b->enabled ? UI_INK : UI_INK_FAINT;
    ui_display(label, x + w * 0.5f + sk * 0.5f, y + h * 0.5f, s_seg_size, ALIGN_CENTER, ui_fade(fg, xf.a), NO_OUTLINE);
}

static void draw_step(int idx, bool plus) {
    UiBtn* b = &s_btn[idx];
    UiXf xf = ui_btn_xf(b);
    if (xf.a <= 0.01f) return;
    ui_plate(b->x + xf.slide, b->y, b->w, b->h, plus ? UI_PLUS : UI_MINUS, false, b->enabled, b->hover, saturate(xf.a * (b->enabled ? 1 : 1.8f)));
}

// a number between its two buttons
static void draw_count(int minus, int n, float cy, float a) {
    const UiBtn *l = &s_btn[minus], *r = &s_btn[minus + 1];
    char num[4];
    snprintf(num, sizeof num, "%d", n % 100);
    ui_display(num, (l->x + l->w + r->x) * 0.5f - 1, cy, 30, ALIGN_CENTER, ui_fade(UI_INK, a), NO_OUTLINE);
    draw_step(minus, false);
    draw_step(minus + 1, true);
}

static void draw(void) {
    ui_frame_begin();
    ui_backdrop(0.9f);
    char sub[40] = "Free Play";
    // a game takes about two and a half minutes with everything around it
    if (g_flow.party) snprintf(sub, sizeof sub, "Party Mode \xb7 about %d minutes", (int)roundf(len_option(s_len) * 0.52f) * 5);
    ui_header("Players", sub);
    const char* names[MAX_PLAYERS];
    for (int i = 0; i < MAX_PLAYERS; i++) names[i] = seat_name(i);
    float name_size = ui_row_display_fit(names, MAX_PLAYERS, 27, s_cw - 20);
    for (int i = 0; i < MAX_PLAYERS; i++) draw_slot(i, name_size);

    float pa = ui_appear(0.16f);
    ui_panel(s_panel_x, s_panel_y, s_panel_w, s_panel_h, UI_R, pa);
    float cy = s_panel_y + s_panel_h * 0.5f;
    ui_caps("Players", s_group_x[0], cy, 13, ALIGN_LEFT, ui_fade(UI_INK_SOFT, pa));
    draw_count(C_MINUS, s_count, cy, pa);
    bool cpus = s_count > s_nh;
    ui_caps(cpu_caption(), s_group_x[1], cy, 13, ALIGN_LEFT, ui_fade(cpus ? UI_INK_SOFT : UI_INK_FAINT, pa));
    for (int i = 0; i < 3; i++) draw_segment(C_LVL0 + i, LEVEL[i], cpus && s_skill == i);
    if (lengths()) {
        ui_caps("Games", s_group_x[2], cy, 13, ALIGN_LEFT, ui_fade(UI_INK_SOFT, pa));
        draw_count(C_LESS, len_option(s_len), cy, pa);
    }
    ui_button(&s_btn[C_START], g_flow.party ? "Start Party" : "Choose a Game", UI_PRIMARY, -1, s_nav.focus == C_START);
    ui_footer("[A] Join   [B] Back");
    ui_remote_overlays();
    for (int c = MAX_PLAYERS - 1; c >= 0; c--) {
        int slot = -1;
        for (int i = 0; i < s_nh; i++) if (s_pad[i] == c) slot = i;
        if (slot >= 0) ui_pointer_slot(c, slot);
        else if (g_pad[c].connected && g_pad[c].ptr_valid) d2_pointer(g_pad[c].px, g_pad[c].py, c, 0, 0.45f);
    }
}

const Scene scene_players = {"players", enter, update, draw, keep};
