// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "mem.h"
#include "common.h"
#include "test.h"

#include <malloc.h>
#include <reent.h>
#include <stdio.h>
#include <stdlib.h>

// every allocation in the binary (ours, libogc's, newlib's) funnels through newlib's reentrant
// allocator. the linker wraps its entry points (see LDFLAGS) so the counters below are exact. mallinfo can't be used for this: once the heap spills from mem1 into mem2 it reports the
// address gap between the two arenas as allocated
void* __real__malloc_r(struct _reent* r, size_t n);
void* __real__memalign_r(struct _reent* r, size_t align, size_t n);
void  __real__free_r(struct _reent* r, void* p);
extern void __malloc_lock(struct _reent* r);
extern void __malloc_unlock(struct _reent* r);

static size_t s_live, s_peak;
static int s_depth;   // >0 while inside the allocator, whose own internal calls must not count

void* __wrap__malloc_r(struct _reent* r, size_t n) {
    __malloc_lock(r);
    s_depth++;
    void* p = __real__malloc_r(r, n);
    s_depth--;
    if (p && s_depth == 0) {
        s_live += malloc_usable_size(p);
        if (s_live > s_peak) s_peak = s_live;
    }
    __malloc_unlock(r);
    return p;
}

// memalign over-allocates and hands the trimmings back through free; only the final block counts
void* __wrap__memalign_r(struct _reent* r, size_t align, size_t n) {
    __malloc_lock(r);
    s_depth++;
    void* p = __real__memalign_r(r, align, n);
    s_depth--;
    if (p && s_depth == 0) {
        s_live += malloc_usable_size(p);
        if (s_live > s_peak) s_peak = s_live;
    }
    __malloc_unlock(r);
    return p;
}

void __wrap__free_r(struct _reent* r, void* p) {
    if (!p) return;
    __malloc_lock(r);
    if (s_depth == 0) s_live -= malloc_usable_size(p);
    s_depth++;
    __real__free_r(r, p);
    s_depth--;
    __malloc_unlock(r);
}

// built from the two above so a block that grows or moves is always counted exactly
void* __wrap__realloc_r(struct _reent* r, void* p, size_t n) {
    if (!p) return __wrap__malloc_r(r, n);
    if (n == 0) { __wrap__free_r(r, p); return NULL; }
    size_t old = malloc_usable_size(p);
    if (n <= old) return p;
    void* q = __wrap__malloc_r(r, n);
    if (!q) return NULL;
    memcpy(q, p, old);
    __wrap__free_r(r, p);
    return q;
}

static void out_of_memory(size_t size, const char* what) {
    test_log("FATAL: out of memory allocating %u bytes for %s (heap in use %u KB)",
             (unsigned)size, what ? what : "?", (unsigned)(pi_heap_used() / 1024));
    if (test_active()) test_finish_now(false, "out of memory");
    // outside tests: stop on a plain screen rather than run on with a NULL pointer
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

size_t pi_heap_used(void) { return s_live; }
size_t pi_heap_peak(void) { return s_peak; }
