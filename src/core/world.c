// placeholder world: flat sea and a green mound. the real island replaces this file.
#include "world.h"
#include "app.h"
#include "test.h"

static Mesh *s_sea, *s_island, *s_palm, *s_rock, *s_cloud;
static TimeOfDay s_time = TIME_DAY;
static float s_t;

static float isl_h(float x, float z, void* ud) { float d = sqrtf(x * x + z * z); return 3.0f * (1 - smoothstep(0, 22, d)) - 0.6f; }
static GXColor isl_c(float x, float y, float z, V3 n, void* ud) { return y < 0.4f ? rgb(244, 222, 170) : rgb(110, 196, 92); }

void world_init(void) {
    Mtx m;
    mb_begin(0); mtx_trs(m, v3(0, 0, 0), 0, v3(400, 1, 400)); mb_plane(m, 4, 4, rgb(60, 170, 220)); s_sea = mb_end(0);
    mb_begin(MB_FLAT); mb_heightfield(-24, -24, 24, 24, 32, 32, isl_h, isl_c, NULL); s_island = mb_end(0);
    mb_begin(0);
    mtx_trs(m, v3(0, 0, 0), 0, v3(0.12f, 2.2f, 0.12f)); mb_cylinder(m, 8, false, rgb(150, 105, 70));
    mtx_trs(m, v3(0, 2.2f, 0), 0, v3(1.1f, 0.35f, 1.1f)); mb_sphere(m, 10, 6, rgb(70, 170, 80));
    s_palm = mb_end(0.04f);
    mb_begin(MB_FLAT); mb_sphere(NULL, 6, 4, rgb(150, 150, 160)); s_rock = mb_end(0.03f);
    mb_begin(0); mb_sphere(NULL, 10, 6, WHITE); s_cloud = mb_end(0);
    world_set_time(TIME_DAY);
}

void world_update(void) { s_t += DT; }
TimeOfDay world_time(void) { return s_time; }
GXColor world_sky_top(void) { return rgb(90, 170, 245); }
GXColor world_sky_horizon(void) { return rgb(190, 230, 255); }

void world_set_time(TimeOfDay t) {
    s_time = t;
    gfx_clear_color(world_sky_horizon());
    gfx_sun(v3(-0.4f, -0.8f, -0.45f), WHITE, rgb(90, 90, 90));
    gfx_toon_ramp(rgb(150, 160, 205), rgb(255, 252, 244), 0.06f);
}

void world_draw_sky(void) { gfx_fog(world_sky_horizon(), 40, 160); }

void world_draw_sea(float level) {
    Mtx m;
    mtx_trs(m, v3(0, level, 0), 0, v3(1, 1, 1));
    gfx_draw_soft(s_sea, m, WHITE);
}

void world_draw_island(void) {
    Mtx m;
    mtx_identity(m);
    gfx_draw(s_island, m, WHITE);
}

float world_island_height(float x, float z) { return isl_h(x, z, NULL); }

V3 world_spot(int which) {
    static const V3 spots[SPOT_COUNT] = {{8, 0, 10}, {0, 2.4f, 0}, {0, 0, 18}, {-12, 1, -6}, {2, 2.4f, -2}, {14, 0, 14}};
    return spots[which % SPOT_COUNT];
}

void world_draw_palm(Mtx xf, float sway) { gfx_draw_outlined(s_palm, xf, WHITE, rgb(30, 40, 30)); }
void world_draw_rock(Mtx xf, int variant) { gfx_draw_outlined(s_rock, xf, WHITE, rgb(40, 40, 50)); }
void world_draw_bush(Mtx xf, int variant) { gfx_draw_outlined(s_cloud, xf, rgb(80, 170, 80), rgb(30, 60, 30)); }
void world_draw_cloud(Mtx xf) { gfx_draw_unlit(s_cloud, xf, WHITE); }
void world_draw_flower(Mtx xf, GXColor petals) { gfx_draw(s_cloud, xf, petals); }
void world_draw_crate(Mtx xf) { gfx_draw_outlined(s_rock, xf, rgb(190, 140, 80), rgb(60, 40, 20)); }
void world_draw_buoy(Mtx xf, float bob) { gfx_draw_outlined(s_cloud, xf, rgb(240, 80, 70), rgb(60, 20, 20)); }

void world_orbit_camera(Camera* c, V3 target, float dist, float height, float angle) {
    c->eye = v3(target.x + sinf(angle) * dist, target.y + height, target.z + cosf(angle) * dist);
    c->target = target;
    c->up = v3(0, 1, 0);
    c->fovy = 50; c->znear = 0.2f; c->zfar = 400;
}

static void showcase_draw(void) {
    Camera c;
    world_orbit_camera(&c, v3(0, 1, 0), 30, 12, app_scene_time() * 0.3f);
    gfx_camera(&c);
    world_draw_sky();
    world_draw_island();
    world_draw_sea(0);
    if (test_active() && app_scene_time() > 1.0f) {
        test_shot("world_placeholder");
        test_finish(true, NULL);
    }
}

const Scene scene_world_showcase = {"world_showcase", NULL, NULL, showcase_draw, NULL};
