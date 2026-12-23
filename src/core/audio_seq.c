// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// compiles SongDef text into flat, sorted AudEvent lists at init
#include "audio_score.h"
#include <stdlib.h>
#include <string.h>

void (*g_aud_log)(const char* fmt, ...) = 0;
#define LOG(...) do { if (g_aud_log) g_aud_log(__VA_ARGS__); } while (0)

#define BAR    (AUD_PPQ * 4)
#define MAX_EV 12000
#define MAX_CH 160

typedef struct {
    int t0, t1;
    int root, bass;           // pitch classes
    int n, tones[6];          // semitones above root
    char name[12];
} Chord;

static AudEvent s_ev[MAX_EV];
static int s_nev;
static Chord s_ch[MAX_CH];
static int s_nch;
static AudChord s_track[256];
static int s_ntrack;
static const SongDef* s_def;
static const SecDef* s_sec;
static int s_sec_t0;
static uint32_t s_rng;

static uint32_t rnd(void) {
    uint32_t x = s_rng ? s_rng : 0x1234567u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s_rng = x;
    return x;
}

static const char* NOTE_NAMES[12] = {"C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B"};

static int ev_add(int t, int dur, int part, int note, int vel) {
    if (s_nev >= MAX_EV) { LOG("audio: event overflow in %s\n", s_def->name); return -1; }
    if (dur < 1) dur = 1;
    if (dur > 65535) dur = 65535;
    if (vel < 1) vel = 1;
    if (vel > 127) vel = 127;
    if (note < 0 || note > 127) return -1;
    AudEvent* e = &s_ev[s_nev];
    e->t = (uint16_t)t; e->dur = (uint16_t)dur; e->part = (uint8_t)part;
    e->note = (uint8_t)note; e->vel = (uint8_t)vel; e->flags = 0;
    return s_nev++;
}

// ---------------------------------------------------------------- chords

static const struct { const char* q; int n; int t[6]; } k_qual[] = {
    {"", 3, {0, 4, 7}}, {"m", 3, {0, 3, 7}}, {"7", 4, {0, 4, 7, 10}}, {"m7", 4, {0, 3, 7, 10}},
    {"^7", 4, {0, 4, 7, 11}}, {"M7", 4, {0, 4, 7, 11}}, {"6", 4, {0, 4, 7, 9}}, {"m6", 4, {0, 3, 7, 9}},
    {"9", 5, {0, 4, 7, 10, 14}}, {"m9", 5, {0, 3, 7, 10, 14}}, {"^9", 5, {0, 4, 7, 11, 14}},
    {"add9", 4, {0, 4, 7, 14}}, {"2", 4, {0, 4, 7, 14}}, {"madd9", 4, {0, 3, 7, 14}},
    {"sus4", 3, {0, 5, 7}}, {"sus", 3, {0, 5, 7}}, {"sus2", 3, {0, 2, 7}}, {"7sus4", 4, {0, 5, 7, 10}},
    {"7sus", 4, {0, 5, 7, 10}}, {"dim", 3, {0, 3, 6}}, {"dim7", 4, {0, 3, 6, 9}}, {"aug", 3, {0, 4, 8}},
    {"+", 3, {0, 4, 8}}, {"m7b5", 4, {0, 3, 6, 10}}, {"69", 5, {0, 4, 7, 9, 14}}, {"5", 2, {0, 7}},
    {"7b9", 5, {0, 4, 7, 10, 13}}, {"7#9", 5, {0, 4, 7, 10, 15}}, {"13", 6, {0, 4, 7, 10, 14, 21}},
    {"9sus4", 5, {0, 5, 7, 10, 14}}, {"9sus", 5, {0, 5, 7, 10, 14}}, {"m11", 6, {0, 3, 7, 10, 14, 17}},
    {"^7#11", 5, {0, 4, 7, 11, 18}}, {"m69", 5, {0, 3, 7, 9, 14}}, {"7b13", 5, {0, 4, 7, 10, 20}},
    {"m^7", 4, {0, 3, 7, 11}}, {"13sus4", 6, {0, 5, 7, 10, 14, 21}}, {"^13", 6, {0, 4, 7, 11, 14, 21}},
};

static int pc_of(char c) {
    switch (c) { case 'C': return 0; case 'D': return 2; case 'E': return 4; case 'F': return 5;
                 case 'G': return 7; case 'A': return 9; case 'B': return 11; default: return -1; }
}

static int parse_chord(const char* s, int len, Chord* c) {
    int i = 0;
    int r = pc_of(s[i++]);
    if (r < 0) return 0;
    if (i < len && s[i] == '#') { r++; i++; } else if (i < len && s[i] == 'b') { r--; i++; }
    r = (r + 12) % 12;
    int qs = i;
    while (i < len && s[i] != '/') i++;
    int ql = i - qs;
    c->root = r; c->bass = r; c->n = 0;
    for (unsigned k = 0; k < sizeof k_qual / sizeof k_qual[0]; k++) {
        if ((int)strlen(k_qual[k].q) == ql && !strncmp(k_qual[k].q, s + qs, (size_t)ql)) {
            c->n = k_qual[k].n;
            memcpy(c->tones, k_qual[k].t, sizeof c->tones);
            break;
        }
    }
    if (!c->n) { LOG("audio: unknown chord quality '%.*s' in %s\n", len, s, s_def->name); c->n = 3; c->tones[0] = 0; c->tones[1] = 4; c->tones[2] = 7; }
    if (i < len && s[i] == '/') {
        int b = pc_of(s[i + 1]);
        if (b >= 0) {
            if (i + 2 < len && s[i + 2] == '#') b++;
            else if (i + 2 < len && s[i + 2] == 'b') b--;
            c->bass = (b + 12) % 12;
        }
    }
    int nl = len < 11 ? len : 11;
    memcpy(c->name, s, (size_t)nl);
    c->name[nl] = 0;
    return 1;
}

static void parse_chart(const char* chart, int t0, int bars) {
    s_nch = 0;
    if (!chart) return;
    // collect bars
    const char* bar_start[64];
    int bar_len[64], nb = 0;
    const char* p = chart;
    while (*p && nb < 64) {
        while (*p == ' ') p++;
        const char* b = p;
        while (*p && *p != '|') p++;
        int l = (int)(p - b);
        while (l > 0 && b[l - 1] == ' ') l--;
        if (l > 0) { bar_start[nb] = b; bar_len[nb] = l; nb++; }
        if (*p == '|') p++;
    }
    if (!nb) return;
    Chord prev = {0};
    int have = 0;
    for (int bi = 0; bi < bars; bi++) {
        const char* b = bar_start[bi % nb];
        int bl = bar_len[bi % nb];
        const char* tok[8];
        int tl[8], nt = 0, i = 0;
        while (i < bl && nt < 8) {
            while (i < bl && b[i] == ' ') i++;
            int st = i;
            while (i < bl && b[i] != ' ') i++;
            if (i > st) { tok[nt] = b + st; tl[nt] = i - st; nt++; }
        }
        for (int k = 0; k < nt; k++) {
            int ts = t0 + bi * BAR + k * BAR / nt, te = t0 + bi * BAR + (k + 1) * BAR / nt;
            Chord c;
            if (tok[k][0] == '.' && have) c = prev;
            else if (!parse_chord(tok[k], tl[k], &c)) continue;
            if (have && s_nch > 0 && !strcmp(c.name, s_ch[s_nch - 1].name) && s_ch[s_nch - 1].t1 == ts) {
                s_ch[s_nch - 1].t1 = te;
            } else if (s_nch < MAX_CH) {
                c.t0 = ts; c.t1 = te;
                s_ch[s_nch++] = c;
            }
            prev = c; have = 1;
        }
    }
}

static const Chord* chord_at(int t) {
    for (int i = 0; i < s_nch; i++) if (t >= s_ch[i].t0 && t < s_ch[i].t1) return &s_ch[i];
    return s_nch ? &s_ch[s_nch - 1] : NULL;
}

static int has_tone(const Chord* c, int rel) {
    for (int i = 0; i < c->n; i++) if (c->tones[i] % 12 == rel) return 1;
    return 0;
}

static int third_of(const Chord* c) {
    if (has_tone(c, 4)) return 4;
    if (has_tone(c, 3)) return 3;
    if (has_tone(c, 5)) return 5;
    return 4;
}
static int fifth_of(const Chord* c) { return has_tone(c, 6) && !has_tone(c, 7) ? 6 : has_tone(c, 8) && !has_tone(c, 7) ? 8 : 7; }
static int seventh_of(const Chord* c) { return has_tone(c, 11) ? 11 : has_tone(c, 9) && !has_tone(c, 10) ? 9 : 10; }

// close voicing of n chord tones inside [lo,hi], chosen for smooth motion from prev
static void voicing(const Chord* c, int n, int lo, int hi, int* prev, int* out) {
    int pcs[6], np = 0;
    // pick tones: drop the fifth first when there are too many, double the root when too few
    int cand[6], nc = 0;
    for (int i = 0; i < c->n; i++) cand[nc++] = (c->root + c->tones[i]) % 12;
    while (nc > n) {
        int drop = -1;
        for (int i = 0; i < nc; i++) if ((cand[i] - c->root + 12) % 12 == 7) { drop = i; break; }
        if (drop < 0) drop = 0;
        for (int i = drop; i < nc - 1; i++) cand[i] = cand[i + 1];
        nc--;
    }
    for (int i = 0; i < nc; i++) pcs[np++] = cand[i];
    for (int k = 0; np < n; k++) pcs[np++] = cand[k % nc];
    int best[6], bestcost = 1 << 30;
    int center = (lo + hi) / 2;
    for (int rot = 0; rot < np; rot++) {
        for (int base = lo - 12; base <= hi; base++) {
            if ((base % 12 + 12) % 12 != pcs[rot]) continue;
            int v[6], ok = 1;
            v[0] = base;
            for (int i = 1; i < np; i++) {
                int pc = pcs[(rot + i) % np];
                int x = v[i - 1] + 1;
                while ((x % 12 + 12) % 12 != pc) x++;
                v[i] = x;
            }
            for (int i = 0; i < np; i++) if (v[i] < lo || v[i] > hi) ok = 0;
            if (!ok) continue;
            int cost = 0;
            if (prev[0] > 0) for (int i = 0; i < np; i++) cost += abs(v[i] - prev[i]) * 4;
            int mid = (v[0] + v[np - 1]) / 2;
            cost += abs(mid - center) * 2;
            if (cost < bestcost) { bestcost = cost; memcpy(best, v, sizeof(int) * (size_t)np); }
        }
    }
    if (bestcost == (1 << 30)) {   // range too tight: stack upward from lo
        int x = lo;
        for (int i = 0; i < np; i++) { while ((x % 12 + 12) % 12 != pcs[i]) x++; best[i] = x; x++; }
    }
    memcpy(out, best, sizeof(int) * (size_t)np);
    memcpy(prev, best, sizeof(int) * (size_t)np);
}

// ---------------------------------------------------------------- lint (tools only)

static void lint_note(int part, int t, int dur, int note) {
    if (!g_aud_log || !s_def->part[part].lint) return;
    const Chord* c = chord_at(t);
    if (!c) return;
    int prominent = (dur >= 48 && t % AUD_PPQ == 0) || dur >= 96;
    if (!prominent) return;
    int rel = ((note - c->root) % 12 + 12) % 12;
    if (has_tone(c, rel)) return;
    if (rel == ((c->bass - c->root) % 12 + 12) % 12) return;   // slash bass doubles fine
    int maj = has_tone(c, 4), min = has_tone(c, 3) && !has_tone(c, 4), dom = maj && has_tone(c, 10);
    int sus = has_tone(c, 5) && !maj && !min;
    if (rel == 2) return;                                   // 9th
    if (rel == 9 && (maj || dom || sus)) return;            // 6th / 13th
    if (rel == 5 && (min || sus)) return;                   // 11th on minor
    if (rel == 6 && maj && has_tone(c, 11)) return;          // lydian #11 on maj7
    if (rel == 11 && maj && !dom && dur < 96) return;        // passing maj7 on a triad
    if (rel == 10 && min) return;                            // m7 colour on minor triad
    int rb = t - s_sec_t0;
    LOG("lint %s/%s bar %d beat %d: %s%d over %s (interval %d, dur %d)\n", s_def->name, s_sec->name,
        rb / BAR + 1, (rb % BAR) / AUD_PPQ + 1, NOTE_NAMES[note % 12], note / 12 - 1, c->name, rel, dur);
}

// ---------------------------------------------------------------- generators

static int parse_int(const char** pp) {
    const char* p = *pp;
    int sign = 1, v = 0;
    if (*p == '-') { sign = -1; p++; } else if (*p == '+') p++;
    while (*p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; }
    *pp = p;
    return v * sign;
}

// optional "@N" steps per bar and "vNN" velocity scale
static const char* gen_header(const char* p, int* spb, int* vscale) {
    for (;;) {
        while (*p == ' ') p++;
        if (*p == '@') { p++; *spb = parse_int(&p); }
        else if (*p == 'v' && p[1] >= '0' && p[1] <= '9') { p++; *vscale = parse_int(&p); }
        else break;
    }
    return p;
}

static int collect_steps(const char* p, char* out, int max) {
    int n = 0;
    while (*p && n < max) { if (*p != ' ' && *p != '|') out[n++] = *p; p++; }
    return n;
}

static int mml_len(const char** pp, int deflen) {
    const char* p = *pp;
    int num = 0, has = 0;
    while (*p >= '0' && *p <= '9') { num = num * 10 + (*p - '0'); p++; has = 1; }
    int ticks = has && num > 0 ? BAR / num : deflen;
    int add = ticks / 2;
    if (has) while (*p == '.') { ticks += add; add /= 2; p++; }
    *pp = p;
    return ticks;
}

static void gen_mml(const char* p, int part, int t0, int bars) {
    static const int semi[7] = {9, 11, 0, 2, 4, 5, 7};   // a b c d e f g
    int t = t0, tend = t0 + bars * BAR;
    int oct = 4, deflen = BAR / 8, vel = 96, gate = 7, key = 0;
    int last_ev = -1, last_note = -1, tie = 0;
    struct { const char* pos; int left; } stack[4];
    int sp = 0;
    while (*p) {
        char c = *p;
        if (c >= 'a' && c <= 'g') {
            p++;
            int n = semi[c - 'a'];
            while (*p == '+' || *p == '#' || *p == '-') { n += *p == '-' ? -1 : 1; p++; }
            int len = mml_len(&p, deflen);
            int midi = 12 * (oct + 1) + n + key;
            int extend = tie && last_ev >= 0 && last_note == midi;
            tie = 0;
            if (*p == '&') { tie = 1; p++; }
            if (t < tend) {
                if (extend) {
                    s_ev[last_ev].dur = (uint16_t)(s_ev[last_ev].dur + len);
                    if (!tie) s_ev[last_ev].dur = (uint16_t)(s_ev[last_ev].dur - (len * (8 - gate)) / 8);
                } else {
                    int dur = tie ? len : len * gate / 8;
                    if (t + dur > tend) dur = tend - t;
                    last_ev = ev_add(t, dur, part, midi, vel);
                    last_note = midi;
                    lint_note(part, t, len, midi);
                }
            }
            t += len;
        } else if (c == '(') {
            p++;
            int notes[8], nn = 0, o2 = oct;
            while (*p && *p != ')') {
                if (*p >= 'a' && *p <= 'g') {
                    int n = semi[*p - 'a'];
                    p++;
                    while (*p == '+' || *p == '#' || *p == '-') { n += *p == '-' ? -1 : 1; p++; }
                    if (nn < 8) notes[nn++] = 12 * (o2 + 1) + n + key;
                } else if (*p == '>') { o2++; p++; }
                else if (*p == '<') { o2--; p++; }
                else p++;
            }
            if (*p == ')') p++;
            int len = mml_len(&p, deflen);
            if (t < tend) for (int i = 0; i < nn; i++) last_ev = ev_add(t, len * gate / 8, part, notes[i], vel);
            last_note = -1;
            t += len;
        } else if (c == 'r') {
            p++;
            t += mml_len(&p, deflen);
            tie = 0;
        } else if (c == '^') {
            p++;
            int len = mml_len(&p, deflen);
            if (last_ev >= 0) s_ev[last_ev].dur = (uint16_t)(s_ev[last_ev].dur + len);
            t += len;
        } else if (c == 'o') { p++; oct = parse_int(&p); }
        else if (c == '>') { p++; oct++; }
        else if (c == '<') { p++; oct--; }
        else if (c == 'l') { p++; deflen = BAR / 8; int num = parse_int(&p); if (num > 0) deflen = BAR / num; int add = deflen / 2; while (*p == '.') { deflen += add; add /= 2; p++; } }
        else if (c == 'v') { p++; vel = parse_int(&p); }
        else if (c == 'q') { p++; gate = parse_int(&p); if (gate < 1) gate = 1; if (gate > 8) gate = 8; }
        else if (c == 'k') { p++; key = parse_int(&p); }
        else if (c == '[') { p++; if (sp < 4) { stack[sp].pos = p; stack[sp].left = -1; sp++; } }
        else if (c == ']') {
            p++;
            int n = parse_int(&p);
            if (n < 1) n = 2;
            if (sp > 0) {
                if (stack[sp - 1].left < 0) stack[sp - 1].left = n - 1;
                if (stack[sp - 1].left > 0) { stack[sp - 1].left--; p = stack[sp - 1].pos; }
                else sp--;
            }
        } else if (c == '|') {
            p++;
            if ((t - t0) % BAR) LOG("audio: %s/%s part %d bar line misaligned by %d ticks (bar %d)\n",
                                     s_def->name, s_sec->name, part, (t - t0) % BAR, (t - t0) / BAR + 1);
        } else p++;
    }
    if (t > tend) LOG("audio: %s/%s part %d overflows by %d ticks\n", s_def->name, s_sec->name, part, t - tend);
    else if (t < tend && t > t0 + BAR) {
        if ((tend - t) % BAR) LOG("audio: %s/%s part %d ends %d ticks early\n", s_def->name, s_sec->name, part, tend - t);
    }
}

static int drum_code(char c) {
    switch (c) {
        case 'k': return DR_KICK; case 's': return DR_SNARE; case 'r': return DR_SIDESTICK; case 'c': return DR_CLAP;
        case 'h': return DR_HATC; case 'H': return DR_HATO; case 'p': return DR_HATP; case 'e': return DR_RIDE;
        case 'E': return DR_RIDEBELL; case 'y': return DR_CRASH; case 'z': return DR_SHAKER; case 'Z': return DR_SHAKER2;
        case 'q': return DR_CONGA_HI; case 'Q': return DR_CONGA_LO; case 'm': return DR_CONGA_SLAP;
        case 'b': return DR_BONGO_HI; case 'B': return DR_BONGO_LO; case 't': return DR_TOM_HI; case 'T': return DR_TOM_LO;
        case 'j': return DR_TAMB; case 'w': return DR_COWBELL; case 'l': return DR_CLAVE; case 'n': return DR_SNAP;
        case 'i': return DR_TRIANGLE; case 'u': return DR_BRUSH;
        default: return -1;
    }
}

static int step_vel(char c) {
    switch (c) {
        case 'X': return 120; case 'x': return 95; case 'o': return 64; case ',': return 42;
        default: if (c >= '1' && c <= '9') return (c - '0') * 14; return 0;
    }
}

static void gen_drums(const char* p, int part, int t0, int bars) {
    int spb = 16, vs = 100;
    p = gen_header(p, &spb, &vs);
    typedef struct { char mod; int id; char st[96]; int n; } Row;
    Row rows[16];
    int nr = 0;
    while (*p && nr < 16) {
        while (*p == ' ' || *p == ';') p++;
        if (!*p) break;
        Row* r = &rows[nr];
        r->mod = 0;
        if (*p == '^' || *p == '!') r->mod = *p++;
        r->id = drum_code(*p++);
        if (*p == ':') p++;
        r->n = 0;
        while (*p && *p != ' ' && *p != ';' && r->n < 96) { if (*p != '|') r->st[r->n++] = *p; p++; }
        if (r->id >= 0 && r->n > 0) {
            for (int k = 0; k < r->n; k++)
                if (r->st[k] != '.' && r->st[k] != '-' && !step_vel(r->st[k]))
                    LOG("audio: %s/%s drum row %d has bad step '%c'\n", s_def->name, s_sec->name, nr, r->st[k]);
            if ((!r->mod && r->n % spb) || (r->mod && r->n != spb && r->n != 1))
                LOG("audio: %s/%s drum row %d is %d steps (bar is %d)\n", s_def->name, s_sec->name, nr, r->n, spb);
            nr++;
        } else LOG("audio: bad drum row in %s/%s\n", s_def->name, s_sec->name);
    }
    int step = BAR / spb;
    for (int b = 0; b < bars; b++) {
        for (int ri = 0; ri < nr; ri++) {
            Row* r = &rows[ri];
            if (r->mod == '^' && b != 0) continue;
            if (r->mod == '!' && b != bars - 1) continue;
            if (!r->mod && b == bars - 1) {
                int replaced = 0;
                for (int k = 0; k < nr; k++) if (rows[k].mod == '!' && rows[k].id == r->id) replaced = 1;
                if (replaced) continue;
            }
            for (int j = 0; j < spb; j++) {
                int idx = r->mod ? j : (b * spb + j);
                if (r->mod && idx >= r->n) break;
                int v = step_vel(r->st[idx % r->n]);
                if (v) ev_add(t0 + b * BAR + j * step, step, part, r->id, v * vs / 100);
            }
        }
    }
}

static void gen_bass(const char* p, int part, int t0, int bars) {
    int spb = 8, vs = 100;
    p = gen_header(p, &spb, &vs);
    char st[128];
    int n = collect_steps(p, st, 128);
    if (!n) return;
    int lo = s_def->part[part].lo ? s_def->part[part].lo : 33;
    int step = BAR / spb, total = bars * spb;
    for (int g = 0; g < total; g++) {
        char c = st[g % n];
        if (c == '-' || c == '.') continue;
        int t = t0 + g * step;
        const Chord* ch = chord_at(t);
        if (!ch) continue;
        int r = lo + ((ch->bass - lo) % 12 + 12) % 12;
        int rr = lo + ((ch->root - lo) % 12 + 12) % 12;
        int note = r, vel = (g % spb == 0) ? 104 : ((g * 4) % spb == 0 ? 94 : 84), dur = 0;
        switch (c) {
            case '1': note = r; break;
            case '3': note = rr + third_of(ch); break;
            case '5': note = rr + fifth_of(ch); break;
            case '7': note = rr + seventh_of(ch); break;
            case '8': note = r + 12; break;
            case '6': note = rr + 9; break;
            case '2': note = rr + 2; break;
            case '4': note = rr + 5; break;
            case 'x': note = r; vel = 52; dur = step / 2; break;
            case 'b': case 'u': case 'a': {
                const Chord* nx = chord_at(t + step);
                int target = lo + ((nx->bass - lo) % 12 + 12) % 12;
                if (target - r > 6) target -= 12;
                if (r - target > 6) target += 12;
                note = c == 'b' ? target - 1 : c == 'u' ? target + 1 : target - 2;
                vel -= 8;
                break;
            }
            default: continue;
        }
        if (!dur) {
            int k = g + 1;
            while (k < total && st[k % n] == '-') k++;
            dur = (k - g) * step - 6;
        }
        ev_add(t, dur, part, note, vel * vs / 100);
    }
}

static int is_strum(char c) { return c == 'D' || c == 'd' || c == 'U' || c == 'u' || c == 'x' || c == 'c' || c == 'C'; }

static void gen_strum(const char* p, int part, int t0, int bars, int* prev) {
    int spb = 8, vs = 100;
    p = gen_header(p, &spb, &vs);
    char st[128];
    int n = collect_steps(p, st, 128);
    if (!n) return;
    const PartDef* pd = &s_def->part[part];
    int lo = pd->lo ? pd->lo : 60, hi = pd->hi ? pd->hi : 81;
    int step = BAR / spb, total = bars * spb;
    const Chord* last = NULL;
    int v[4] = {0, 0, 0, 0};
    for (int g = 0; g < total; g++) {
        char c = st[g % n];
        if (!is_strum(c)) continue;
        int t = t0 + g * step;
        const Chord* ch = chord_at(t);
        if (!ch) continue;
        if (ch != last) { voicing(ch, 4, lo, hi, prev, v); last = ch; }
        int k = g + 1;
        while (k < total && !is_strum(st[k % n]) && st[k % n] != '-') k++;
        int end = t0 + k * step;
        if (c == 'x') {
            for (int i = 0; i < 4; i++) ev_add(t, 10, part, v[i], 58 * vs / 100);
            continue;
        }
        if (c == 'c' || c == 'C') {   // fingered pluck: all strings together (bossa)
            for (int i = 0; i < 4; i++) ev_add(t, end - t - 3, part, v[i], (c == 'C' ? 96 : 80) * vs / 100 - (i == 0 ? 0 : 6));
            continue;
        }
        int up = c == 'U' || c == 'u';
        int base = c == 'D' ? 104 : c == 'd' ? 88 : c == 'U' ? 84 : 70;
        int ns = up ? 3 : 4;
        for (int i = 0; i < ns; i++) {
            int si = up ? 3 - i : i;
            int off = i * 2;
            ev_add(t + off, end - t - off - 2, part, v[si], (base - i * 3) * vs / 100);
        }
    }
}

static void gen_pad(const char* p, int part, int t0, int bars, int* prev) {
    int spb = 8, vs = 100;
    p = gen_header(p, &spb, &vs);
    char st[128];
    int n = collect_steps(p, st, 128);
    const PartDef* pd = &s_def->part[part];
    int lo = pd->lo ? pd->lo : 52, hi = pd->hi ? pd->hi : 76;
    int tend = t0 + bars * BAR;
    if (!n) {
        int held_ev[4] = {-1, -1, -1, -1}, held_note[4] = {0, 0, 0, 0};
        for (int i = 0; i < s_nch; i++) {
            const Chord* ch = &s_ch[i];
            int a = ch->t0 < t0 ? t0 : ch->t0, b = ch->t1 > tend ? tend : ch->t1;
            if (b <= a) continue;
            int v[4];
            voicing(ch, 4, lo, hi, prev, v);
            int nh[4], nn[4];
            for (int k = 0; k < 4; k++) {
                int found = -1;
                for (int j = 0; j < 4; j++) if (held_ev[j] >= 0 && held_note[j] == v[k] && (int)(s_ev[held_ev[j]].t + s_ev[held_ev[j]].dur) >= a - 2) found = j;
                if (found >= 0) {
                    s_ev[held_ev[found]].dur = (uint16_t)(b - (int)s_ev[held_ev[found]].t - 2);
                    nh[k] = held_ev[found];
                    held_ev[found] = -1;
                } else {
                    nh[k] = ev_add(a, b - a - 2, part, v[k], 84 * vs / 100);
                }
                nn[k] = v[k];
            }
            for (int k = 0; k < 4; k++) { held_ev[k] = nh[k]; held_note[k] = nn[k]; }
        }
        return;
    }
    int step = BAR / spb, total = bars * spb;
    const Chord* last = NULL;
    int v[4] = {0, 0, 0, 0};
    for (int g = 0; g < total; g++) {
        char c = st[g % n];
        if (c != 'X' && c != 'x') continue;
        int t = t0 + g * step;
        const Chord* ch = chord_at(t);
        if (!ch) continue;
        if (ch != last) { voicing(ch, 4, lo, hi, prev, v); last = ch; }
        int dur;
        if (c == 'x') dur = step * 3 / 4;
        else {
            int k = g + 1;
            while (k < total && st[k % n] == '-') k++;
            dur = (k - g) * step - 4;
        }
        for (int i = 0; i < 4; i++) ev_add(t, dur, part, v[i], (c == 'X' ? 104 : 88) * vs / 100);
    }
}

static void gen_arp(const char* p, int part, int t0, int bars, int* prev) {
    int spb = 16, vs = 100;
    p = gen_header(p, &spb, &vs);
    char st[128];
    int n = collect_steps(p, st, 128);
    if (!n) return;
    const PartDef* pd = &s_def->part[part];
    int lo = pd->lo ? pd->lo : 60, hi = pd->hi ? pd->hi : 79;
    int step = BAR / spb, total = bars * spb;
    const Chord* last = NULL;
    int v[4] = {0, 0, 0, 0};
    for (int g = 0; g < total; g++) {
        char c = st[g % n];
        if (c < '0' || c > '9') continue;
        int t = t0 + g * step;
        const Chord* ch = chord_at(t);
        if (!ch) continue;
        if (ch != last) { voicing(ch, 4, lo, hi, prev, v); last = ch; }
        int idx = c - '0';
        int note = v[idx % 4] + 12 * (idx / 4);
        int k = g + 1;
        while (k < total && st[k % n] == '-') k++;
        int pos = (g * step) % AUD_PPQ;
        int vel = pos == 0 ? 96 : pos == AUD_PPQ / 2 ? 84 : 74;
        ev_add(t, (k - g) * step - 3, part, note, vel * vs / 100);
    }
}

// ---------------------------------------------------------------- compile

static int swing_map(int t, float s8, float s16) {
    if (s8 > 0) {
        int beat = t / AUD_PPQ * AUD_PPQ, p = t - beat, h = AUD_PPQ / 2;
        int mid = h + (int)(s8 * (AUD_PPQ / 6) + 0.5f);
        p = p <= h ? p * mid / h : mid + (p - h) * (AUD_PPQ - mid) / h;
        t = beat + p;
    }
    if (s16 > 0) {
        int e8 = AUD_PPQ / 2, b = t / e8 * e8, p = t - b, h = e8 / 2;
        int mid = h + (int)(s16 * (e8 / 6) + 0.5f);
        p = p <= h ? p * mid / h : mid + (p - h) * (e8 - mid) / h;
        t = b + p;
    }
    return t;
}

static int ev_cmp(const void* a, const void* b) {
    const AudEvent* x = (const AudEvent*)a;
    const AudEvent* y = (const AudEvent*)b;
    if (x->t != y->t) return x->t < y->t ? -1 : 1;
    if (x->part != y->part) return x->part - y->part;
    if (x->note != y->note) return x->note - y->note;
    return (int)x->dur - (int)y->dur;
}

static int s_prev[AUD_MAX_PARTS][6];

// writes one section at tick t and returns the tick after it
static int compile_sec(const SongDef* def, const SecDef* sec, int t, bool song) {
    s_sec = sec;
    s_sec_t0 = t;
    parse_chart(sec->chords, t, sec->bars);
    for (int i = 0; i < s_nch && s_ntrack < (int)(sizeof s_track / sizeof s_track[0]); i++) {
        AudChord c = {(uint16_t)s_ch[i].t0, (uint16_t)(1u << s_ch[i].bass)};
        for (int k = 0; k < s_ch[i].n; k++) c.tones |= (uint16_t)(1u << (s_ch[i].root + s_ch[i].tones[k]) % 12);
        s_track[s_ntrack++] = c;
    }
    for (int pi = 0; pi < def->nparts; pi++) {
        const char* tr = sec->trk[pi] || !song ? sec->trk[pi] : def->part[pi].all;
        if (!tr || !tr[0]) continue;
        char g = 'm';
        if (tr[0] && tr[1] == ':') { g = tr[0]; tr += 2; }
        switch (g) {
            case 'm': gen_mml(tr, pi, t, sec->bars); break;
            case 'd': gen_drums(tr, pi, t, sec->bars); break;
            case 'b': gen_bass(tr, pi, t, sec->bars); break;
            case 's': gen_strum(tr, pi, t, sec->bars, s_prev[pi]); break;
            case 'p': gen_pad(tr, pi, t, sec->bars, s_prev[pi]); break;
            case 'a': gen_arp(tr, pi, t, sec->bars, s_prev[pi]); break;
            default: LOG("audio: unknown generator '%c' in %s/%s\n", g, def->name, sec->name);
        }
    }
    return t + sec->bars * BAR;
}

static uint32_t first_event(const AudSong* sg, uint32_t n, uint32_t t) {
    uint32_t i = 0;
    while (i < n && sg->ev[i].t < t) i++;
    return i;
}

AudSong* aud_compile(const SongDef* def) {
    s_def = def;
    s_nev = 0;
    s_rng = def->seed ? def->seed : 0x51ed27u;
    memset(s_prev, 0, sizeof s_prev);
    s_ntrack = 0;
    int t = 0, loop_t0 = 0, nland = 0, land[AUD_MAX_LAND] = {0};
    for (int oi = 0; def->order[oi] >= 0; oi++) {
        const SecDef* sec = &def->secs[def->order[oi]];
        if (oi == def->loop_from) loop_t0 = t;
        // a theme's own sections are named a, a1, a2..: a count-in lands on one of those
        if (oi >= def->loop_from && sec->name[0] == 'a' && nland < AUD_MAX_LAND) land[nland++] = t;
        t = compile_sec(def, sec, t, true);
    }
    int loop_t1 = t;
    if (def->loop_from < 0) loop_t0 = loop_t1;   // a song with a real ending plays once
    if (def->count) t = compile_sec(def, &def->secs[def->count - 1], t, false);
    int count_t1 = t;
    if (def->end) t = compile_sec(def, &def->secs[def->end - 1], t, false);
    // the chartable lead line, read from the written grid before swing and humanize touch it
    uint16_t* lead = NULL;
    int nbars = loop_t1 / BAR;
    if (def->beat_lead && nbars > 0) {
        lead = (uint16_t*)aud_alloc((uint32_t)(sizeof(uint16_t) * 2 * (size_t)nbars));
        for (int i = 0; i < s_nev; i++) {
            const AudEvent* e = &s_ev[i];
            if (e->part != def->beat_lead - 1 || e->t % (AUD_PPQ / 4)) continue;
            int b = e->t / BAR, k = (e->t % BAR) / (AUD_PPQ / 4);
            if (b >= nbars) continue;
            lead[b] |= (uint16_t)(1u << k);
            if (e->vel >= 110) lead[nbars + b] |= (uint16_t)(1u << k);
        }
    }
    if (t > 65535) LOG("audio: %s is too long for 16-bit ticks", def->name);
    // swing + gentle humanize (never earlier than written, so nothing crosses the loop start)
    for (int i = 0; i < s_nev; i++) {
        AudEvent* e = &s_ev[i];
        int a = swing_map((int)e->t, def->swing8, def->swing16);
        int b = swing_map((int)e->t + e->dur, def->swing8, def->swing16);
        int drum = def->part[e->part].patch == P_DRUMS;
        int jit = 0;
        if (!drum || e->note == DR_SHAKER || e->note == DR_SHAKER2 || e->note >= DR_CONGA_HI) jit = (int)(rnd() % 2u);
        if (def->beat_lead && e->part == def->beat_lead - 1) jit = 0;   // the chartable line stays exactly on its grid
        int dv = (int)(rnd() % 13u) - 6;
        if (drum && (e->note == DR_KICK)) dv /= 3;
        int vel = e->vel + dv;
        e->vel = (uint8_t)(vel < 1 ? 1 : vel > 127 ? 127 : vel);
        int na = a + jit;
        if (na >= loop_t1 && e->t < loop_t1) na = a;
        e->t = (uint16_t)na;
        int d = b - a;
        e->dur = (uint16_t)(d < 1 ? 1 : d > 65535 ? 65535 : d);
    }
    qsort(s_ev, (size_t)s_nev, sizeof(AudEvent), ev_cmp);
    AudSong* sg = (AudSong*)aud_alloc(sizeof(AudSong));
    sg->ev = (AudEvent*)aud_alloc((uint32_t)(sizeof(AudEvent) * (size_t)(s_nev ? s_nev : 1)));
    memcpy(sg->ev, s_ev, sizeof(AudEvent) * (size_t)s_nev);
    uint32_t n = (uint32_t)s_nev;
    sg->nev = first_event(sg, n, (uint32_t)loop_t1);
    sg->loop_ev = first_event(sg, sg->nev, (uint32_t)loop_t0);
    sg->loop_t0 = (uint32_t)loop_t0;
    sg->loop_t1 = (uint32_t)loop_t1;
    sg->count_ev = sg->nev;
    sg->count_end = first_event(sg, n, (uint32_t)count_t1);
    sg->count_t1 = (uint32_t)count_t1;
    sg->end_ev = sg->count_end;
    sg->end_end = n;
    sg->nland = nland;
    for (int i = 0; i < nland; i++) {
        sg->land[i].t = (uint32_t)land[i];
        sg->land[i].ev = first_event(sg, sg->nev, (uint32_t)land[i]);
    }
    sg->chord = (AudChord*)aud_alloc((uint32_t)(sizeof(AudChord) * (size_t)s_ntrack));
    memcpy(sg->chord, s_track, sizeof(AudChord) * (size_t)s_ntrack);
    sg->nchord = s_ntrack;
    Chord key;
    parse_chord(def->key, (int)strlen(def->key), &key);
    sg->key = (uint8_t)key.root;
    sg->major = (uint8_t)((key.root + (has_tone(&key, 3) ? 3 : 0)) % 12);
    sg->name = def->name;
    sg->bpm = def->bpm;
    sg->reenter = def->reenter;
    if (lead) {
        sg->map.bpm = def->bpm;
        sg->map.bars = nbars;
        sg->map.lead = lead;
        sg->map.accent = lead + nbars;
        while (sg->map.lead_in_bars < nbars && !lead[sg->map.lead_in_bars]) sg->map.lead_in_bars++;
    }
    sg->gain = def->gain;
    sg->delay_beats = def->delay_beats > 0 ? def->delay_beats : 0.75f;
    sg->rev_size = def->rev_size > 0 ? def->rev_size : 1.0f;
    sg->nparts = def->nparts;
    for (int i = 0; i < def->nparts; i++) {
        const PartDef* pd = &def->part[i];
        AudPart* ap = &sg->part[i];
        ap->patch = pd->patch; ap->vol = pd->vol; ap->pan = pd->pan; ap->rev = pd->rev; ap->dly = pd->dly;
        ap->mono = pd->mono; ap->glide = pd->glide; ap->layer = pd->layer;
    }
    return sg;
}
