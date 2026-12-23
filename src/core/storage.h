// SPDX-License-Identifier: LicenseRef-PebbleIsle-1.0
// Copyright (c) 2026 Sunny Patel. All rights reserved.
#ifndef PI_STORAGE_H
#define PI_STORAGE_H

#include <stdbool.h>

// persistent storage (saves, settings) under sd:/pebble/, or usb:/pebble/ without an sd card.
// writes are copied and reach the card in the background, so they never cost a frame
#define STORAGE_MAX 4096              // largest file that can be written
#define STORAGE_OWNER "save.dat"      // the file that tells whose card this is
bool storage_open(void);              // looks for a card, then a drive; false without either
bool storage_available(void);         // false without a card, and once a write did not reach it
bool storage_retry(void);             // one more look for a card or drive that was not ready at launch
bool storage_mounted(void);           // there is a card, whatever became of the last write
bool storage_busy(void);              // a write is still on its way
int  storage_read(const char* name, void* buf, int max);   // bytes read; waits for pending writes
int  storage_read_given(const char* name, void* buf, int max);   // a file the player put there, never one of ours
bool storage_write(const char* name, const void* buf, int len);   // false: nothing to write to
void storage_remove(const char* name);
bool storage_keep(const char* name, const char* as);   // renames it out of the way of later writes; false: no such file
// replaces `name` only once the new data is fully on the card; the previous file becomes `backup`
bool storage_write_safe(const char* name, const char* backup, const void* buf, int len);
bool storage_flush(void);             // waits for pending writes; false if the card stopped answering
void storage_close(void);             // flush, then let go of the card: before leaving the program

#endif
