// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// charts that follow the music. timing and accents come from the song's own lead conga line
// (music_beatmap); which hits are the rim, and how each 4-bar section is shared out (grooves,
// calls and answers, traded solos, the finale) is the arrangement written here against the score
#include "beat.h"
#include "../../core/audio.h"
#include "../../core/test.h"

// per section of the score: its role, then the lead line's high conga and slap steps (bit k = step
// k). centre strokes are the low conga, rim strokes the high conga, slaps the off-beat accents
typedef struct { u8 role; u16 rim, slap; } SecVoice;

static const SecVoice V_EMBERS[] = {
    {SEC_INTRO, 0, 0},       {SEC_GROOVE, 0, 0},      {SEC_GROOVE, 0, 0}, {SEC_CALL, 0x1010, 0},
    {SEC_CALL, 0x5050, 0},   {SEC_GROOVE, 0x0110, 0}, {SEC_SOLO, 0x4444, 0}, {SEC_FINALE, 0, 0},
};
static const SecVoice V_TIDE[] = {
    {SEC_INTRO, 0, 0},           {SEC_GROOVE, 0, 0},          {SEC_GROOVE, 0x0104, 0}, {SEC_CALL, 0x1408, 0},
    {SEC_CALL, 0x1608, 0},       {SEC_GROOVE, 0x9010, 0x9010}, {SEC_GROOVE, 0x4010, 0x4010}, {SEC_SOLO, 0x0424, 0},
    {SEC_GROOVE, 0x0424, 0},     {SEC_FINALE, 0, 0},
};
static const SecVoice V_WILDFIRE[] = {
    {SEC_INTRO, 0, 0},           {SEC_GROOVE, 0, 0},          {SEC_GROOVE, 0x0404, 0}, {SEC_CALL, 0x4848, 0},
    {SEC_CALL, 0x1010, 0x1010},  {SEC_SOLO, 0x9090, 0x9090},  {SEC_GROOVE, 0xAAAA, 0}, {SEC_SOLO, 0x2222, 0},
    {SEC_GROOVE, 0x2222, 0},     {SEC_GROOVE, 0x0400, 0x0400}, {SEC_FINALE, 0, 0},
};

typedef struct { MusicId id; const char* title; const SecVoice* v; int n; } SongVoices;
static const SongVoices SONGS[] = {
    {MUS_BEAT_1, "Embers", V_EMBERS, ARRAY_LEN(V_EMBERS)},
    {MUS_BEAT_2, "Tide Line", V_TIDE, ARRAY_LEN(V_TIDE)},
    {MUS_BEAT_3, "Wildfire", V_WILDFIRE, ARRAY_LEN(V_WILDFIRE)},
};

int song_index(MusicId song) {
    for (int i = 0; i < ARRAY_LEN(SONGS); i++)
        if (SONGS[i].id == song) return i;
    return 0;
}
const char* song_title(MusicId song) { return SONGS[song_index(song)].title; }

// a run of six or more straight 16ths is a roll: it starts on its first hit and again on each accent
#define ROLL_MIN 6

static bool keep_step(int k, bool accent, bool slap, int density) {
    if (accent) return true;
    if (density >= 2) return true;
    if (density == 1) return (k & 1) == 0 || slap;
    return (k & 3) == 0;
}

static void push(Note* list, int* n, float beat, float end, int type, int kind, int flags, int sec, int uni) {
    if (*n >= MAX_NOTES) return;
    Note* e = &list[(*n)++];
    e->beat = beat;
    e->end = end;
    e->type = (u8)type;
    e->kind = (u8)kind;
    e->flags = (u8)flags;
    e->sec = (u8)sec;
    e->uni = (s16)uni;
}

void chart_build(Chart* c, MusicId song, int nplayers, const ChartOpts* o, Note* notes[SEATS], int count[SEATS]) {
    memset(c, 0, sizeof *c);
    for (int s = 0; s < SEATS; s++) count[s] = 0;
    c->song = song;
    const BeatMap* bm = music_beatmap(song);
    const SongVoices* sv = &SONGS[song_index(song)];
    if (!bm) {
        test_log("beat: no beat map for song %d", (int)song);
        c->bpm = 96;
        c->bars = 32;
        c->lead_in = 4;
        return;
    }
    c->bpm = bm->bpm;
    c->bars = bm->bars;
    c->lead_in = bm->lead_in_bars;
    bool voiced = sv->n * 4 == bm->bars;
    if (!voiced) test_log("beat: song %d has %d bars, the arrangement expects %d; plain groove chart", (int)song, bm->bars, sv->n * 4);
    c->nsec = voiced ? sv->n : (bm->bars + 3) / 4;
    if (c->nsec > MAX_SECS) c->nsec = MAX_SECS;

    // who calls and who solos first changes with the match: the fire is hottest early on, so a
    // fixed order would favor the first seat
    int lead_rot = o->rot, solo_rot = nplayers == 1 ? 0 : o->rot, nsolo = 0;
    for (int si = 0; si < c->nsec; si++) {
        Section* S = &c->sec[si];
        S->bar0 = si * 4;
        S->role = voiced ? sv->v[si].role : (si * 4 < bm->lead_in_bars ? SEC_INTRO : si == c->nsec - 1 ? SEC_FINALE : SEC_GROOVE);
        S->lead = -1;
        for (int b = 0; b < 4; b++) S->solo[b] = -1;
        if (S->role == SEC_CALL && !o->calls) S->role = SEC_GROOVE;
        if (S->role == SEC_SOLO && !o->solos) S->role = SEC_GROOVE;
        if (S->role == SEC_CALL) {
            // one player calls, everyone else answers; alone, the circle calls and you answer
            S->lead = (s8)(nplayers > 1 ? lead_rot % nplayers : 1 + lead_rot % 3);
            lead_rot++;
        } else if (S->role == SEC_SOLO) {
            if (nplayers == 1) {
                // solo play trades bars with the circle
                S->solo[0] = 0;
                S->solo[1] = (s8)(1 + solo_rot % 3);
                S->solo[2] = 0;
                S->solo[3] = (s8)(1 + (solo_rot + 1) % 3);
                solo_rot += 2;
            } else {
                // equal solo bars for everyone, the second round in reverse; a bar left over is
                // played together
                int used = (4 / nplayers) * nplayers;
                for (int b = 0; b < used; b++) S->solo[b] = (s8)((solo_rot + ((nsolo & 1) ? used - 1 - b : b)) % nplayers);
                nsolo++;
            }
        }
    }

    int uni = 0;
    bool first = true;
    for (int b = 0; b < bm->bars; b++) {
        int si = clampi(b / 4, 0, c->nsec - 1), bi = b - c->sec[si].bar0;
        Section* S = &c->sec[si];
        u16 lead = bm->lead[b], acc = bm->accent[b];
        u16 rim = voiced ? sv->v[si].rim : 0, slap = voiced ? sv->v[si].slap : 0;
        if (rim & ~lead) c->voice_mismatch++;
        rim &= lead;
        slap &= lead;
        if (!lead) continue;
        // who plays this bar
        u8 who = 0, flags = 0;
        int dens = o->density;
        switch (S->role) {
            case SEC_CALL:
                if ((bi & 1) == 0) { who = (u8)(1 << S->lead); flags = NF_CALL; }
                else { who = (u8)(0xF & ~(1 << S->lead)); flags = NF_ANSWER; }
                break;
            case SEC_SOLO:
                if (S->solo[bi] >= 0) { who = (u8)(1 << S->solo[bi]); flags = NF_SOLO; dens = o->solo_density; }
                else who = 0xF;
                break;
            default: who = 0xF; break;
        }
        // rolls: runs of straight 16ths
        u16 in_roll = 0;
        if (dens >= 1) {
            for (int k = 0; k < 16;) {
                int e = k;
                while (e < 16 && ((lead >> e) & 1)) e++;
                if (e - k >= ROLL_MIN) {
                    int r0 = k;
                    for (int q = k + 1; q <= e; q++) {
                        if (q == e || ((acc >> q) & 1)) {
                            float b0 = b * 4 + r0 * 0.25f, b1 = b * 4 + (q - 1) * 0.25f;
                            int rf = flags | (((acc >> r0) & 1) ? NF_ACCENT : 0);
                            for (int s = 0; s < SEATS; s++)
                                if ((who >> s) & 1) push(notes[s], &count[s], b0, b1, HIT_CENTER, NT_ROLL, rf, si, -1);
                            r0 = q;
                        }
                    }
                    for (int q = k; q < e; q++) in_roll |= (u16)(1 << q);
                }
                k = e > k ? e : k + 1;
            }
        }
        for (int k = 0; k < 16; k++) {
            if (!((lead >> k) & 1) || ((in_roll >> k) & 1)) continue;
            bool a = (acc >> k) & 1, sl = (slap >> k) & 1;
            if (!keep_step(k, a, sl, dens)) continue;
            int type = ((rim >> k) & 1) ? HIT_RIM : HIT_CENTER;
            int f = flags | (a ? NF_ACCENT : 0) | (sl ? NF_SLAP : 0);
            int u = -1;
            // together: the song's first hit, every groove's opening downbeat, the finale's first and last
            bool open = bi == 0 && k == 0 && (S->role == SEC_GROOVE || S->role == SEC_FINALE);
            bool last = S->role == SEC_FINALE && b == bm->bars - 1 && k == 0;
            if (nplayers > 1 && who == 0xF && (first || open || last) && uni < MAX_UNI) {
                u = uni++;
                f |= NF_UNISON;
            }
            first = false;
            for (int s = 0; s < SEATS; s++)
                if ((who >> s) & 1) push(notes[s], &count[s], b * 4 + k * 0.25f, b * 4 + k * 0.25f, type, NT_TAP, f, si, u);
        }
    }
    // rolls were pushed per bar ahead of that bar's taps: keep every list in time order
    for (int s = 0; s < SEATS; s++)
        for (int i = 1; i < count[s]; i++) {
            Note t = notes[s][i];
            int j = i - 1;
            while (j >= 0 && notes[s][j].beat > t.beat) {
                notes[s][j + 1] = notes[s][j];
                j--;
            }
            notes[s][j + 1] = t;
        }
    c->nuni = uni;
    if (c->voice_mismatch) test_log("beat: %d bars of the arrangement disagree with the lead line", c->voice_mismatch);
}
