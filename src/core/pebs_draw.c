// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// lean part submission for pebs: the toon setup is primed once per character through
// gfx_draw, then each part only swaps matrices, vertex arrays and the tint register.
// crowds of fifty pebs spend most of their cpu here, so it stays small
#include "pebs_internal.h"

static Mtx s_view;
void pebs_vtx_fmt(void);
void lean_bind(const Mesh* m);
static int dl_indices(const Mesh* m, u16* out, int max);
static int s_desc = -1;
static bool s_gloss_on;
static u32 s_tris, s_draws, s_tris_last, s_draws_last, s_frame = 0xffffffffu;

static void frame_check(void) {
    u32 f = gfx_frame_count();
    if (f == s_frame) return;
    s_frame = f;
    s_tris_last = s_tris; s_draws_last = s_draws;
    s_tris = s_draws = 0;
}

u32 pebs_tris_last_frame(void) { frame_check(); return s_tris_last; }
u32 pebs_draws_last_frame(void) { frame_check(); return s_draws_last; }

void lean_begin(void) {
    frame_check();
    Mtx id;
    mtx_identity(id);
    gfx_view_mtx(s_view);
    // loads the toon channels, ambient, ramp texgen and the two-stage tev exactly like gfx_draw
    gfx_gloss(0);
    gfx_draw(g_pm.dummy, id, WHITE);
    pebs_vtx_fmt();
    s_desc = -1;
    s_gloss_on = false;
}

void lean_dirty(void) { s_desc = -1; }

// skin and hair catch the sun like a mii's: the same lean path with the gloss stage primed
void lean_gloss(bool on) {
    if (gfx_in_shadow_pass() || on == s_gloss_on) return;
    Mtx id;
    mtx_identity(id);
    gfx_gloss(on ? 0.25f : 0);
    gfx_draw(g_pm.dummy, id, WHITE);
    s_gloss_on = on;
    s_desc = -1;
}

// loads view * model and its normal matrix into a position/normal slot
static void load_slot(Mtx model, u32 slot) {
    Mtx mv, n;
    guMtxConcat(s_view, model, mv);
    GX_LoadPosMtxImm(mv, slot);
    // inverse transpose of the 3x3 from cofactors: rows are cross products of the rows
    V3 r0 = v3(mv[0][0], mv[0][1], mv[0][2]), r1 = v3(mv[1][0], mv[1][1], mv[1][2]), r2 = v3(mv[2][0], mv[2][1], mv[2][2]);
    V3 c0 = v3_cross(r1, r2), c1 = v3_cross(r2, r0), c2 = v3_cross(r0, r1);
    float det = v3_dot(r0, c0);
    float k = fabsf(det) > 1e-12f ? 1.0f / det : 0;
    n[0][0] = c0.x * k; n[0][1] = c0.y * k; n[0][2] = c0.z * k; n[0][3] = 0;
    n[1][0] = c1.x * k; n[1][1] = c1.y * k; n[1][2] = c1.z * k; n[1][3] = 0;
    n[2][0] = c2.x * k; n[2][1] = c2.y * k; n[2][2] = c2.z * k; n[2][3] = 0;
    GX_LoadNrmMtxImm(n, slot);
    if (s_gloss_on && slot == GX_PNMTX0) GX_LoadTexMtxImm(n, GX_TEXMTX2, GX_MTX3x4);
}

void lean_load(Mtx model) {
    load_slot(model, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    s_desc = -1;
}

void lean_draw(const Mesh* m, Mtx model, GXColor tint) {
    if (!m || !m->dl_size) return;
    load_slot(model, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);
    lean_bind(m);
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_CallDispList(m->dl, m->dl_size);
    gfx_count(m->ntris, 1);
    s_tris += m->ntris;
    s_draws++;
}

// the head shader and billboards change the tev setup; call before more lean draws
void lean_reprime(void) { lean_begin(); }

// ------------------------------------------------------------------ memory
// every allocation of the character system goes through here: checked, zeroed, counted,
// and loud when the heap runs dry (one place to switch to the engine allocator)
#include "mem.h"
#include "test.h"

static u32 s_mem_used, s_mem_peak;

void* pebs_alloc(u32 size, u32 align) {
    // pi_alloc zero-fills and stops loudly on exhaustion
    void* p = pi_alloc((size + 31) & ~31u, align < 32 ? 32 : align, "pebs");
    s_mem_used += size;
    if (s_mem_used > s_mem_peak) s_mem_peak = s_mem_used;
    return p;
}

void pebs_free(void* p, u32 size) {
    if (!p) return;
    pi_free(p);
    s_mem_used -= size;
}

u32 pebs_mem_used(void) { return s_mem_used; }
u32 pebs_mem_peak(void) { return s_mem_peak; }

// ------------------------------------------------------------------ mirrored pairs
// left and right limbs share one draw: both meshes' vertices sit in one array set and
// every vertex carries a matrix index, so each side picks its own transform from the
// hardware matrix palette

// reads the triangles back out of a mesh's own display list
static int dl_indices(const Mesh* m, u16* out, int max) {
    const u8* d = m->dl;
    u32 n = m->dl_size, i = 0;
    int k = 0, stride = (m->has_uv ? 4 : 3) * 2;
    while (i + 3 <= n) {
        u8 op = d[i] & 0xf8;
        if (op == 0) { i++; continue; }
        if (op != GX_TRIANGLES && op != GX_TRIANGLESTRIP) break;
        u32 cnt = (u32)d[i + 1] << 8 | d[i + 2];
        i += 3;
        u16 a = 0, b = 0;
        for (u32 v = 0; v < cnt && i + stride <= n; v++, i += stride) {
            u16 c = (u16)(d[i] << 8 | d[i + 1]);
            if (op == GX_TRIANGLES) { if (k < max) out[k++] = c; continue; }
            if (v >= 2 && k + 3 <= max) { out[k++] = v & 1 ? b : a; out[k++] = v & 1 ? a : b; out[k++] = c; }
            a = b; b = c;
        }
    }
    return k;
}

// ------------------------------------------------------------------ compact meshes
// every character mesh is re-encoded after it is built: 16-bit positions, 8-bit normals,
// rgb565 colours, 8-bit indices when a mesh has under 256 vertices, and triangle strips.
// about a third of the float layout, drawn through one vertex format of our own
#define PFMT GX_VTXFMT6
#define PFRAC 13

void pebs_vtx_fmt(void) {
    GX_SetVtxAttrFmt(PFMT, GX_VA_POS, GX_POS_XYZ, GX_S16, PFRAC);
    GX_SetVtxAttrFmt(PFMT, GX_VA_NRM, GX_NRM_XYZ, GX_S8, 0);
    GX_SetVtxAttrFmt(PFMT, GX_VA_CLR0, GX_CLR_RGB, GX_RGB565, 0);
    GX_SetVtxAttrFmt(PFMT, GX_VA_TEX0, GX_TEX_ST, GX_S16, PFRAC);
}

static s16 q16(float v) { int i = (int)lrintf(v * (1 << PFRAC)); return (s16)(i < -32768 ? -32768 : i > 32767 ? 32767 : i); }
static s8 qn(float v) { int i = (int)lrintf(v * 64.0f); return (s8)(i < -127 ? -127 : i > 127 ? 127 : i); }

typedef struct { void* pos; void* nrm; void* clr; void* uv; } Packed;

static void pack_verts(const Mesh* m, Packed* o, int nv_total, int at) {
    s16* p = (s16*)o->pos + at * 3;
    s8* n = (s8*)o->nrm + at * 3;
    u16* c = (u16*)o->clr + at;
    for (int i = 0; i < m->nverts; i++) {
        p[i * 3] = q16(m->pos[i * 3]); p[i * 3 + 1] = q16(m->pos[i * 3 + 1]); p[i * 3 + 2] = q16(m->pos[i * 3 + 2]);
        n[i * 3] = qn(m->nrm[i * 3]); n[i * 3 + 1] = qn(m->nrm[i * 3 + 1]); n[i * 3 + 2] = qn(m->nrm[i * 3 + 2]);
        const u8* k = &m->clr[i * 4];
        c[i] = (u16)(((k[0] >> 3) << 11) | ((k[1] >> 2) << 5) | (k[2] >> 3));
    }
    if (o->uv && m->uv) {
        s16* u = (s16*)o->uv + at * 2;
        for (int i = 0; i < m->nverts * 2; i++) u[i] = q16(m->uv[i]);
    }
    (void)nv_total;
}

// greedy strips over directed edges: tri j of a strip is (v_j, v_j+1, v_j+2), every odd one
// flipped, so the next triangle must hold the edge in the right direction
#define EH 65536
#define MAXT 16384
static u32* s_ek;
static u8* s_dlbuf;
static u16 *s_idx, *s_strip, *s_singles;
static u16* s_et;
static u8* s_used;

static u32 ekey(u16 a, u16 b) { return (u32)a << 16 | b; }
static void eput(u16 a, u16 b, u16 t) {
    u32 k = ekey(a, b), h = (k * 2654435761u) >> 16;
    while (s_ek[h] != 0xffffffffu) h = (h + 1) & (EH - 1);
    s_ek[h] = k; s_et[h] = t;
}
static int efind(u16 a, u16 b) {
    u32 k = ekey(a, b), h = (k * 2654435761u) >> 16;
    while (s_ek[h] != 0xffffffffu) {
        if (s_ek[h] == k && !s_used[s_et[h]]) return s_et[h];
        h = (h + 1) & (EH - 1);
    }
    return -1;
}

// writes strips (and leftover single triangles as one list) into d; returns bytes written.
// mtx >= 0 adds a direct matrix index before every vertex (left/right pairs)
static u32 emit(u8* d, const u16* idx, int nt, int base, int nattr, bool i8, int mtx) {
    for (int i = 0; i < EH; i++) s_ek[i] = 0xffffffffu;
    memset(s_used, 0, nt);
    for (int t = 0; t < nt; t++) {
        eput(idx[t * 3], idx[t * 3 + 1], (u16)t);
        eput(idx[t * 3 + 1], idx[t * 3 + 2], (u16)t);
        eput(idx[t * 3 + 2], idx[t * 3], (u16)t);
    }
    u8* o = d;
    u16* strip = s_strip;
    u16* singles = s_singles;
    int ns = 0;
    int vsz = (mtx >= 0 ? 1 : 0) + nattr * (i8 ? 1 : 2);
    #define PUTV(v) do { if (mtx >= 0) *o++ = (u8)mtx; u16 vv = (u16)((v) + base); \
        for (int a_ = 0; a_ < nattr; a_++) { if (i8) *o++ = (u8)vv; else { *o++ = vv >> 8; *o++ = vv & 0xff; } } } while (0)
    for (int t = 0; t < nt; t++) {
        if (s_used[t]) continue;
        s_used[t] = 1;
        int len = 3;
        strip[0] = idx[t * 3]; strip[1] = idx[t * 3 + 1]; strip[2] = idx[t * 3 + 2];
        while (len < MAXT - 2) {
            u16 x = strip[len - 2], y = strip[len - 1];
            int j = len - 2;
            int n = (j & 1) ? efind(y, x) : efind(x, y);
            if (n < 0) break;
            s_used[n] = 1;
            const u16* tr = &idx[n * 3];
            u16 p = (j & 1) ? y : x, q = (j & 1) ? x : y, w = tr[0];
            for (int k = 0; k < 3; k++) if (tr[k] == p && tr[(k + 1) % 3] == q) w = tr[(k + 2) % 3];
            strip[len++] = w;
        }
        if (len == 3) { memcpy(&singles[ns * 3], strip, 6); ns++; continue; }
        *o++ = (u8)(GX_TRIANGLESTRIP | PFMT); *o++ = (u8)(len >> 8); *o++ = (u8)len;
        for (int k = 0; k < len; k++) PUTV(strip[k]);
    }
    if (ns) {
        int nv = ns * 3;
        *o++ = (u8)(GX_TRIANGLES | PFMT); *o++ = (u8)(nv >> 8); *o++ = (u8)nv;
        for (int k = 0; k < nv; k++) PUTV(singles[k]);
    }
    #undef PUTV
    (void)vsz;
    return (u32)(o - d);
}

#define DLBUF (640 * 1024)
static void compact_scratch(bool on) {
    if (on && !s_ek) {
        s_ek = pebs_alloc(EH * 4, 32);
        s_et = pebs_alloc(EH * 2, 32);
        s_used = pebs_alloc(MAXT, 32);
        s_dlbuf = pebs_alloc(DLBUF, 32);
        s_idx = pebs_alloc(MAXT * 3 * 2, 32);
        s_strip = pebs_alloc(MAXT * 2, 32);
        s_singles = pebs_alloc(MAXT * 3 * 2, 32);
    } else if (!on && s_ek) {
        pebs_free(s_ek, EH * 4); pebs_free(s_et, EH * 2); pebs_free(s_used, MAXT);
        pebs_free(s_dlbuf, DLBUF); pebs_free(s_idx, MAXT * 3 * 2);
        pebs_free(s_strip, MAXT * 2); pebs_free(s_singles, MAXT * 3 * 2);
        s_ek = NULL;
    }
}

static void* copy_dl(u32 n, u32* out_size) {
    u32 sz = (n + 31) & ~31u;
    memset(s_dlbuf + n, 0, sz - n);
    u8* d = pebs_alloc(sz, 32);
    memcpy(d, s_dlbuf, sz);
    DCFlushRange(d, sz);
    *out_size = sz;
    return d;
}

// re-encodes a mesh in place; it is then only drawable through the lean path
// display lists gx built are released only after the gpu has drained, a few frames on: freed
// at once, a late write into the reused memory corrupted whoever allocated it next
static void* s_dead[1024];
static int s_ndead;
static void defer_free(void* p) {
    if (!p) return;
    if (s_ndead < 1024) s_dead[s_ndead++] = p;
}
void compact_release(void) {
    GX_DrawDone();
    for (int i = 0; i < s_ndead; i++) pi_free(s_dead[i]);
    s_ndead = 0;
}

void mesh_compact(Mesh* m) {
    if (!m || !m->dl_size || m->hull == (f32*)m) return;   // empty or already done
    compact_scratch(true);
    int nidx = dl_indices(m, s_idx, MAXT * 3);
    int nv = m->nverts;
    Packed o = {pebs_alloc(nv * 6, 32), pebs_alloc(nv * 3, 32), pebs_alloc(nv * 2, 32), m->has_uv ? pebs_alloc(nv * 4, 32) : NULL};
    pack_verts(m, &o, nv, 0);
    u32 n = emit(s_dlbuf, s_idx, nidx / 3, 0, m->has_uv ? 4 : 3, nv <= 255, -1);
    u32 dsz;
    void* dl = copy_dl(n, &dsz);
    pi_free(m->pos); pi_free(m->nrm); pi_free(m->clr);
    if (m->uv) pi_free(m->uv);
    defer_free(m->dl);
    DCFlushRange(o.pos, nv * 6); DCFlushRange(o.nrm, nv * 3); DCFlushRange(o.clr, nv * 2);
    if (o.uv) DCFlushRange(o.uv, nv * 4);
    m->pos = o.pos; m->nrm = o.nrm; m->clr = o.clr; m->uv = o.uv;
    m->dl = dl; m->dl_size = dsz;
    m->hull = (f32*)m;   // marks the compact layout
}

void pmesh_free(Mesh* m) {
    if (!m) return;
    if (m->hull == (f32*)m) return;   // compact meshes stay (shared pointers)
    pi_free(m->pos); pi_free(m->nrm); pi_free(m->clr);
    if (m->uv) pi_free(m->uv);
    defer_free(m->dl);
    m->pos = m->nrm = m->uv = NULL; m->clr = NULL; m->dl = NULL; m->dl_size = 0;
}

void compact_done(void) { compact_scratch(false); }

// binds a compact mesh's arrays for the lean vertex format
void lean_bind(const Mesh* m) {
    bool i8 = m->nverts <= 255;
    int key = (m->has_uv ? 1 : 0) | (i8 ? 2 : 0) | 4;
    if (key != s_desc) {
        u8 t = i8 ? GX_INDEX8 : GX_INDEX16;
        GX_ClearVtxDesc();
        GX_SetVtxDesc(GX_VA_POS, t);
        GX_SetVtxDesc(GX_VA_NRM, t);
        GX_SetVtxDesc(GX_VA_CLR0, t);
        if (m->has_uv) GX_SetVtxDesc(GX_VA_TEX0, t);
        s_desc = key;
    }
    GX_SetArray(GX_VA_POS, m->pos, 6);
    GX_SetArray(GX_VA_NRM, m->nrm, 3);
    GX_SetArray(GX_VA_CLR0, m->clr, 2);
    if (m->has_uv) GX_SetArray(GX_VA_TEX0, m->uv, 4);
}

PairMesh* pair_build(const Mesh* a, const Mesh* b) {
    if (!a || !b || !a->dl_size || !b->dl_size) return NULL;
    compact_scratch(true);
    int nv = a->nverts + b->nverts;
    PairMesh* p = pebs_alloc(sizeof(PairMesh), 32);
    Packed o = {pebs_alloc(nv * 6, 32), pebs_alloc(nv * 3, 32), pebs_alloc(nv * 2, 32), NULL};
    pack_verts(a, &o, nv, 0);
    pack_verts(b, &o, nv, a->nverts);
    bool i8 = nv <= 255;
    int na = dl_indices(a, s_idx, MAXT * 3);
    u32 n = emit(s_dlbuf, s_idx, na / 3, 0, 3, i8, GX_PNMTX1);
    int nb = dl_indices(b, s_idx, MAXT * 3);
    n += emit(s_dlbuf + n, s_idx, nb / 3, a->nverts, 3, i8, GX_PNMTX2);
    p->dl = copy_dl(n, &p->dl_size);
    DCFlushRange(o.pos, nv * 6); DCFlushRange(o.nrm, nv * 3); DCFlushRange(o.clr, nv * 2);
    p->pos = o.pos; p->nrm = o.nrm; p->clr = o.clr;
    p->nverts = (u16)nv;
    p->ntris = (u32)(na + nb) / 3;
    p->bytes = sizeof(PairMesh) + nv * 11 + p->dl_size;
    return p;
}

void lean_pair(const PairMesh* p, Mtx a, Mtx b, GXColor tint) {
    if (!p || !p->dl_size) return;
    load_slot(a, GX_PNMTX1);
    load_slot(b, GX_PNMTX2);
    bool i8 = p->nverts <= 255;
    int key = 8 | (i8 ? 2 : 0);
    if (s_desc != key) {
        u8 t = i8 ? GX_INDEX8 : GX_INDEX16;
        GX_ClearVtxDesc();
        GX_SetVtxDesc(GX_VA_PTNMTXIDX, GX_DIRECT);
        GX_SetVtxDesc(GX_VA_POS, t);
        GX_SetVtxDesc(GX_VA_NRM, t);
        GX_SetVtxDesc(GX_VA_CLR0, t);
        s_desc = key;
    }
    GX_SetArray(GX_VA_POS, p->pos, 6);
    GX_SetArray(GX_VA_NRM, p->nrm, 3);
    GX_SetArray(GX_VA_CLR0, p->clr, 2);
    GX_SetTevKColor(GX_KCOLOR0, tint);
    GX_CallDispList(p->dl, p->dl_size);
    gfx_count(p->ntris, 1);
    s_tris += p->ntris;
    s_draws++;
}
