// placeholder pebs: a capsule body with a head and eyes so games can be built
// against the real api before the full character system lands
#include "pebs.h"
#include "app.h"
#include "draw2d.h"
#include "gfx.h"
#include "test.h"

#include <stdio.h>

static Mesh *s_body, *s_head, *s_eye;
static const GXColor OUTFITS[PEB_OUTFITS] = {
    {239, 83, 80, 255}, {66, 165, 245, 255}, {255, 202, 40, 255}, {102, 187, 106, 255},
    {171, 71, 188, 255}, {255, 138, 101, 255}, {38, 198, 218, 255}, {236, 64, 122, 255},
    {141, 110, 99, 255}, {120, 144, 156, 255}, {255, 255, 255, 255}, {66, 66, 80, 255}};
static const GXColor SKINS[PEB_SKINS] = {
    {255, 224, 196, 255}, {250, 208, 170, 255}, {236, 188, 150, 255}, {214, 160, 120, 255},
    {186, 128, 90, 255}, {150, 100, 70, 255}, {112, 74, 52, 255}, {255, 236, 220, 255}};
static const char* NAMES[] = {"Pip", "Mo", "Kiki", "Bo", "Nori", "Tama", "Lulu", "Zed", "Fifi", "Rocco",
                              "Juno", "Taro", "Mika", "Pom", "Ollie", "Suki", "Bean", "Remy", "Coco", "Dot"};

void pebs_init(void) {
    mb_begin(0); mb_capsule(NULL, 0.3f, 0.2f, 16, WHITE); s_body = mb_end(0.03f);
    mb_begin(0); mb_sphere(NULL, 18, 12, WHITE); s_head = mb_end(0.08f);
    mb_begin(0); mb_sphere(NULL, 8, 6, rgb(30, 30, 40)); s_eye = mb_end(0);
}

void peb_default(Peb* p) {
    memset(p, 0, sizeof *p);
    snprintf(p->name, sizeof p->name, "Pip");
    p->height = p->width = 128;
    p->outfit = 1;
}

void peb_random(Peb* p, u32 seed) {
    Rng r = {seed * 2654435761u + 1};
    peb_default(p);
    snprintf(p->name, sizeof p->name, "%s", peb_random_name(seed));
    p->skin = rng_int(&r, PEB_SKINS); p->outfit = rng_int(&r, PEB_OUTFITS); p->body = rng_int(&r, PEB_BODIES);
    p->eyes = rng_int(&r, PEB_EYES); p->brows = rng_int(&r, PEB_BROWS); p->mouth = rng_int(&r, PEB_MOUTHS);
    p->hair = rng_int(&r, PEB_HAIRS); p->hair_color = rng_int(&r, PEB_HAIR_COLORS); p->hat = rng_int(&r, PEB_HATS);
    p->height = 96 + rng_int(&r, 64); p->width = 96 + rng_int(&r, 64);
}

void pose_reset(PebPose* pose) { memset(pose, 0, sizeof *pose); }
float peb_height(const Peb* p) { return 1.0f * (0.85f + 0.3f * p->height / 255.0f); }
GXColor peb_favorite_color(const Peb* p) { return OUTFITS[p->outfit % PEB_OUTFITS]; }
const char* peb_random_name(u32 seed) { return NAMES[seed % ARRAY_LEN(NAMES)]; }

void peb_draw(const Peb* p, const PebPose* pose, Mtx world) {
    float h = peb_height(p), bob = 0;
    if (pose->anim == PEB_WALK || pose->anim == PEB_RUN) bob = fabsf(sinf(pose->t * 10)) * 0.06f;
    if (pose->anim == PEB_CHEER || pose->anim == PEB_JUMP) bob = fabsf(sinf(pose->t * 6)) * 0.2f;
    Mtx local, m;
    mtx_trs(local, v3(0, bob, 0), 0, v3(h, h, h));
    mtx_mul(m, world, local);
    gfx_draw_outlined(s_body, m, OUTFITS[p->outfit % PEB_OUTFITS], rgb(40, 30, 50));
    mtx_trs(local, v3(0, (0.95f + bob / h) * h, 0), 0, v3(0.34f * h, 0.32f * h, 0.32f * h));
    mtx_mul(m, world, local);
    gfx_draw_outlined(s_head, m, SKINS[p->skin % PEB_SKINS], rgb(40, 30, 50));
    for (int i = -1; i <= 1; i += 2) {
        mtx_trs(local, v3(i * 0.11f * h, (0.98f + bob / h) * h, 0.29f * h), 0, v3(0.04f * h, 0.07f * h, 0.03f * h));
        mtx_mul(m, world, local);
        gfx_draw(s_eye, m, WHITE);
    }
}

void peb_portrait(const Peb* p, PebFace face, float x, float y, float w, float h, float t) {
    gfx_inset_begin(x, y, w, h);
    Camera c = {{0, 0.95f, 2.0f}, {0, 0.85f, 0}, {0, 1, 0}, 30, 0.1f, 10};
    gfx_camera(&c);
    PebPose pose;
    pose_reset(&pose);
    pose.face = face;
    pose.t = t;
    Mtx m;
    mtx_trs(m, v3(0, 0, 0), sinf(t) * 0.2f, v3(1, 1, 1));
    peb_draw(p, &pose, m);
    gfx_inset_end();
}

static void showcase_draw(void) {
    gfx_clear_color(rgb(150, 210, 250));
    Camera c = {{0, 1.6f, 6}, {0, 0.6f, 0}, {0, 1, 0}, 45, 0.1f, 50};
    gfx_camera(&c);
    for (int i = 0; i < 4; i++) {
        Peb p;
        peb_random(&p, i + 1);
        PebPose pose;
        pose_reset(&pose);
        pose.anim = (PebAnim)(i * 3);
        pose.t = app_scene_time();
        Mtx m;
        mtx_trs(m, v3(-2.4f + i * 1.6f, 0, 0), 0.3f, v3(1, 1, 1));
        peb_draw(&p, &pose, m);
    }
    if (test_active() && app_scene_time() > 1.0f) {
        test_shot("pebs_placeholder");
        test_finish(true, NULL);
    }
}

const Scene scene_pebs_showcase = {"pebs_showcase", NULL, NULL, showcase_draw, NULL};
