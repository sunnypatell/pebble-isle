// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// bonfire beat hud: a lane from the fire to each player's drum, the shared fire meter, section
// calls, the count-in, stage cards and the timing setup. the drum, the hands and the sound
// carry the feedback first; this stays quiet and readable from the couch
#include "beat.h"
#include "../../core/draw2d.h"
#include "../../core/hud.h"
#include "../../core/labels.h"
#include "../../core/mem.h"

#include <stdio.h>

#define B g_bt

static const char* const GRADE_NAME[G_COUNT + 1] = {"PERFECT", "GREAT", "GOOD", "MISS", "EXTRA HIT"};
static const GXColor GRADE_COL[G_COUNT + 1] = {{255, 214, 102, 255}, {150, 228, 170, 255}, {176, 206, 236, 255}, {244, 128, 112, 255}, {244, 128, 112, 255}};
static const float FIRE_AT[4] = {0, 0.25f, 0.5f, 0.8f};

// ---------------------------------------------------------------- sprites

// notes and rings are drawn as single textured quads: a tessellated antialiased circle costs a
// sine and a cosine per vertex, and a busy chart puts a few hundred of them on screen
enum { SPR_DISC, SPR_CENTRE, SPR_RIM, SPR_SLAP, SPR_RING, SPR_RING_THIN, SPR_GLOW, SPR_COUNT };
#define SPR_N 64
static Texture s_spr[SPR_COUNT];
// a lane's dark track and the colored thread down its middle: they rise out of the firelight and
// widen toward the drum
enum { LANE_TRACK, LANE_THREAD, LANE_COUNT };
#define LANE_W 128
#define LANE_H 64
static Texture s_lane[LANE_COUNT];

static float cover(float d) { return saturate(0.5f - d); }   // d in texels, signed distance to the edge

static void spr_fill(u8* px, int kind) {
    const float c = SPR_N * 0.5f, R = SPR_N * 0.5f - 2;
    for (int y = 0; y < SPR_N; y++)
        for (int x = 0; x < SPR_N; x++) {
            float dx = x + 0.5f - c, dy = y + 0.5f - c, r = sqrtf(dx * dx + dy * dy), u = r / R;
            float cr = 255, cg = 255, cb = 255, a = 0;
            switch (kind) {
                case SPR_DISC: a = cover(r - R); break;
                case SPR_GLOW: a = powf(saturate(1 - u), 2.2f); break;
                case SPR_RING: a = cover(r - R) * cover((R - 9) - r); break;
                case SPR_RING_THIN: a = cover(r - R) * cover((R - 4) - r); break;
                case SPR_CENTRE: {
                    // an ember: white-hot core, orange body, a dark rim that holds it off the sand
                    float body = cover(r - (R - 3)), rim = cover(r - R);
                    float k = saturate(u * 1.15f);
                    cr = lerpf(255, 238, k);
                    cg = lerpf(246, 112, k * k);
                    cb = lerpf(220, 34, k);
                    float edge = smoothstep(0.80f, 0.93f, u);
                    cr = lerpf(cr, 40, edge * (1 - body) + 0 * edge);
                    float sp = 1 - edge * (1 - body);
                    cr *= sp; cg *= sp; cb *= sp;
                    a = maxf(body, rim * 0.75f);
                    break;
                }
                case SPR_RIM:
                case SPR_SLAP: {
                    float ring = cover(r - (R - 6)) * cover((R - 17) - r);
                    float dark = cover(r - R) * (1 - ring);
                    cr = 196 * ring + 14 * dark;
                    cg = 234 * ring + 22 * dark;
                    cb = 255 * ring + 38 * dark;
                    a = ring + dark * (r < R - 16 ? 0.45f : 0.8f);
                    if (kind == SPR_SLAP) {
                        // four short points on the diagonals: the slap's crack
                        float an = atan2f(dy, dx) + PI_F * 0.25f;
                        float m = fabsf(sinf(an * 2.0f));
                        float spike = cover(fabsf(m) * r * 1.2f - 1.5f) * (r > R - 7 && r < R + 0 ? 1 : 0);
                        if (spike > a * 0.5f) { cr = 236; cg = 248; cb = 255; a = maxf(a, spike); }
                    }
                    break;
                }
            }
            u8* q = px + (y * SPR_N + x) * 4;
            q[0] = (u8)clampf(cr, 0, 255);
            q[1] = (u8)clampf(cg, 0, 255);
            q[2] = (u8)clampf(cb, 0, 255);
            q[3] = (u8)(255 * saturate(a));
        }
}

static float lane_w(float u) { return lerpf(4.0f, 15.0f, u); }   // half width, ui px

static void lane_fill(u8* px, int kind) {
    for (int y = 0; y < LANE_H; y++)
        for (int x = 0; x < LANE_W; x++) {
            float u = (x + 0.5f) / LANE_W, v = fabsf(y + 0.5f - LANE_H * 0.5f);
            float half = lane_w(u) / 15.0f * (LANE_H * 0.5f - 2);
            float a = kind == LANE_TRACK ? cover(v - half) * smoothstep(0.02f, 0.36f, u) : cover(v - half * 0.17f) * smoothstep(0.42f, 0.9f, u);
            u8* q = px + (y * LANE_W + x) * 4;
            q[0] = q[1] = q[2] = 255;
            q[3] = (u8)(255 * a);
        }
}

void hud_sprites_init(void) {
    u8* px = pi_alloc(LANE_W * LANE_H * 4, 32, "beat hud sprites");
    for (int k = 0; k < SPR_COUNT; k++) {
        spr_fill(px, k);
        tex_create_mip(&s_spr[k], SPR_N, SPR_N, px, GX_TF_RGBA8, false, 4);
    }
    for (int k = 0; k < LANE_COUNT; k++) {
        lane_fill(px, k);
        tex_create_mip(&s_lane[k], LANE_W, LANE_H, px, GX_TF_IA8, false, 3);
    }
    pi_free(px);
}

void hud_sprites_free(void) {
    for (int k = 0; k < SPR_COUNT; k++) tex_free(&s_spr[k]);
    for (int k = 0; k < LANE_COUNT; k++) tex_free(&s_lane[k]);
}

static void spr(int k, float x, float y, float r, GXColor c) { d2_image(&s_spr[k], x - r, y - r, r * 2, r * 2, c); }

static const char* seat_name(int i) {
    const Peb* p = g_art.seat[i].peb;
    return p && p->name[0] ? p->name : "Guest";
}

// ---------------------------------------------------------------- lanes

typedef struct { float fx, fy, hx, hy, dx, dy, nx, ny, len; bool ok; } Lane;

static Lane lane_of(int i) {
    Lane L;
    memset(&L, 0, sizeof L);
    ArtSeat* S = &g_art.seat[i];
    float fx, fy;
    if (!gfx_project(circ_w(v3(0, 0.30f, 0)), &fx, &fy)) return L;
    if (!gfx_project(circ_w(v3_add(S->drum, v3(0, DRUM_H * S->drum_sy, 0))), &L.hx, &L.hy)) return L;
    float dx = L.hx - fx, dy = L.hy - fy, d = sqrtf(dx * dx + dy * dy);
    if (d < 1) return L;
    L.dx = dx / d;
    L.dy = dy / d;
    L.nx = -L.dy;
    L.ny = L.dx;
    // notes leave the fire from the edge of the flames
    L.len = d - 34;
    L.fx = L.hx - L.dx * L.len;
    L.fy = L.hy - L.dy * L.len;
    L.ok = L.len > 50;
    return L;
}

static void lane_pt(const Lane* L, float u, float* x, float* y) {
    *x = L->fx + L->dx * L->len * u;
    *y = L->fy + L->dy * L->len * u;
}

static void band(const Lane* L, float u0, float u1, float w0, float w1, GXColor c) {
    float x0, y0, x1, y1;
    lane_pt(L, u0, &x0, &y0);
    lane_pt(L, u1, &x1, &y1);
    float q[8] = {x0 + L->nx * w0, y0 + L->ny * w0, x1 + L->nx * w1, y1 + L->ny * w1, x1 - L->nx * w1, y1 - L->ny * w1, x0 - L->nx * w0, y0 - L->ny * w0};
    d2_poly(q, 4, c);
}

static void draw_note(const Note* n, float x, float y, float r, float a) {
    u8 A = (u8)(255 * a);
    if (n->flags & (NF_ACCENT | NF_UNISON)) spr(SPR_GLOW, x, y, r * 2.1f, rgba(255, 170, 80, (u8)(90 * a)));
    if (n->uni >= 0) spr(SPR_RING_THIN, x, y, r + 5.5f, rgba(255, 214, 102, (u8)(240 * a)));
    if (n->type == HIT_CENTER || n->kind == NT_ROLL) spr(SPR_CENTRE, x, y + 0.5f, r + 1.5f, rgba(255, 255, 255, A));
    else spr((n->flags & NF_SLAP) ? SPR_SLAP : SPR_RIM, x, y + 0.5f, r + 1.5f, rgba(255, 255, 255, A));
}

static float s_awake[SEATS];       // how present each lane is, 0..1

static void draw_lane(int i) {
    Player* P = &B.pl[i];
    ArtSeat* S = &g_art.seat[i];
    Lane L = lane_of(i);
    if (!L.ok) return;
    // a guest's lane only shows while they call or solo, in a neutral tone so it never reads as a player
    bool guest = !P->scoring;
    GXColor pc = guest ? rgba(214, 196, 176, (u8)(255 * S->spot)) : PLAYER_COLORS[i];
    if (guest && S->spot < 0.05f) return;
    // drawn on the console clock: a tv that delays the picture delays the sound with it
    float now = B.beat, ab = beat_approach();
    // the lanes come up once the opening shot has settled
    float up = smoothstep(beat_intro_end() - 0.6f, beat_intro_end() + 0.6f, now);
    // while others call or solo this lane steps back, until a note of its own is on the way
    bool busy = (P->next < B.nn[i] && B.note[i][P->next].beat < now + ab + 0.3f) || (P->next > 0 && now - B.note[i][P->next - 1].beat < 0.8f) || P->rolling;
    s_awake[i] = approach(s_awake[i], busy ? 1.0f : 0.4f, 7.0f);
    float spot = S->spot, ga = (guest ? 0.75f * spot : s_awake[i]) * up, R = 15;
    if (up <= 0.01f) return;
    // the track, up to the edge of the drum's ring and ruled on every beat
    float tl = L.len - R - 4, mx = L.fx + L.dx * tl * 0.5f, my = L.fy + L.dy * tl * 0.5f, an = atan2f(L.dy, L.dx);
    d2_image_rot(&s_lane[LANE_TRACK], mx, my, tl, 32, an, rgba(14, 9, 6, (u8)((104 + 30 * spot) * ga)));
    d2_image_rot(&s_lane[LANE_THREAD], mx, my, tl, 32, an, with_alpha(pc, (0.42f + 0.3f * spot) * ga));
    float ring_u = tl / L.len;
    for (float bt = ceilf(now); bt < now + ab; bt += 1) {
        float u = 1 - (bt - now) / ab;
        if (u < 0.04f || u > ring_u) continue;
        bool bar = fmodf(bt, 4.0f) < 0.01f;
        float x, y, w = lane_w(u);
        lane_pt(&L, u, &x, &y);
        d2_line(x - L.nx * w, y - L.ny * w, x + L.nx * w, y + L.ny * w, bar ? 1.6f : 1.0f,
                rgba(255, 230, 200, (u8)((bar ? 70 : 34) * ga * smoothstep(0.04f, 0.2f, u))));
    }
    // the target: the drumhead's rim in the player's colour, brighter as a note closes in
    float near = 0;
    if (P->next < B.nn[i]) near = 1 - saturate(fabsf(B.note[i][P->next].beat - now) / 0.5f);
    float hit = P->grade_t < 0.22f && P->last_grade >= 0 && P->last_grade < G_MISS ? 1 - P->grade_t / 0.22f : 0;
    // a dark halo outside the rim for contrast; the drumhead itself stays clear so its flash reads
    spr(SPR_RING, L.hx, L.hy, R + 5.5f, rgba(10, 6, 4, (u8)(110 * ga)));
    spr(SPR_RING, L.hx, L.hy, R + 3.5f, with_alpha(pc, (0.8f + 0.2f * near) * ga));
    spr(SPR_RING_THIN, L.hx, L.hy, R - 2.0f, rgba(255, 248, 236, (u8)((110 + 120 * near) * ga)));
    if (hit > 0) spr(SPR_RING_THIN, L.hx, L.hy, R + 5 + 15 * (1 - hit), rgba(255, 236, 190, (u8)(220 * hit)));
    // rolls under the notes
    for (int k = P->next > 0 ? P->next - 1 : 0; k < B.nn[i]; k++) {
        const Note* n = &B.note[i][k];
        if (n->beat > now + ab) break;
        if (n->kind != NT_ROLL || n->end < now - 0.1f) continue;
        float u0 = 1 - (n->end - now) / ab, u1 = 1 - (n->beat - now) / ab;
        u0 = clampf(u0, 0.02f, 1);
        u1 = clampf(u1, 0.02f, 1);
        bool live = P->rolling && P->roll == k;
        float a = smoothstep(0.0f, 0.15f, u0);
        float w = 6.5f;
        GXColor c = live ? rgba(255, 196, 96, (u8)(235 * a)) : rgba(236, 120, 44, (u8)(190 * a));
        band(&L, u0, u1, w * lerpf(0.7f, 1, u0), w * lerpf(0.7f, 1, u1), c);
        float x, y;
        lane_pt(&L, u0, &x, &y);
        spr(SPR_DISC, x, y, w * lerpf(0.7f, 1, u0) + 1, c);
        lane_pt(&L, u1, &x, &y);
        if (live) spr(SPR_DISC, x, y, w + 1, c);
        // the stripes of a roll scroll toward the drum
        for (float s = ceilf(now * 4) / 4; s <= n->end; s += 0.25f) {
            if (s < n->beat) continue;
            float u = 1 - (s - now) / ab;
            if (u < u0 || u > u1) continue;
            float sx, sy;
            lane_pt(&L, u, &sx, &sy);
            float ww = w * lerpf(0.7f, 1, u) * 0.8f;
            d2_line(sx - L.nx * ww, sy - L.ny * ww, sx + L.nx * ww, sy + L.ny * ww, 1.4f, rgba(255, 240, 200, (u8)(140 * a)));
        }
    }
    // notes, far first so near ones sit on top
    int last = P->next;
    while (last < B.nn[i] && B.note[i][last].beat <= now + ab) last++;
    for (int k = last - 1; k >= P->next; k--) {
        if (P->judged[k]) continue;
        const Note* n = &B.note[i][k];
        float db = n->beat - now;
        if (db < -W_MISS / beat_spb()) continue;
        float u = 1 - db / ab;
        float x, y;
        lane_pt(&L, minf(u, 1.08f), &x, &y);
        float a = smoothstep(0.0f, 0.14f, u) * (db < 0 ? saturate(1 + db / (W_MISS / beat_spb())) : 1);
        if (guest) a *= 0.7f * S->spot;
        // sparse guides: the note fades halfway and the ear does the rest
        if (B.sparse) a *= 1 - smoothstep(0.38f, 0.6f, u);
        if (a <= 0.01f) continue;
        float r = ((n->flags & (NF_ACCENT | NF_UNISON)) ? 11.5f : 9.5f) * lerpf(0.62f, 1.0f, saturate(u));
        if (n->flags & NF_SOLO) r *= 1.1f;
        draw_note(n, x, y, r, a);
    }
}

// judgement: the grade pops up beside the drum with a quiet early or late, or the button a wrong
// stroke should have been. it stays off the lane and off the drummer's face
static void draw_grade(int i) {
    Player* P = &B.pl[i];
    Lane L = lane_of(i);
    if (!L.ok) return;
    const GXColor ink = rgba(26, 14, 8, 220);
    if (P->last_grade >= 0 && P->grade_t < 0.6f) {
        float t = P->grade_t, a = 1 - smoothstep(0.4f, 0.6f, t), size = 18 * (1 + 0.2f * (1 - ease_out_cubic(saturate(t / 0.1f))));
        const char* word = GRADE_NAME[P->last_grade];
        const char* sub = P->last_grade == G_GREAT || P->last_grade == G_GOOD ? (P->last_err < 0 ? "early" : "late")
                        : P->last_grade == G_MISS && P->why == WHY_CENTER     ? "[A]"
                        : P->last_grade == G_MISS && P->why == WHY_RIM        ? "[B]" : "";
        text_font(FONT_DISPLAY);
        float w0 = text_width(word, 18), fire = L.dx < 0 ? 1.0f : -1.0f;
        text_font(FONT_UI);
        float w1 = sub[0] ? 5 + hud_glyph_text_width(sub, 14) : 0;
        // near side: above the drum and off the hat; across the fire: beside the ring
        bool across = L.dy < -0.2f;
        float x = L.hx + (across ? fire * 25 : -fire * 10) - (fire < 0 ? w0 + w1 : 0);
        float y = L.hy - (across ? 13 : 31) - 4 * ease_out_cubic(saturate(t / 0.2f));
        text_font(FONT_DISPLAY);
        text_draw(word, x + w0 * 0.5f, y, size, ALIGN_CENTER, with_alpha(signal_color(GRADE_COL[P->last_grade]), a), with_alpha(ink, a * 0.86f));
        text_font(FONT_UI);
        if (sub[0]) hud_glyph_text(sub, x + w0 + 5, y + 1, 14, ALIGN_LEFT, rgba(255, 240, 222, (u8)(235 * a)), with_alpha(ink, a * 0.8f));
    }
    // the streak counts up on the drum itself
    if (P->combo >= 8 && B.phase == PH_PLAY) {
        char n[8];
        snprintf(n, sizeof n, "%d", P->combo % 1000);
        float pop = P->combo % 10 == 0 ? 1 - saturate(P->grade_t / 0.3f) : 0;
        text_font(FONT_DISPLAY);
        text_draw(n, L.hx, L.hy + (L.dy < -0.2f ? 25 : 29), 17 * (1 + 0.45f * pop), ALIGN_CENTER, color_lerp(rgb(255, 240, 222), rgb(255, 206, 96), pop), ink);
        text_font(FONT_UI);
    }
}

// ---------------------------------------------------------------- tags over the drummers

static void draw_tags(void) {
    labels_begin();
    // names over heads while the song settles in; after that only the call and the solo are tagged
    bool intro = B.beat < B.ch.lead_in * 4 + 6;
    const Section* S = B.sec >= 0 ? &B.ch.sec[B.sec] : NULL;
    int bar = S ? (int)floorf(B.beat / 4.0f) - S->bar0 : -1;
    for (int i = 0; i < SEATS; i++) {
        ArtSeat* A = &g_art.seat[i];
        Player* P = &B.pl[i];
        float x, y;
        if (!gfx_project(circ_w(art_head(i)), &x, &y)) continue;
        // tags stay inside the title-safe area
        if (x < UI_SAFE_X + 30 || x > UI_W - UI_SAFE_X - 30 || y < UI_SAFE_Y + 70 || y > HUD_CHIPS_TOP - 10) continue;
        const char* role = NULL;
        if (S && B.phase == PH_PLAY && bar >= 0 && bar < 4) {
            if (S->role == SEC_SOLO && S->solo[bar] == i) role = "SOLO";
            if (S->role == SEC_CALL && (bar & 1) == 0 && S->lead == i) role = "CALL";
        }
        char txt[16];
        if (P->scoring && (intro || role || P->autop)) {
            if (role) snprintf(txt, sizeof txt, "%s", role);
            else if (P->autop) snprintf(txt, sizeof txt, "P%d (CPU)", i + 1);
            else snprintf(txt, sizeof txt, P->human ? "P%d" : "CPU", i + 1);
            labels_add(i, x, y, txt, PLAYER_COLORS[i], WHITE, role ? 3 : 2, role ? 1.0f : 0.85f);
        } else if (role) {
            labels_add(i, x, y, role, rgb(70, 60, 56), WHITE, 1, 0.9f * A->spot);
        }
    }
    labels_draw();
    for (int i = 0; i < B.n; i++) draw_grade(i);
}

// ---------------------------------------------------------------- the fire meter

static void draw_fire_meter(void) {
    const float PW = 288, PH = 30, w = 168, h = 10, py = UI_SAFE_Y + 2;
    // a 4:3 screen has no room for the stage plate beside a centred meter: the section calls need the middle
    float px = B.ladder && UI_W < 800 ? UI_W - UI_SAFE_X - 6 - PW : UI_W * 0.5f - PW * 0.5f;
    float x = px + 60, y = py + (PH - h) * 0.5f;
    float pop = B.tier_t < 0.4f && B.tier_dir > 0 ? 1 - B.tier_t / 0.4f : 0;
    d2_shadow(px, py + 3, PW, PH, 6, 10, rgba(0, 0, 0, 90));
    d2_rrect(px, py, PW, PH, 6, rgba(22, 16, 14, 212));
    text_font(FONT_DISPLAY);
    text_draw("FIRE", px + 14, py + PH * 0.5f + 1, 18, ALIGN_LEFT, rgb(244, 218, 188), NO_OUTLINE);
    float fill = saturate(B.heat);
    d2_rrect(x, y, w, h, 3, rgba(66, 48, 40, 255));
    if (fill > 0.02f) d2_rrect_grad(x, y, w * fill, h, 3, rgb(255, 196, 92), rgb(222, 92, 30));
    for (int t = 1; t < 4; t++) {
        float mx = x + w * FIRE_AT[t];
        d2_line(mx, y - 2, mx, y + h + 2, 1.5f, B.heat >= FIRE_AT[t] ? rgba(255, 240, 210, 220) : rgba(150, 130, 120, 200));
    }
    char m[16];
    snprintf(m, sizeof m, "x%d", clampi(B.tier + 1, 1, 4));
    GXColor mc = B.tier >= 3 ? rgb(255, 214, 102) : B.tier >= 1 ? rgb(255, 170, 90) : rgb(220, 200, 186);
    text_draw(m, px + PW - 30, py + PH * 0.5f + 1, 24 * (1 + 0.3f * pop), ALIGN_CENTER, mc, rgba(30, 14, 8, 220));
    text_font(FONT_UI);
}

// ---------------------------------------------------------------- section calls

#define CAPTION_Y (UI_SAFE_Y + 58)

static float together_a(void) {
    if (!B.uni_last_ok || B.phase != PH_PLAY) return 0;
    return saturate(B.uni_t / 0.06f) * (1 - smoothstep(0.8f, 1.1f, B.uni_t));
}

static void draw_caption(void) {
    if (B.phase != PH_PLAY || B.sec < 0) return;
    const Section* S = &B.ch.sec[B.sec];
    float b = B.beat;
    int bar = (int)floorf(b / 4.0f) - S->bar0;
    char line[48] = {0}, sub[48] = {0};
    float t = B.sec_t;
    if (S->role == SEC_CALL) {
        snprintf(line, sizeof line, "CALL AND ANSWER");
        snprintf(sub, sizeof sub, "%s calls, the circle answers", seat_name(S->lead));
    } else if (S->role == SEC_SOLO && bar >= 0 && bar < 4) {
        snprintf(line, sizeof line, "SOLOS");
        if (S->solo[bar] >= 0) snprintf(sub, sizeof sub, "%s takes the solo", seat_name(S->solo[bar]));
        else snprintf(sub, sizeof sub, "Everyone together");
        // each new soloist gets the caption back for a moment
        float bt = (b / 4.0f - floorf(b / 4.0f)) * 4 * beat_spb();
        if (bar > 0) t = minf(t, bt + 0.6f);
    } else if (S->role == SEC_FINALE) {
        snprintf(line, sizeof line, "FINALE");
        snprintf(sub, sizeof sub, B.fireworks ? "The fire is roaring. Bring it home." : "Bring it home together");
    } else {
        return;
    }
    float a = saturate(t * 5) * (1 - smoothstep(2.6f, 3.2f, t)) * (1 - together_a());
    if (a <= 0.01f) return;
    float y = CAPTION_Y;
    float slide = 14 * (1 - ease_out_cubic(saturate(t * 4)));
    text_font(FONT_DISPLAY);
    float tw = text_width(line, 21);
    d2_skew_rect(UI_W * 0.5f - tw * 0.5f - 18 + slide, y - 13, tw + 36, 26, 8, rgba(24, 16, 12, (u8)(190 * a)));
    d2_skew_rect(UI_W * 0.5f - tw * 0.5f - 18 + slide, y + 11, tw + 36, 2.5f, 1, rgba(240, 130, 52, (u8)(230 * a)));
    text_draw(line, UI_W * 0.5f + slide, y, 21, ALIGN_CENTER, rgba(255, 238, 214, (u8)(255 * a)), NO_OUTLINE);
    text_font(FONT_UI);
    if (sub[0]) text_draw(sub, UI_W * 0.5f, y + 27, 17, ALIGN_CENTER, rgba(255, 236, 214, (u8)(240 * a)), rgba(16, 10, 6, (u8)(190 * a)));
}

static void draw_together(void) {
    float t = B.uni_t, a = together_a();
    if (a <= 0.01f) return;
    // the bonus every player just shared, on the caption's spot: clear of the flames and the grades
    char num[16], pp[24];
    fmt_int(num, sizeof num, B.pl[0].pop_pts);
    snprintf(pp, sizeof pp, "+%s each", num);
    float s = 1 + 0.2f * (1 - ease_out_back(saturate(t / 0.25f))), cx = UI_W * 0.5f, y = CAPTION_Y;
    text_font(FONT_DISPLAY);
    float w = text_width("TOGETHER", 27) + 44;
    d2_skew_rect(cx - w * 0.5f, y - 15, w, 49, 12, rgba(24, 16, 12, (u8)(214 * a)));
    d2_skew_rect(cx - w * 0.5f, y + 34, w, 2.5f, 1, rgba(255, 206, 96, (u8)(240 * a)));
    text_draw("TOGETHER", cx, y, 27 * s, ALIGN_CENTER, rgba(255, 216, 108, (u8)(255 * a)), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(pp, cx, y + 22, 16, ALIGN_CENTER, rgba(255, 244, 226, (u8)(255 * a)), NO_OUTLINE);
}

static void draw_count_in(void) {
    // big numbers on the four clicks of the song's own count-in bar, or on the three that lead
    // back in after a pause
    float c0 = (B.ch.lead_in - 1) * 4.0f, b = B.beat - c0;
    int from = 4;
    if (B.count_in) b = B.count_t / beat_spb(), from = 3;
    if (!B.live || b < 0 || b >= from || B.phase != PH_PLAY) return;
    int k = (int)floorf(b);
    float f = b - k;
    char s[2] = {(char)('0' + from - k), 0};
    float sc = 1 + 0.25f * (1 - ease_out_cubic(saturate(f / 0.25f)));
    text_font(FONT_DISPLAY);
    text_draw_shadowed(s, UI_W * 0.5f, UI_H * 0.36f, 64 * sc, ALIGN_CENTER, with_alpha(rgb(255, 240, 220), 1 - smoothstep(0.6f, 1.0f, f)), rgba(110, 44, 16, 255));
    text_font(FONT_UI);
}

static void draw_song_card(void) {
    // the song's name over the opening shot. a ladder stage has already introduced its own
    if (B.ladder || (B.phase != PH_PLAY && B.phase != PH_WAIT)) return;
    float t = B.live ? B.beat * beat_spb() : 0;
    float a = saturate((t - 0.4f) * 3) * (1 - smoothstep(5.0f, 6.0f, t));
    if (a <= 0.01f) return;
    float x = UI_SAFE_X + 14 - 10 * (1 - ease_out_cubic(saturate((t - 0.4f) * 2))), y = UI_SAFE_Y + 74;
    char bpm[24];
    snprintf(bpm, sizeof bpm, "%.0f BPM", B.bpm * B.tempo);
    text_font(FONT_DISPLAY);
    float tw = text_width(song_title(B.song), 32);
    d2_skew_shadow(x - 8, y - 17, tw + 44, 61, 14, 0, 12, rgba(0, 0, 0, (u8)(90 * a)));
    d2_skew_rect(x - 8, y - 21, tw + 44, 60, 14, rgba(20, 14, 12, (u8)(200 * a)));
    d2_skew_rect(x - 8, y + 39, tw + 44, 3, 1, rgba(240, 130, 52, (u8)(230 * a)));
    text_draw(song_title(B.song), x + 6, y, 32, ALIGN_LEFT, rgba(255, 240, 222, (u8)(255 * a)), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(bpm, x + 6, y + 25, 14, ALIGN_LEFT, rgba(250, 214, 178, (u8)(240 * a)), NO_OUTLINE);
}

// the controls, each beside the note it answers
static void draw_legend(float a) {
    if (a <= 0.01f) return;
    static const char* const LINE = "      [A] Center          [B] Rim     [1] Timing setup";
    hud_hint(LINE, a);
    float x = UI_W * 0.5f - hud_glyph_text_width(LINE, 18) * 0.5f, y = HUD_CHIPS_TOP - 28;
    float at[2] = {x + hud_glyph_text_width("      ", 18) - 14, x + hud_glyph_text_width("      [A] Center          ", 18) - 14};
    Note n = {.type = HIT_CENTER, .uni = -1};
    for (int k = 0; k < 2; k++) {
        // on the dark of a lane, the way they come up it
        spr(SPR_DISC, at[k], y, 10.5f, rgba(30, 20, 16, (u8)(255 * a)));
        draw_note(&n, at[k], y, 9.5f, a);
        n.type = HIT_RIM;
    }
}

// ---------------------------------------------------------------- ladder and calibration cards

static void panel(float cx, float cy, float w, float h, float a) {
    d2_shadow(cx - w * 0.5f, cy - h * 0.5f + 6, w, h, 8, 20, rgba(0, 0, 0, (u8)(120 * a)));
    d2_rrect(cx - w * 0.5f, cy - h * 0.5f, w, h, 8, rgba(250, 246, 240, (u8)(242 * a)));
    d2_rect(cx - w * 0.5f + 8, cy - h * 0.5f, w - 16, 3, rgba(232, 120, 48, (u8)(255 * a)));
}

static void draw_stage_card(void) {
    if (B.phase != PH_STAGE) return;
    float a = saturate(B.pt * 4) * (1 - smoothstep(STAGE_CARD_TIME - 0.35f, STAGE_CARD_TIME, B.pt));
    float cx = UI_W * 0.5f, cy = UI_H * 0.42f;
    panel(cx, cy, 380, 150, a);
    static const char* LEFT[4] = {"", "last try", "2 tries left", "3 tries for the whole ladder"};
    char top[64];
    snprintf(top, sizeof top, "STAGE %d / %d, %s", B.stage + 1, beat_stage_count(), LEFT[clampi(B.tries, 0, 3)]);
    text_draw(top, cx, cy - 50, 14, ALIGN_CENTER, rgba(150, 104, 80, (u8)(255 * a)), NO_OUTLINE);
    text_font(FONT_DISPLAY);
    text_draw(beat_stage_name(), cx, cy - 22, 32, ALIGN_CENTER, rgba(40, 30, 28, (u8)(255 * a)), NO_OUTLINE);
    text_font(FONT_UI);
    text_draw(beat_stage_goal(), cx, cy + 12, 17, ALIGN_CENTER, rgba(70, 60, 56, (u8)(255 * a)), NO_OUTLINE);
    char s[40];
    snprintf(s, sizeof s, "%s, %.0f BPM", song_title(beat_stage_song()), music_beatmap(beat_stage_song()) ? music_beatmap(beat_stage_song())->bpm * beat_stage_tempo() : 0);
    text_draw(s, cx, cy + 40, 14, ALIGN_CENTER, rgba(150, 104, 80, (u8)(255 * a)), NO_OUTLINE);
    hud_hint("[A] Play   [1] Timing setup", a);
}

static void draw_stage_end(void) {
    if (B.phase != PH_STAGE_END) return;
    bool last = B.stage + 1 >= beat_stage_count();
    const char* t = B.stage_won ? (last ? "LADDER CLEAR" : "STAGE CLEAR") : B.tries > 1 ? "2 TRIES LEFT" : B.tries ? "LAST TRY" : "LADDER OVER";
    hud_banner(t, B.pt, B.stage_won ? rgb(232, 120, 48) : rgb(120, 110, 130));
    if (B.pt > 0.8f) {
        char p[48];
        beat_stage_progress(p, sizeof p);
        float a = saturate((B.pt - 0.8f) * 4);
        text_draw(p, UI_W * 0.5f, UI_H * 0.565f, 18, ALIGN_CENTER, rgba(255, 240, 222, (u8)(255 * a)), rgba(16, 10, 6, (u8)(200 * a)));
    }
}

static void draw_ladder_plate(void) {
    if (!B.ladder || (B.phase != PH_PLAY && B.phase != PH_WAIT)) return;
    char a[40], p[48];
    snprintf(a, sizeof a, "STAGE %d / %d  %s", B.stage + 1, beat_stage_count(), beat_stage_name());
    beat_stage_progress(p, sizeof p);
    // left of the fire meter
    float w = maxf(text_width(a, 14), text_width(p, 14)) + 28, x = UI_SAFE_X + 6, y = UI_SAFE_Y + 2;
    d2_shadow(x, y + 3, w, 44, 6, 10, rgba(0, 0, 0, 80));
    d2_rrect(x, y, w, 44, 6, rgba(22, 16, 14, 212));
    d2_rect(x, y + 8, 3, 28, rgb(232, 120, 48));
    text_draw(a, x + 14, y + 14, 14, ALIGN_LEFT, rgb(255, 238, 220), NO_OUTLINE);
    text_draw(p, x + 14, y + 31, 14, ALIGN_LEFT, rgba(236, 210, 186, 240), NO_OUTLINE);
}

static void draw_calib(void) {
    if (B.phase != PH_CALIB) return;
    float cx = UI_W * 0.5f, cy = UI_H * 0.44f;
    // the far drummer stands clear of the card, or on a 4:3 screen wholly behind it
    panel(cx, cy, UI_W < 800 ? 480 : 420, 204, 1);
    text_font(FONT_DISPLAY);
    text_draw("TIMING SETUP", cx, cy - 74, 28, ALIGN_CENTER, rgb(40, 30, 28), NO_OUTLINE);
    text_font(FONT_UI);
    GXColor body = rgb(70, 60, 56);
    if (B.cal_state == 0) {
        hud_glyph_text("Listen for the drum and tap [A] with every hit you hear.", cx, cy - 42, 16, ALIGN_CENTER, body, NO_OUTLINE);
        text_draw("Follow the sound, not the picture.", cx, cy - 20, 16, ALIGN_CENTER, body, NO_OUTLINE);
        // one dot per tap, placed by how late it was
        float x0 = cx - 170, x1 = cx + 170, y = cy + 26;
        d2_line(x0, y, x1, y, 2, rgba(180, 160, 150, 255));
        float zx = x0 + (x1 - x0) * (0.10f / 0.35f);
        d2_line(zx, y - 10, zx, y + 10, 2, rgb(232, 120, 48));
        text_draw("on the beat", zx, y + 21, 14, ALIGN_CENTER, rgb(150, 104, 80), NO_OUTLINE);
        text_draw("later", x1, y + 21, 14, ALIGN_RIGHT, rgb(150, 104, 80), NO_OUTLINE);
        for (int k = 0; k < B.cal_taps; k++) {
            float u = saturate((B.cal_err[k] + 0.10f) / 0.35f);
            spr(SPR_DISC, x0 + (x1 - x0) * u, y, 5, rgba(232, 120, 48, 200));
        }
        char c[40];
        if (B.beat < 15.0f) snprintf(c, sizeof c, "The drum comes in after the intro.");
        else snprintf(c, sizeof c, "%d of %d taps", B.cal_taps, CAL_TAPS);
        text_draw(c, cx, cy + 76, 15, ALIGN_CENTER, rgb(150, 104, 80), NO_OUTLINE);
        hud_hint("[A] Tap   [B] Cancel", 1);
    } else if (B.cal_state == 1) {
        char r[64];
        int ms = (int)lrintf(B.cal_result * 1000);
        if (ms > 8) snprintf(r, sizeof r, "Your TV delivers the sound %d ms late.", ms);
        else if (ms < -8) snprintf(r, sizeof r, "You play %d ms ahead of the sound.", -ms);
        else snprintf(r, sizeof r, "Your timing is spot on.");
        text_draw(r, cx, cy - 20, 18, ALIGN_CENTER, body, NO_OUTLINE);
        text_draw("Hits will be judged with this in mind.", cx, cy + 10, 16, ALIGN_CENTER, body, NO_OUTLINE);
        hud_hint("[A] Keep it   [B] Leave it as it was", 1);
    } else {
        text_draw("Not enough taps to measure. Try again?", cx, cy - 10, 18, ALIGN_CENTER, body, NO_OUTLINE);
        hud_hint("[A] Try again   [B] Back", 1);
    }
}

// ---------------------------------------------------------------- the lot

void hud_draw_all(void) {
    bool playing = B.phase == PH_PLAY || B.phase == PH_OUTRO;
    // the lanes leave with the last note; the outro belongs to the fire and the sky
    if (B.phase == PH_PLAY || (B.phase == PH_OUTRO && B.pt < 0.6f))
        for (int i = 0; i < SEATS; i++) draw_lane(i);
    if (B.phase == PH_PLAY) draw_tags();
    if (playing || B.phase == PH_WAIT) {
        char lab[SEATS][24];
        const char* labels[MAX_PLAYERS] = {0};
        int top = 0, lead = 0;
        for (int i = 0; i < B.n; i++) {
            int s = clampi(B.pl[i].score, 0, 9999999);
            fmt_int(lab[i], sizeof lab[i], s);
            labels[i] = lab[i];
            if (s > top) top = s;
        }
        // level at the top, everyone there wears the crown
        for (int i = 0; i < B.n && B.n > 1 && top > 0; i++)
            if (B.pl[i].score == top) lead |= 1 << i;
        hud_scores(&B.set, labels, lead);
        // the outro belongs to the fire itself and the sky over it
        if (B.phase != PH_OUTRO) draw_fire_meter();
    }
    draw_caption();
    draw_together();
    draw_count_in();
    draw_song_card();
    draw_ladder_plate();
    if ((B.phase == PH_WAIT || B.phase == PH_PLAY) && B.beat < (B.ch.lead_in - 1) * 4.0f) {
        draw_legend(B.phase == PH_WAIT ? 1 : 1 - smoothstep((B.ch.lead_in - 1) * 4.0f - 1.5f, (B.ch.lead_in - 1) * 4.0f - 0.2f, B.beat));
    }
    // a ladder song goes straight to its result
    if (B.phase == PH_OUTRO && !B.ladder) hud_banner("FINISH", B.pt, rgb(232, 120, 48));
    draw_stage_card();
    draw_stage_end();
    draw_calib();
}
