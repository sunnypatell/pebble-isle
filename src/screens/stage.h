// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STAGE_H
#define PI_STAGE_H

#include "flow.h"

// a round stage on the beach, the camera looking out to sea from the land side.
// side axis = screen right, fwd = toward the camera
#define STAGE_FLOOR 0.18f

void  stage_prebuild(void);              // build meshes ahead of the first podium
V3    stage_side(void);
V3    stage_point(float side, float up, float fwd);
float stage_yaw_to_camera(V3 pos);
void  stage_audience(bool on);           // onlookers behind the deck; world_life_react moves them. off on leave
void  stage_camera(Camera* c, V3 target, float dist, float height, float yaw_off, float fov);
// one soft sun shadow for all that stands on the deck: before the scene's camera, draw the blocks,
// the trophy and a figure per peb between these; stage_draw_world lays it down
void  stage_shadow_begin(float side, float radius);
void  stage_draw_figure(V3 pos);
void  stage_shadow_end(void);
void  stage_draw_world(void);                 // sky, island, platform (call world_draw_sea after opaque)
void  stage_draw_block(float side, float height, int place);
// the cup on a column of its own, name engraved on its plaque (NULL = blank)
void  stage_draw_trophy(float side, float fwd, float height, float scale, float yaw, const char* name);

#endif
