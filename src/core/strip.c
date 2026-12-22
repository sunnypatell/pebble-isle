// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "strip.h"
#include "mem.h"

#include <gccore.h>
#include <string.h>

#define TAKEN 0xffffffffu
static const u16* s_tri;
static u32 *s_first, *s_adj, *s_mark;   // triangles around each vertex; who holds a triangle

// the free triangle that runs along a -> b, and its third corner
static int along(u16 a, u16 b, u32 stamp, u16* third) {
    for (u32 k = s_first[a]; k < s_first[a + 1]; k++) {
        u32 t = s_adj[k];
        if (s_mark[t] == TAKEN || s_mark[t] == stamp) continue;
        const u16* v = &s_tri[t * 3];
        int c = v[0] == a ? 0 : v[1] == a ? 1 : 2;
        if (v[(c + 1) % 3] != b) continue;
        *third = v[(c + 2) % 3];
        return (int)t;
    }
    return -1;
}

static int walk(int t, int corner, u32 stamp, u16* out) {
    const u16* v = &s_tri[t * 3];
    for (int k = 0; k < 3; k++) out[k] = v[(corner + k) % 3];
    s_mark[t] = stamp;
    int n = 3;
    while (n < 65535) {
        u16 x = out[n - 2], y = out[n - 1];
        int nt = (n & 1) ? along(y, x, stamp, &out[n]) : along(x, y, stamp, &out[n]);
        if (nt < 0) break;
        s_mark[nt] = stamp;
        n++;
    }
    return n;
}

int strip_make(const u16* tri, int ntri, int nverts, u16* out, u16* len) {
    s_tri = tri;
    s_first = pi_alloc(sizeof(u32) * (nverts + 2), 8, "strip vertices");
    s_adj = pi_alloc(sizeof(u32) * (ntri * 3 + 1), 8, "strip edges");
    s_mark = pi_alloc(sizeof(u32) * (ntri + 1), 8, "strip marks");
    u16* trial = pi_alloc(sizeof(u16) * (ntri + 4), 8, "strip trial");
    // counted one slot up, so the fill below leaves every vertex pointing at its own first entry
    for (int i = 0; i < ntri * 3; i++) s_first[tri[i] + 2]++;
    for (int i = 2; i < nverts + 2; i++) s_first[i] += s_first[i - 1];
    for (int i = 0; i < ntri * 3; i++) s_adj[s_first[tri[i] + 1]++] = (u32)(i / 3);

    int n = 0, at = 0;
    u32 stamp = 0;
    for (int t = 0; t < ntri; t++) {
        if (s_mark[t] == TAKEN) continue;
        int best = 0, from = 0;
        for (int c = 0; c < 3; c++) {
            int l = walk(t, c, ++stamp, trial);
            if (l > best) { best = l; from = c; }
        }
        len[n] = (u16)walk(t, from, TAKEN, &out[at]);
        at += len[n++];
    }
    pi_free(trial); pi_free(s_mark); pi_free(s_adj); pi_free(s_first);
    return n;
}

static u8* put(u8* o, const u16* v, int n, int nattr) {
    for (int i = 0; i < n; i++)
        for (int k = 0; k < nattr; k++) { *o++ = (u8)(v[i] >> 8); *o++ = (u8)v[i]; }
    return o;
}

static u8* head(u8* o, u8 op, int n) { *o++ = op; *o++ = (u8)(n >> 8); *o++ = (u8)n; return o; }

void* strip_dl(const u16* tri, int ntri, int nverts, int nattr, u8 fmt, u32* size) {
    u16* cw = pi_alloc(sizeof(u16) * (ntri * 3 + 1), 8, "strip winding");
    int nt = 0;
    for (int i = 0; i < ntri; i++) {
        u16 a = tri[i * 3], b = tri[i * 3 + 1], c = tri[i * 3 + 2];
        if (a == b || b == c || a == c) continue;
        cw[nt * 3] = a; cw[nt * 3 + 1] = c; cw[nt * 3 + 2] = b;   // gx fronts are clockwise
        nt++;
    }
    u16* v = pi_alloc(sizeof(u16) * (nt * 3 + 1), 8, "strip out");
    u16* len = pi_alloc(sizeof(u16) * (nt + 1), 8, "strip lengths");
    int n = strip_make(cw, nt, nverts, v, len);

    const int chunk = 65535 / 3 * 3;
    int loose = 0, joined = 0, bytes = 0;
    for (int i = 0; i < n; i++)
        if (len[i] == 3) loose += 3;
        else { joined += len[i]; bytes += 3; }
    bytes += (joined + loose) * nattr * 2 + 3 * ((loose + chunk - 1) / chunk);
    *size = (u32)(bytes + 31) & ~31u;
    u8* dl = pi_alloc(*size ? *size : 32, 32, "display list");
    u8* o = dl;
    int nl = 0;
    for (int i = 0, at = 0; i < n; at += len[i++]) {
        if (len[i] == 3) { memmove(&cw[nl], &v[at], 6); nl += 3; continue; }
        o = head(o, GX_TRIANGLESTRIP | fmt, len[i]);
        o = put(o, &v[at], len[i], nattr);
    }
    for (int at = 0; at < nl; at += chunk) {
        int k = nl - at < chunk ? nl - at : chunk;
        o = head(o, GX_TRIANGLES | fmt, k);
        o = put(o, &cw[at], k, nattr);
    }
    DCFlushRange(dl, *size ? *size : 32);
    pi_free(len); pi_free(v); pi_free(cw);
    return dl;
}
