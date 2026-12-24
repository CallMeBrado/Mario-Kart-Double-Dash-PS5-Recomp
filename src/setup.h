/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdint.h>

enum { SETUP_MAX_ISO = 1459978240 };

typedef struct {
    char host[64];             /* IPv4 only, empty when offline */
    char key[8];               /* six decimal digits */
    unsigned port;
    uint64_t received, total;
    char message[128];
    int complete;              /* data_dir/game.iso is ready to boot */
    int failed;                /* server unavailable, not a rejected file */
} SetupStatus;

int setup_valid_disc(const char *file);
/* One setup session, controlled from the main thread. Returns 1 on success.
 * Poll for status or the reason for a startup failure. Stop before boot. */
int setup_start(const char *data_dir);
void setup_poll(SetupStatus *out);
void setup_stop(void);
void setup_draw(uint32_t *dst, int stride, const SetupStatus *status);
