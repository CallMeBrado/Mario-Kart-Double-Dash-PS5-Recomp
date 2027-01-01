/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { MOD_SLOTS=8, MOD_NAME=40, MOD_ENTRIES=182, MOD_BASE=0x58000000 };
typedef struct {
    char name[MOD_NAME];
    int files,enabled;
} ModSlot;
/* The UI never supplies paths. The session reads a snapshot of the enabled
 * slots, so removing a pack cannot invalidate an in-flight DVD transfer. */
void mods_list(const char *dir,ModSlot slots[MOD_SLOTS]);
int mods_change(const char *dir,int slot,int remove_pack);
void mods_discard_partial(const char *dir);
int mods_install(const char *dir,const char *disc,const char *zip,const char *name,
                 int (*cancelled)(void),char message[128]);
unsigned char *mods_disc_table(const char *image);
int mods_mount(const char *dir,const char *disc,int bypass);
void mods_close(void);
/* Only the emulation thread writes the in-memory disc directory. */
void mods_sync(unsigned char *fst);
int mods_read(uint64_t position,void *out,uint32_t length);
int mods_enter_online(const char *dir);
int mods_online_safe(void);
void mods_leave_online(void);
int mods_used(void);
#ifdef __cplusplus
}
#endif
