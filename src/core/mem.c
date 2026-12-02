// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "mem.h"
#include "common.h"
#include "test.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>

static void out_of_memory(size_t size, const char* what) {
    test_log("FATAL: out of memory allocating %u bytes for %s (heap in use %u KB)",
             (unsigned)size, what ? what : "?", (unsigned)(pi_heap_used() / 1024));
    if (test_active()) test_finish_now(false, "out of memory");
    // outside tests: stop on a plain red screen rather than run on with a NULL pointer
    VIDEO_SetBlack(false);
    for (;;) VIDEO_WaitVSync();
}

void* pi_alloc(size_t size, size_t align, const char* what) {
    if (size == 0) size = 1;
    if (align < sizeof(void*)) align = sizeof(void*);
    size_t padded = (size + align - 1) & ~(align - 1);
    void* p = memalign(align, padded);
    if (!p) out_of_memory(size, what);
    memset(p, 0, padded);
    return p;
}

void pi_free(void* p) { free(p); }

size_t pi_heap_used(void) {
    struct mallinfo mi = mallinfo();
    return (size_t)mi.uordblks;
}
