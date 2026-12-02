// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_BOOT_H
#define PI_BOOT_H

#include "app.h"

// shows the animated boot splash while effects, characters, the island and the save load in
// stages, then goes to `next`. never returns (runs the app loop)
void boot_start(const Scene* next);

#endif
