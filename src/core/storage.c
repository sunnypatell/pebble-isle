// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#include "storage.h"
#include "common.h"
#include "test.h"

#include <dvm.h>
#include <errno.h>
#include <stdio.h>
#include <sys/stat.h>
#include <unistd.h>
#include <ogc/usbstorage.h>
#include <sdcard/wiisd_io.h>

static char s_root[16] = "sd:/pebble";
static bool s_mounted;
static volatile bool s_saving_ok;        // the last write is really on the card
static volatile bool s_write_err;
static volatile bool s_unsure;           // something may be there but did not read: look again before writing over it
static volatile bool s_foreign;          // somebody else's card went in: its files are not ours to touch
static DISC_INTERFACE s_slot;
static FN_MEDIUM_WRITESECTORS s_usb_raw;

// the fat library reports success even when its cache never reached the card, so writes are watched
static bool sd_write(sec_t at, sec_t n, const void* buf) {
    bool ok = __io_wiisd.writeSectors(at, n, buf);
    if (!ok) s_write_err = true;
    return ok;
}

static bool usb_write(sec_t at, sec_t n, const void* buf) {
    bool ok = s_usb_raw(at, n, buf);
    if (!ok) s_write_err = true;
    return ok;
}

#define VOLUMES 4

static void volume_name(char out[8], const char* base, int i) {
    if (i) snprintf(out, 8, "%s%d:", base, i + 1);
    else snprintf(out, 8, "%s:", base);
}

// the fat32 partition is not always the first one, and the others carry their number in the name
static bool use_volume(const char* base) {
    for (int i = 0; i < VOLUMES; i++) {
        char v[8];
        volume_name(v, base, i);
        if (FindDevice(v) < 0) continue;
        snprintf(s_root, sizeof s_root, "%s/pebble", v);
        return true;
    }
    return false;
}

static bool mount_sd(void) {
    s_slot = __io_wiisd;
    s_slot.writeSectors = sd_write;
    return dvmProbeMountDiscIface("sd", &s_slot, 4, 64) && use_volume("sd");
}

static bool mount_usb(void) {
    // hooked in place: the library recognises a drive's sector size by this interface's address
    if (!s_usb_raw) { s_usb_raw = __io_usbstorage.writeSectors; __io_usbstorage.writeSectors = usb_write; }
    return dvmProbeMountDiscIface("usb", &__io_usbstorage, 4, 64) && use_volume("usb");
}

static bool on_usb(void) { return s_root[0] == 'u'; }

static void unmount(void) {
    for (int i = 0; i < VOLUMES; i++) {
        char v[8];
        volume_name(v, on_usb() ? "usb" : "sd", i);
        dvmUnmountVolume(v);
    }
    if (on_usb()) __io_usbstorage.shutdown();
    else __io_wiisd.shutdown();
}

bool storage_open(void) {
    // the wii mini has no sd slot, and some players keep homebrew on a usb drive
    s_mounted = mount_sd() || mount_usb();
    if (!s_mounted) return false;
    mkdir(s_root, 0777);
    s_saving_ok = !s_write_err;
    return true;
}

bool storage_retry(void) { return !s_mounted && storage_open(); }

// a scripted run keeps its files in test/, next to its log, and never touches the player's own
static void storage_path(char* out, int size, const char* name) {
    snprintf(out, size, "%s/%s%.60s", s_root, test_active() ? "test/" : "", name);
}

static int read_file(const char* path, void* buf, int max) {
    FILE* f = fopen(path, "rb");
    if (!f) return 0;
    int n = fread(buf, 1, max, f);
    fclose(f);
    return n;
}

static bool write_file(const char* path, const void* buf, int len) {
    FILE* f = fopen(path, "wb");
    if (!f) return false;
    bool ok = fwrite(buf, 1, len, f) == (size_t)len;
    ok = fflush(f) == 0 && ok;
    ok = fsync(fileno(f)) == 0 && ok;
    // a full card can report its error only when the file is closed
    return fclose(f) == 0 && ok && !s_write_err;
}

typedef struct {
    char name[32], backup[32];
    int  len;
    u32  known;                          // hash of what the card holds under this name
    int  span;                           // how many bytes that hash covers at most
    u32  tried;                          // hash of the last write, which may have landed although it failed
    bool pending;
    u8   data[STORAGE_MAX];
} Job;

static Job s_job[4], s_out;
static volatile u32 s_put, s_done;       // jobs handed over / finished; each has one writer
static mutex_t s_job_lock = LWP_MUTEX_NULL;
static sem_t s_job_wake = LWP_SEM_NULL;
static u8 s_writer_stack[16 * 1024] ATTRIBUTE_ALIGN(32);

static Job* job_find(const char* name) {
    for (int i = 0; i < ARRAY_LEN(s_job); i++)
        if (!strcmp(s_job[i].name, name)) return &s_job[i];
    return NULL;
}

static u32 hash_of(const void* data, int n) {
    const u8* p = data;
    u32 h = 2166136261u;
    for (int i = 0; i < n; i++) h = (h ^ p[i]) * 16777619u;
    return h;
}

// the library can neither clear a read-only mark nor remove such a file, only rename it
static void discard(const char* path) {
    struct stat st;
    char aside[112];
    if (remove(path) == 0 || stat(path, &st) != 0) return;
    for (int i = 1; i < 10; i++) {
        snprintf(aside, sizeof aside, "%s.%d", path, i);
        if (rename(path, aside) == 0) return;
    }
}

// whenever power is lost, either the file or its backup is whole
static bool replace_file(const Job* j) {
    char path[96], bak[96], tmp[104];
    struct stat st;
    storage_path(path, sizeof path, j->name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    s_write_err = false;
    if (!write_file(tmp, j->data, j->len)) { remove(tmp); return false; }
    // without a current file the backup is the only good copy
    if (stat(path, &st) == 0) {
        if (j->backup[0]) {
            storage_path(bak, sizeof bak, j->backup);
            discard(bak);
            rename(path, bak);
        } else {
            discard(path);
        }
    }
    return rename(tmp, path) == 0 && !s_write_err;
}

// what lies under this name is what this session read or wrote there
static bool still_ours(const Job* job, u32 also) {
    static u8 there[STORAGE_MAX];
    char path[96];
    storage_path(path, sizeof path, job->name);
    int n = read_file(path, there, job->span ? job->span : STORAGE_MAX);
    u32 h = hash_of(there, n);
    return n <= 0 || h == job->known || h == job->tried || h == also;
}

static bool deliver(Job* job, const Job* j) {
    u32 fresh = hash_of(j->data, j->len);
    if (s_saving_ok && !s_unsure) {
        job->tried = fresh;
        if (replace_file(j)) return true;
    }
    if (test_active()) return false;     // the test log is open on this volume
    // a card that was pulled and put back stays silent until it is started again
    unmount();
    if (!(on_usb() ? mount_usb() : mount_sd())) return false;
    mkdir(s_root, 0777);
    // a different card has someone else's progress on it: leave that alone
    const Job* owner = job_find(STORAGE_OWNER);
    s_foreign = owner && !still_ours(owner, owner == job ? fresh : owner->known);
    if (s_foreign || (job != owner && !still_ours(job, fresh))) return false;
    s_unsure = false;
    job->tried = fresh;
    return replace_file(j);
}

static void* writer_thread(void* arg) {
    for (;;) {
        LWP_SemWait(s_job_wake);
        for (int i = 0; i < ARRAY_LEN(s_job); i++) {
            LWP_MutexLock(s_job_lock);
            bool go = s_job[i].pending;
            if (go) { s_out = s_job[i]; s_job[i].pending = false; }
            LWP_MutexUnlock(s_job_lock);
            if (!go) continue;
            bool ok = deliver(&s_job[i], &s_out);
            if (ok) { s_job[i].known = hash_of(s_out.data, s_out.len); s_job[i].span = s_out.len; }
            s_saving_ok = ok;
            s_done++;
        }
    }
    return NULL;
}

static bool writer_start(void) {
    static bool up;
    static lwp_t thread;
    if (up) return true;
    // below the game loop, so it only runs while a frame waits. bit 7: see audio.c
    up = LWP_MutexInit(&s_job_lock, false) == 0 && LWP_SemInit(&s_job_wake, 0, 1024) == 0 &&
         LWP_CreateThread(&thread, writer_thread, NULL, s_writer_stack, sizeof s_writer_stack, 0x80 | 32) == 0;
    return up;
}

static Job* job_for(const char* name) {
    Job* j = job_find(name);
    if (j) return j;
    for (int i = 0; i < ARRAY_LEN(s_job); i++)
        if (!s_job[i].name[0]) { snprintf(s_job[i].name, sizeof s_job[i].name, "%s", name); return &s_job[i]; }
    return NULL;
}

bool storage_available(void) { return s_mounted && s_saving_ok; }
bool storage_mounted(void) { return s_mounted; }
bool storage_busy(void) { return s_put != s_done; }

bool storage_flush(void) {
    // bounded: a dying card can hold one command for seconds, and a sleeping drive takes its time to wake
    int limit = on_usb() ? 20000 : 6000;
    for (int i = 0; s_put != s_done && i < limit; i++) usleep(1000);
    return s_put == s_done;
}

// power lost between the two renames of replace_file: the new file is whole, under its temporary name
static void finish_swap(const char* name) {
    char path[96], tmp[104];
    struct stat st;
    storage_path(path, sizeof path, name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    if (stat(path, &st) != 0 && stat(tmp, &st) == 0 && st.st_size > 0) rename(tmp, path);
}

int storage_read(const char* name, void* buf, int max) {
    if (!s_mounted || !storage_flush() || s_foreign) return 0;
    finish_swap(name);
    char path[96];
    storage_path(path, sizeof path, name);
    int n = read_file(path, buf, max);
    struct stat st;
    if (n == 0 && (stat(path, &st) == 0 ? st.st_size > 0 : errno != ENOENT)) s_unsure = true;
    Job* j = max <= STORAGE_MAX ? job_for(name) : NULL;
    if (j) { j->known = hash_of(buf, n); j->span = max; }
    return n;
}

int storage_read_given(const char* name, void* buf, int max) {
    if (!s_mounted || !storage_flush()) return 0;
    char path[96];
    snprintf(path, sizeof path, "%s/%.60s", s_root, name);
    return read_file(path, buf, max);
}

bool storage_write_safe(const char* name, const char* backup, const void* buf, int len) {
    Job* j = s_mounted && len <= STORAGE_MAX && writer_start() ? job_for(name) : NULL;
    if (!j) return false;
    LWP_MutexLock(s_job_lock);
    snprintf(j->backup, sizeof j->backup, "%s", backup ? backup : "");
    memcpy(j->data, buf, len);
    j->len = len;
    if (!j->pending) { j->pending = true; s_put++; }
    LWP_MutexUnlock(s_job_lock);
    LWP_SemPost(s_job_wake);
    return true;
}

bool storage_write(const char* name, const void* buf, int len) { return storage_write_safe(name, NULL, buf, len); }

void storage_remove(const char* name) {
    if (!s_mounted || !storage_flush() || s_foreign) return;
    char path[96], tmp[104];
    storage_path(path, sizeof path, name);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    discard(path);
    discard(tmp);
}

bool storage_keep(const char* name, const char* as) {
    if (!s_mounted || !storage_flush() || s_foreign) return false;
    char path[96], to[96];
    struct stat st;
    storage_path(path, sizeof path, name);
    storage_path(to, sizeof to, as);
    if (stat(path, &st) != 0) return false;
    discard(to);
    return rename(path, to) == 0;
}

void storage_close(void) {
    if (!s_mounted || !storage_flush()) return;
    s_mounted = false;
    unmount();
}
