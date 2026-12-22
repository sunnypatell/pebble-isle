// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STUDIO_H
#define PI_STUDIO_H

#include "../core/app.h"

// opens peb studio (the character creator) on roster slot `index` (-1 = new peb).
// edits are saved to g_save.roster; when the player leaves it calls app_goto(return_to).
void studio_open(int index, const Scene* return_to);
// opens it on the roster: pick, edit, delete, create, start from the sample cast, import from the wii
void studio_open_roster(const Scene* return_to);
extern const Scene scene_studio;

#endif
