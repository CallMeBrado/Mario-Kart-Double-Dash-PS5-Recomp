/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

enum { SETUP_MAX_ISO = 1459978240, SETUP_DISC=0, SETUP_TEXTURES=1, SETUP_MOD=2 };

typedef struct {
    char host[64];             /* IPv4 only, empty when offline */
    char key[8];               /* six decimal digits */
    unsigned port;
    uint64_t received, total;
    char message[128];
    int complete;              /* disc ready, or pack installed in pack-only mode */
    int failed;                /* server unavailable, not a rejected file */
    int pack_only;             /* SETUP_DISC, SETUP_TEXTURES or SETUP_MOD */
} SetupStatus;

int setup_valid_disc(const char *file);
#ifdef MKDD_WSS
#include <stdatomic.h>
#include <stdbool.h>
int online_manifest(const char *file,char digest[65],const _Atomic bool *cancel);
#endif
/* Reclaim an upload cut off by closing the game. Call before any session. */
void setup_discard_partial(const char *data_dir);
/* One setup session, controlled from the main thread. Returns 1 on success.
 * Poll for status or the reason for a startup failure. Stop before boot. */
int setup_start(const char *data_dir);
int setup_start_pack(const char *data_dir);
int setup_start_mod(const char *data_dir,const char *disc);
void setup_poll(SetupStatus *out);
void setup_stop(void);
void setup_draw(uint32_t *dst, int stride, const SetupStatus *status,int style);
/* The first-start question, in the same style. */
void resolution_draw(uint32_t *dst, int stride, int selected,int style);
