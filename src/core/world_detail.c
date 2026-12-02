// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "world.h"

static int s_detail;

void world_set_detail(int level) { s_detail = clampi(level, 0, 2); }
int  world_detail(void) { return s_detail; }
