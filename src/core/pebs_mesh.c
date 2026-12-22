// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
// peb meshes, built once at boot at four detail levels: the shared builders, then heads, ears,
// noses and facial hair. bodies, hair and hats live in their own files
#include "pebs_internal.h"

#include <stdlib.h>
#include "mem.h"

PebMeshes g_pm;

GXColor grey(float k) { u8 v = (u8)clampf(k * 255.0f, 0, 255); return rgb(v, v, v); }

// ------------------------------------------------------------------ soft builder
// vertices live in their bone's own space (the colour's alpha names the bone when there is a rest
// pose). normals are averaged over the faces in that shared rest pose, so a surface that crosses
// from one bone to the next still shades smoothly

typedef struct { V3 p, n; GXColor c; float u, v; int weld; } SVert;
#define SV_MAX 8000
#define ST_MAX 16000
static SVert* s_sv;
static u16* s_st;
static int s_nsv, s_nst;
static const V3* s_rest;

void pb_begin(const V3* rest) {
    if (!s_sv) {
        s_sv = pi_alloc(sizeof(SVert) * SV_MAX, 32, "peb builder");
        s_st = pi_alloc(sizeof(u16) * 3 * ST_MAX, 32, "peb builder");
    }
    s_nsv = s_nst = 0;
    s_rest = rest;
}

void pb_done(void) {
    pi_free(s_sv);
    pi_free(s_st);
    s_sv = NULL;
    s_st = NULL;
}

int pb_count(void) { return s_nsv; }

int pb_uv(V3 p, GXColor c, float u, float v) {
    if (s_nsv >= SV_MAX) return SV_MAX - 1;
    s_sv[s_nsv] = (SVert){p, {0, 0, 0}, c, u, v, -1};
    return s_nsv++;
}

int pb_v(V3 p, GXColor c) { return pb_uv(p, c, 0, 0); }

void pb_tri(int a, int b, int c) {
    if (s_nst >= ST_MAX || a == b || b == c || a == c) return;
    u16* t = &s_st[s_nst++ * 3];
    t[0] = (u16)a; t[1] = (u16)b; t[2] = (u16)c;
}

void pb_quad(int a, int b, int c, int d) { pb_tri(a, b, c); pb_tri(a, c, d); }

// joins two rows of n vertices; closed wraps the last back to the first
void pb_rows(int a, int b, int n, bool closed) {
    for (int i = 0; i + (closed ? 0 : 1) < n; i++) {
        int i1 = (i + 1) % n;
        pb_quad(a + i, a + i1, b + i1, b + i);
    }
}

// two vertices that sit in one place shade as one (a texture seam): b takes a's normal
void pb_weld(int a, int b) { s_sv[b].weld = a; }

int pb_copy(int a, float shade) {
    SVert v = s_sv[a];
    return pb_uv(v.p, color_scale(v.c, shade), v.u, v.v);
}

void pb_paint(int a, GXColor c) { s_sv[a].c = color_scale(c, s_sv[a].c.r / 255.0f); }

Mesh* pb_end(void) {
    for (int i = 0; i < s_nst; i++) {
        const u16* t = &s_st[i * 3];
        V3 p[3];
        for (int k = 0; k < 3; k++) p[k] = s_rest ? v3_add(s_sv[t[k]].p, s_rest[s_sv[t[k]].c.a]) : s_sv[t[k]].p;
        V3 n = v3_cross(v3_sub(p[1], p[0]), v3_sub(p[2], p[0]));
        for (int k = 0; k < 3; k++) {
            SVert* v = &s_sv[t[k]];
            if (v->weld >= 0) v = &s_sv[v->weld];
            v->n = v3_add(v->n, n);
        }
    }
    mb_begin(0);
    for (int i = 0; i < s_nsv; i++) {
        const SVert* v = &s_sv[i];
        V3 n = v->weld >= 0 ? s_sv[v->weld].n : v->n;
        mb_vert_uv(v->p, v3_norm(v3_scale(n, 1e4f)), v->c, v->u, v->v);
    }
    for (int i = 0; i < s_nst; i++) mb_tri(s_st[i * 3], s_st[i * 3 + 1], s_st[i * 3 + 2]);
    return mb_end(0);
}

// ------------------------------------------------------------------ head

// face shapes only reshape the jaw, cheeks and chin (below the ears and the nose), so hats,
// hair, ears and noses fit every shape by construction. {jaw taper, taper start, lower width, chin}
static const float SHAPE[PEB_FACES][4] = {
    {0.21f, -0.05f, 0.000f, 0.00f},     // oval
    {0.11f, -0.20f, 0.050f, -0.07f},    // round: fuller cheeks, short chin
    {0.25f, -0.05f, -0.035f, 0.13f},    // long: narrow with a longer chin
    {0.08f, -0.60f, 0.045f, -0.02f},    // square: a wide jaw that turns late
};

V3 skull_shape(float yaw, float pitch, float f, int shape) {
    const float* k = SHAPE[clampi(shape, 0, PEB_FACES - 1)];
    float cy = cosf(yaw), cp = cosf(pitch);
    float jaw = 1.0f - k[0] * smoothstep(k[1], -1.35f, pitch);
    float lo = smoothstep(-0.25f, -0.8f, pitch);
    float jz = 1.0f + 0.5f * k[2] * lo;
    // the face stays upright down to a real chin; the back of the skull rounds in to the neck
    if (cy > 0) jz *= 1.0f + 0.35f * smoothstep(-0.32f, -1.12f, pitch) * smoothstep(0.0f, 0.5f, cy);
    else jz *= (1.0f + 0.05f * smoothstep(0.0f, -1.0f, cy) * smoothstep(-0.7f, 0.3f, pitch)) * (1.0f - 0.10f * smoothstep(-0.35f, -1.1f, pitch));
    float ys = 1.0f + k[3] * smoothstep(-0.35f, -1.4f, pitch);
    return v3(HX * f * cp * sinf(yaw) * jaw * (1.0f + k[2] * lo), HY * f * sinf(pitch) * ys, HZ * f * cp * cy * jz);
}

V3 skull(float yaw, float pitch, float f) { return skull_shape(yaw, pitch, f, 0); }

// rows are closer together where the jaw turns
static const float ROWS_HERO[] = {-1.5708f, -1.42f, -1.27f, -1.13f, -1.0f, -0.88f, -0.76f, -0.64f, -0.52f, -0.40f, -0.28f, -0.15f, -0.02f, 0.11f,
                                  0.25f, 0.39f, 0.53f, 0.67f, 0.81f, 0.95f, 1.10f, 1.26f, 1.42f, 1.5708f};
static const float ROWS_FULL[] = {-1.5708f, -1.30f, -1.08f, -0.86f, -0.64f, -0.42f, -0.20f, 0.03f, 0.28f, 0.53f, 0.78f, 1.04f, 1.32f, 1.5708f};
static const float ROWS_MED[] = {-1.5708f, -1.12f, -0.74f, -0.32f, 0.14f, 0.62f, 1.10f, 1.5708f};
static const float ROWS_FAR[] = {-1.5708f, -1.0f, -0.40f, 0.30f, 0.95f, 1.5708f};
static const float* const ROWS[PL_COUNT] = {ROWS_HERO, ROWS_FULL, ROWS_MED, ROWS_FAR};
static const int NROWS[PL_COUNT] = {ARRAY_LEN(ROWS_HERO), ARRAY_LEN(ROWS_FULL), ARRAY_LEN(ROWS_MED), ARRAY_LEN(ROWS_FAR)};
static const int SEG_HEAD[PL_COUNT] = {40, 22, 12, 8};

// under hair the crown of the head is never seen, so haired heads leave it out, and sink the rest
// of the scalp clear of the hair's own facets
static float crown_line(float yaw) { return 0.40f + 0.47f * cosf(yaw) + 0.05f * cosf(2 * yaw); }
static const float SCALP_SINK[PL_COUNT] = {0.03f, 0.05f, 0.10f, 0.17f};

enum { HEAD_WHOLE, HEAD_HAIRED, HEAD_FRONT };

static Mesh* head_mesh(int shape, int lod, int part) {
    int nu = SEG_HEAD[lod], nv = NROWS[lod];
    float hi[64];
    for (int i = 0; part && i <= nu; i++) hi[i] = hairline_hi(((float)i / nu - 0.5f) * TAU_F);
    pb_begin(NULL);
    for (int j = 0; j < nv; j++)
        for (int i = 0; i <= nu; i++) {
            float yaw = ((float)i / nu - 0.5f) * TAU_F, pitch = ROWS[lod][j];
            // the jaw's own shadow falls on its underside
            float sh = 1.0f - 0.16f * smoothstep(-0.95f, -1.4f, pitch) - 0.05f * smoothstep(0.2f, -0.6f, cosf(yaw)) * smoothstep(-0.2f, -0.8f, pitch);
            float sink = part ? SCALP_SINK[lod] * smoothstep(lod == PL_FAR ? 0 : 0.08f, lod == PL_FAR ? 0.12f : 0.40f, pitch - hi[i]) : 0;
            if (part && lod == PL_FAR && cosf(yaw) < -0.5f) sink = maxf(sink, 0.09f * smoothstep(-0.7f, -0.4f, pitch));
            pb_uv(skull_shape(yaw, pitch, 1 - sink, shape), grey(sh), 0.5f + yaw / (2 * FR_YAW_SPAN), 0.5f - pitch / (2 * FR_PITCH_SPAN));
        }
    for (int j = 0; j < nv; j++) pb_weld(j * (nu + 1), j * (nu + 1) + nu);
    // the pole rows are one point each
    for (int i = 1; i < nu; i++) { pb_weld(0, i); pb_weld((nv - 1) * (nu + 1), (nv - 1) * (nu + 1) + i); }
    for (int j = 0; j + 1 < nv; j++)
        for (int i = 0; i < nu; i++) {
            float yaw = ((i + 0.5f) / nu - 0.5f) * TAU_F;
            if (part && ROWS[lod][j] > crown_line(yaw)) continue;
            if (part == HEAD_FRONT && cosf(yaw) < 0) continue;
            int a = j * (nu + 1) + i, b = a + nu + 1;
            if (j == 0) pb_tri(a, b + 1, b);
            else if (j == nv - 2) pb_tri(a, a + 1, b);
            else pb_quad(a, a + 1, b + 1, b);
        }
    return pb_end();
}

// ------------------------------------------------------------------ ears and noses

// a point on the ear: a around the outline (0 up, then toward the back), r out from the middle
static V3 ear_pt(int sd, float a, float r, float out) {
    float s = sinf(a), c = cosf(a);
    // wide at the top, narrowing to the lobe; the back edge stands off the head
    float z = -s * r * (0.0205f + 0.0035f * c), y = c * r * 0.0300f;
    V3 o = skull(sd * 1.50f, -0.10f, 0.985f);
    return v3(o.x + sd * (out + 0.0065f * s * r + 0.0015f * c * r), o.y + y, o.z - 0.008f + z);
}

// the bowl stays just off the skin, which bulges in at its front
static V3 ear_bowl(int sd, V3 p) {
    float yaw = sd * 1.5f, pitch = 0;
    V3 q = skull(yaw, pitch, 1);
    for (int i = 0; i < 4; i++) {
        pitch += (p.y - q.y) / HY;
        yaw -= sd * (p.z - q.z) / HZ;
        q = skull(yaw, pitch, 1);
    }
    p.x = sd * maxf(sd * p.x, sd * q.x + 0.0016f);
    return p;
}

static void ears(int lod) {
    // {how far out from the middle, how far off the head, shade}
    static const float R[6][3] = {{0.62f, -0.0060f, 0.80f}, {0.97f, 0.0020f, 0.92f}, {1.00f, 0.0085f, 1.0f}, {0.82f, 0.0105f, 1.0f}, {0.60f, 0.0050f, 0.80f}, {0.30f, 0.0020f, 0.66f}};
    static const u8 L[6] = {PL_MED, PL_HERO, PL_MED, PL_HERO, PL_FULL, PL_HERO};
    int seg = lod == PL_HERO ? 16 : lod == PL_FULL ? 7 : 4;
    for (int sd = -1; sd <= 1; sd += 2) {
        int prev = -1;
        for (int j = 0; j < 6; j++) {
            if (L[j] < lod) continue;
            int b = pb_count();
            for (int i = 0; i < seg; i++) {
                // the top edge tucks in under the hair, so it never catches the full sun
                float a = TAU_F * i / seg, tuck = (j < 2 ? 0.40f : j == 2 ? 0.16f : 0.04f) * maxf(cosf(a), 0);
                V3 p = ear_pt(sd, a, R[j][0], R[j][1]);
                pb_v(j > 3 ? ear_bowl(sd, p) : p, grey(R[j][2] * (1 - tuck)));
            }
            for (int i = 0; prev >= 0 && i < seg; i++) {
                int i1 = (i + 1) % seg;
                if (sd > 0) pb_quad(prev + i, b + i, b + i1, prev + i1);
                else pb_quad(prev + i, prev + i1, b + i1, b + i);
            }
            prev = b;
        }
        // the bowl opens toward the front
        bool med = lod == PL_MED;
        int c = pb_v(ear_bowl(sd, v3_add(ear_pt(sd, 0, 0, med ? 0.006f : 0.001f), v3(0, -0.002f, 0.003f))), grey(med ? 0.86f : 0.62f));
        for (int i = 0; i < seg; i++) {
            int i1 = (i + 1) % seg;
            if (sd > 0) pb_tri(prev + i, c, prev + i1);
            else pb_tri(prev + i, prev + i1, c);
        }
    }
}

V3 ear_lobe(int sd) { return ear_pt(sd, 2.75f, 0.80f, 0.0110f); }

// noses are a relief on the face itself, so their edges melt into the cheeks. {width, length,
// height, y shift, tip up, bridge, wings}; the last two styles are drawn, not modelled
static const float NOSE[NOSE_STYLES][7] = {
    {1.00f, 1.00f, 1.00f, 0.000f, 0.00f, 1.00f, 1.0f}, {1.05f, 0.80f, 0.90f, -0.008f, 0.25f, 0.35f, 0.7f},
    {0.78f, 1.10f, 1.05f, 0.006f, -0.15f, 1.20f, 0.7f}, {1.34f, 0.95f, 0.92f, -0.006f, 0.05f, 0.65f, 1.3f},
    {0.95f, 1.28f, 1.22f, 0.010f, -0.30f, 1.35f, 1.0f}, {0.98f, 0.88f, 1.02f, -0.004f, 0.75f, 0.55f, 0.9f},
};
#define NOSE_TOP 0.020f
#define NOSE_BASE (-0.345f)

static float bump(float x, float w) { float t = x / w; return expf(-t * t); }

static float nose_height(const float* n, float x, float y) {
    // t runs down the ridge: 0 at the brow, 1 where the nose meets the lip
    float t = (NOSE_TOP - y) / (NOSE_TOP - NOSE_BASE);
    float bridge = 0.24f * n[5] * smoothstep(-0.10f, 0.50f, t) * (1 - smoothstep(0.55f, 0.88f, t)) * bump(x, 0.046f * n[0]);
    float tip = bump(t - 0.765f + 0.06f * n[4], t > 0.765f ? 0.125f : 0.21f) * bump(x, 0.056f * n[0]);
    float slope = 0.38f * smoothstep(0.15f, 0.70f, t) * (1 - smoothstep(0.80f, 1.0f, t)) * bump(x, 0.062f * n[0]);
    float wing = 0.40f * n[6] * (bump(x - 0.056f * n[0], 0.029f) + bump(x + 0.056f * n[0], 0.029f)) * bump(t - 0.86f, 0.10f);
    return (maxf(tip, slope) * 0.60f + tip * 0.30f + bridge + wing) * n[2] * 0.128f;
}

static V3 face_normal(float yaw, float pitch) {
    float e = 0.02f;
    return v3_norm(v3_cross(v3_sub(skull(yaw + e, pitch, 1), skull(yaw - e, pitch, 1)), v3_sub(skull(yaw, pitch + e, 1), skull(yaw, pitch - e, 1))));
}

// the head's own flat facet at a direction, and the normal it is shaded with there
static V3 on_facet(int lod, float yaw, float pitch, V3* nrm) {
    const float* row = ROWS[lod];
    int nu = SEG_HEAD[lod], j = 0;
    float u = (yaw / TAU_F + 0.5f) * nu, i = floorf(u), s = u - i;
    while (j + 2 < NROWS[lod] && row[j + 1] <= pitch) j++;
    float t = (pitch - row[j]) / (row[j + 1] - row[j]);
    // the two corners every facet of this cell shares, then the one on its side of the diagonal
    float w[3] = {1 - maxf(s, t), minf(s, t), fabsf(s - t)}, ci[3] = {0, 1, s >= t}, cj[3] = {0, 1, s < t};
    V3 p = v3(0, 0, 0), n = p;
    for (int k = 0; k < 3; k++) {
        float cy = ((i + ci[k]) / nu - 0.5f) * TAU_F, cp = row[j + (int)cj[k]];
        p = v3_add(p, v3_scale(skull(cy, cp, 1), w[k]));
        n = v3_add(n, v3_scale(face_normal(cy, cp), w[k]));
    }
    *nrm = v3_norm(n);
    return p;
}

static Mesh* nose_mesh(int style, int lod) {
    const float* n = NOSE[style];
    int nx = lod == PL_HERO ? 16 : lod == PL_FULL ? 6 : 4, ny = lod == PL_HERO ? 16 : lod == PL_FULL ? 7 : 3;
    float w = 0.115f * n[0] + 0.025f;
    static float flat[17 * 17];
    static V3 face[17 * 17];
    pb_begin(NULL);
    for (int j = 0; j <= ny; j++)
        for (int i = 0; i <= nx; i++) {
            // closer rows toward the tip, and always one on it
            float x = lerpf(-w, w, (float)i / nx), y = lerpf(-0.40f, 0.06f, powf((float)j / ny, lod == PL_MED ? 1.10f : 1.25f));
            float yy = (y - NOSE_TOP) / n[1] + NOSE_TOP, t = (NOSE_TOP - yy) / (NOSE_TOP - NOSE_BASE);
            float h = nose_height(n, x, yy) * (lod == PL_MED ? 1.5f : 1);   // few facets need more height to catch the light
            bool rim = i == 0 || j == 0 || i == nx || j == ny;
            // the flat part lies just under the head's facets, so the nose grows out of the face with no edge
            float f = rim ? -0.008f : h - 0.0035f * (1 - smoothstep(0.0f, 0.020f, h));
            float under = smoothstep(0.86f, 0.98f, t) * (1 - smoothstep(1.0f, 1.12f, t)) * bump(x, 0.06f * n[0]);
            float yaw = x / cosf(y), pitch = y + n[3];
            V3 at = on_facet(lod, yaw, pitch, &face[pb_count()]);
            flat[pb_count()] = rim ? 1 : 1 - smoothstep(0.004f, 0.022f, h);
            pb_v(v3_add(at, skull(yaw, pitch, f)), grey(1 - 0.18f * under));
        }
    for (int j = 0; j < ny; j++) pb_rows(j * (nx + 1), (j + 1) * (nx + 1), nx + 1, false);
    Mesh* m = pb_end();
    // where it is level with the face it shades like the face, so no edge shows
    for (int i = 0; i < m->nverts; i++) {
        float* k = &m->nrm[i * 3];
        V3 r = v3_norm(v3_lerp(v3(k[0], k[1], k[2]), face[i], 0.2f + 0.8f * flat[i]));
        k[0] = r.x; k[1] = r.y; k[2] = r.z;
    }
    DCFlushRange(m->nrm, m->nverts * 12);
    return m;
}

static void build_features(int lod) {
    if (lod == PL_FAR) return;
    pb_begin(NULL);
    ears(lod);
    g_pm.ears[lod] = pb_end();
    for (int st = 0; st < NOSE_STYLES; st++)
        if (NOSE[st][0] > 0) g_pm.nose[0][st][lod] = g_pm.nose[1][st][lod] = nose_mesh(st, lod);
}

// long hair hides the ears
bool hair_covers_ears(int hair) {
    return hair == 2 || hair == 5 || hair == 7 || hair == 13 || hair == 15 || hair == 19 || hair == 20;
}

static void build_head(void) {
    for (int lod = 0; lod < PL_COUNT; lod++) {
        for (int sh = 0; sh < PEB_FACES; sh++) {
            // far heads are a few pixels tall: every shape shares the oval
            bool own = lod < PL_FAR || !sh;
            g_pm.head[sh][lod] = own ? head_mesh(sh, lod, HEAD_WHOLE) : g_pm.head[0][lod];
            g_pm.head_haired[sh][lod] = own ? head_mesh(sh, lod, HEAD_HAIRED) : g_pm.head_haired[0][lod];
            if (lod < PL_MED) g_pm.head_front[sh][lod] = head_mesh(sh, lod, HEAD_FRONT);
        }
        build_features(lod);
    }
    mb_begin(0);
    mb_sphere(NULL, 10, 7, WHITE);
    g_pm.blob = mb_end(0);
    mb_begin(0);
    u16 a = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    u16 b = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    u16 c = mb_vert(v3(0, 0, 0), v3(0, 0, 1), WHITE);
    mb_tri(a, b, c);
    g_pm.dummy = mb_end(0);
}

// ------------------------------------------------------------------ facial hair
// two soft-edged layers over the face: the lip and the jaw. the meshes only carry the volume, the
// outline is painted in their texture's alpha (pebs_face.c), so no polygon edge ever shows

int fh_shell(int style) {
    static const s8 M[PEB_FACIAL_HAIRS] = {-1, FHS_STACHE, FHS_BEARD, -1, FHS_GOATEE, FHS_STRAP, FHS_CHIN, FHS_SHORT};
    return M[((style % PEB_FACIAL_HAIRS) + PEB_FACIAL_HAIRS) % PEB_FACIAL_HAIRS];
}

// how far each layer stands off the skin, as a fraction of the head's radius. it settles back onto
// the skin inside the painted outline, so the silhouette never shows a gap behind the hair
static float fh_volume(int k, float yaw, float pitch) {
    float a = fabsf(yaw), x = sinf(a) * cosf(pitch);
    float pad = smoothstep(-0.70f, -0.90f, pitch) * smoothstep(-1.42f, -1.20f, pitch) * (1 - smoothstep(0.02f, 0.17f, x));
    float under = lerpf(-1.42f, -0.70f, smoothstep(0.35f, 1.35f, a));
    float jaw = smoothstep(1.35f, 0.95f, a) * smoothstep(-0.44f, -0.78f, pitch) * smoothstep(under, under + 0.30f, pitch);
    switch (k) {
        case FHS_BEARD: return 0.050f * jaw + 0.055f * pad;
        case FHS_SHORT: return 0.016f * jaw + 0.018f * pad;
        case FHS_GOATEE: return 0.055f * pad;
        case FHS_CHIN: return 0.036f * pad;
        case FHS_STRAP: return 0;
        default: return 0;
    }
}

const FhWindow FH_JAW[FH_SHELLS] = {
    [FHS_BEARD] = {1.55f, 0.06f, -1.46f}, [FHS_SHORT] = {1.55f, 0.06f, -1.46f}, [FHS_STRAP] = {1.55f, 0.06f, -1.46f},
    [FHS_GOATEE] = {0.80f, -0.50f, -1.50f}, [FHS_CHIN] = {0.80f, -0.50f, -1.50f}};
const FhWindow FH_LIP = {0.42f, -0.26f, -0.74f};

// a piece of the head's own grid, so it follows every facet of the face under it
static Mesh* fh_patch(int k, int shape, bool lip, int lod) {
    const FhWindow* w = lip ? &FH_LIP : &FH_JAW[k];
    int nu = SEG_HEAD[lod], nv = NROWS[lod];
    int i0 = (int)floorf((0.5f - w->yaw / TAU_F) * nu), i1 = nu - i0, j0 = 0, j1 = nv - 1;
    while (j0 + 1 < nv && ROWS[lod][j0 + 1] <= w->bottom) j0++;
    while (j1 > 0 && ROWS[lod][j1 - 1] >= w->top) j1--;
    int n = i1 - i0 + 1;
    pb_begin(NULL);
    for (int j = j0; j <= j1; j++)
        for (int i = i0; i <= i1; i++) {
            float yaw = ((float)i / nu - 0.5f) * TAU_F, pitch = ROWS[lod][j], f = 1.006f;
            if (!lip) f += fh_volume(k, yaw, pitch);
            else if (k != FHS_CHIN) f += 0.030f * smoothstep(0.40f, 0.12f, fabsf(yaw)) * bump(pitch + 0.44f, 0.09f);
            pb_uv(skull_shape(yaw, pitch, f, shape), grey(lip ? 1.0f : 0.86f + 0.14f * smoothstep(-1.3f, -0.7f, pitch)),
                  0.5f + 0.5f * yaw / w->yaw, (w->top - pitch) / (w->top - w->bottom));
        }
    for (int j = 0; j < j1 - j0; j++) pb_rows(j * n, (j + 1) * n, n, false);
    return pb_end();
}

static void build_facial_hair(int k) {
    for (int sh = 0; sh < PEB_FACES; sh++)
        for (int lod = 0; lod < PL_COUNT; lod++) {
            bool shared = lod == PL_FAR && sh;
            if (k != FHS_STACHE) g_pm.fhair[k][sh][lod] = shared ? g_pm.fhair[k][0][lod] : fh_patch(k, sh, false, lod);
            if (k != FHS_STRAP) g_pm.lip[k][sh][lod] = shared ? g_pm.lip[k][0][lod] : fh_patch(k, sh, true, lod);
        }
}

// ------------------------------------------------------------------ transforms

void mtx_basis(Mtx out, V3 x, V3 y, V3 z, V3 pos) {
    out[0][0] = x.x; out[0][1] = y.x; out[0][2] = z.x; out[0][3] = pos.x;
    out[1][0] = x.y; out[1][1] = y.y; out[1][2] = z.y; out[1][3] = pos.y;
    out[2][0] = x.z; out[2][1] = y.z; out[2][2] = z.z; out[2][3] = pos.z;
}

void mtx_align_y(Mtx out, V3 a, V3 b, float r) {
    V3 d = v3_sub(b, a);
    float len = v3_len(d);
    V3 y = len > 1e-6f ? v3_scale(d, 1.0f / len) : v3(0, 1, 0);
    V3 ref = fabsf(y.z) < 0.9f ? v3(0, 0, 1) : v3(1, 0, 0);
    V3 x = v3_norm(v3_cross(y, ref));
    V3 z = v3_cross(x, y);
    mtx_basis(out, v3_scale(x, r), v3_scale(y, len), v3_scale(z, r), a);
}

// ------------------------------------------------------------------ init

static void compact_parts(PartMesh* pm, int n) {
    for (int i = 0; i < n; i++) { mesh_compact(pm[i].tint); mesh_compact(pm[i].fixed); mesh_compact(pm[i].dangle); }
}

// one builder per call so boot can be sliced. each step packs what it built, so the wide float
// meshes never pile up
static int s_mstep;
bool pebs_mesh_step(void) {
    int k = s_mstep++;
    compact_release();
    if (k == 0) {
        memset(&g_pm, 0, sizeof g_pm);
        build_head();
        build_hair_textures();
        build_hat_textures();
        build_satin_textures();
        for (int lod = 0; lod < PL_COUNT; lod++) {
            for (int sh = 0; sh < PEB_FACES; sh++) { mesh_compact(g_pm.head[sh][lod]); mesh_compact(g_pm.head_haired[sh][lod]); mesh_compact(g_pm.head_front[sh][lod]); }
            for (int st = 0; st < NOSE_STYLES; st++) mesh_compact(g_pm.nose[0][st][lod]);
            mesh_compact(g_pm.ears[lod]);
        }
        mesh_compact(g_pm.blob);
        return false;
    }
    if (k == 1) { build_bodies(); return false; }
    k -= 2;
    if (k < PEB_HAIRS - 1) {
        build_hair_style(k + 1);
        compact_parts(&g_pm.hair[k + 1][0][0], HAIR_FITS * PL_COUNT);
        return false;
    }
    k -= PEB_HAIRS - 1;
    if (k < FH_SHELLS) {
        build_facial_hair(k);
        for (int i = 0; i < PEB_FACES * PL_COUNT; i++) { mesh_compact(g_pm.fhair[k][i / PL_COUNT][i % PL_COUNT]); mesh_compact(g_pm.lip[k][i / PL_COUNT][i % PL_COUNT]); }
        return false;
    }
    k -= FH_SHELLS;
    if (k < PEB_HATS - 1) {
        build_hat(k + 1);
        compact_parts(&g_pm.hat[k + 1][0][0], 2 * PL_COUNT);
        return false;
    }
    k -= PEB_HATS - 1;
    if (k == 0) {
        for (int g = 1; g < PEB_GLASSES; g++) build_glasses(g);
        build_earrings();
        for (int lod = 0; lod < PL_COUNT; lod++) {
            for (int g = 0; g < PEB_GLASSES; g++) mesh_compact(g_pm.glasses[g][lod]);
            mesh_compact(g_pm.earrings[lod]);
        }
        compact_done();
        pb_done();
        return false;
    }
    return true;
}

void pebs_mesh_init(void) {
    while (!pebs_mesh_step()) {}
}
