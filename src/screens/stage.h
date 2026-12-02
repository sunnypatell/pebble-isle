// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STAGE_H
#define PI_STAGE_H

#include "flow.h"

// a round stage on the beach, the camera looking out to sea from the land side.
// side axis = screen right, fwd = toward the camera
void  stage_prebuild(void);              // build meshes ahead of the first podium
V3    stage_origin(void);
V3    stage_fwd(void);
V3    stage_side(void);
float stage_floor(void);
V3    stage_point(float side, float up, float fwd);
float stage_yaw_to_camera(V3 pos);
void  stage_camera(Camera* c, V3 target, float dist, float height, float yaw_off, float fov);
void  stage_draw_world(void);                 // sky, island, platform (call world_draw_sea after opaque)
void  stage_draw_block(float side, float height, int place);
void  stage_draw_trophy(V3 pos, float scale, float yaw);
GXColor stage_place_color(int place);

#endif
