// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STUDIO_ROSTER_H
#define PI_STUDIO_ROSTER_H

#include "../core/app.h"

// opens peb studio on its roster view (pick, edit, delete, create, import from wii).
// "Done" goes to return_to (the title when NULL)
void studio_open_roster(const Scene* return_to);

#endif
