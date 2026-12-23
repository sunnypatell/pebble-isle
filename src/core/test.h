// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_TEST_H
#define PI_TEST_H

#include <stdbool.h>

// autotest: when sd:/pebble/autotest.txt exists the game plays itself from the
// key=value script in it, saves screenshots + a log to sd:/pebble/test/ and powers
// off. it loads and saves in that folder too, so the player's own progress is safe from it.
// tools/dtest.py drives this inside dolphin.
//
// common keys: mode=flow|game|menu|studio|world|gallery  game=<id>  seed=<n>
//              max_frames=<n>  shot_every=<frames>  players=<n>  humans=<n>
//              shots=0: no screenshots, each one holds the game for two frames (recordings)

void test_init(void);                 // opens the storage and looks for a script; call once at boot
bool test_active(void);
const char* test_get(const char* key, const char* def);
int  test_get_int(const char* key, int def);
void test_set(const char* key, const char* val);   // a script changes a key on its way
// the i-th entry of a list such as names=Ana|Mr_X, underscores read as spaces. false, and out as it was, when there is none
bool test_item(const char* key, int i, char* out, int n);

void test_log(const char* fmt, ...) __attribute__((format(printf, 1, 2)));
void test_shot(const char* name);     // captures the frame currently being drawn
void test_shot_flow(const char* name); // the menu flow's own shots, never capped per match
void test_mute_shots(bool on);         // drop shot requests (a leak check's replay of the same match)
void test_expect(bool cond, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
void test_finish(bool pass, const char* reason);  // at the end of this frame: summary, power off
void test_finish_now(bool pass, const char* reason);  // immediately (outside the frame loop)

// determinism: fold game state (positions, scores, rng) into a running digest that is logged at
// finish. tools/dtest.py --repeat 2 plays a scenario twice and requires identical digests, which
// catches uninitialised memory and anything that depends on timing instead of the fixed step
void test_digest(const void* data, unsigned bytes);
void test_digest_f32(float v);
void test_digest_u32(unsigned v);

// loading frames (scene enter, boot stages) are excluded from the cpu budget: on hardware a
// fade covers them, while every gameplay frame stays budgeted
void test_exempt_frame(void);

// engine hooks
void test_unsafe_text(const char* text, float x, float y, float w);   // draw2d: text outside the title-safe area
void test_frame_begin(void);
void test_capture_efb(void);          // called by gfx_frame_end before the display copy
void test_frame_end(void);

#endif
