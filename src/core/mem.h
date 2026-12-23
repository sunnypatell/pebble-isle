// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_MEM_H
#define PI_MEM_H

#include <stddef.h>

// checked allocation: never returns NULL. on exhaustion it logs what failed and stops cleanly
// (fails the autotest, or goes back to the loader) instead of corrupting memory later.
// align must be a power of two; 32 is what gx wants for anything the gpu reads.
void* pi_alloc(size_t size, size_t align, const char* what);   // zero-filled
void  pi_free(void* p);

// exact bytes currently allocated by anything in the binary (pi_alloc, malloc, libogc), and the
// high-water mark since boot. leak checks and the memory budget read these
size_t pi_heap_used(void);
size_t pi_heap_peak(void);

#endif
