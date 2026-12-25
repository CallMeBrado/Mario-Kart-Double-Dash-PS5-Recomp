/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "online.h"
typedef struct {
    char key[33], name[13], host[128];
    unsigned port, secure;
    RaceTeam team;
} NetProfile;
int net_open(const NetProfile *profile, unsigned size);
void net_close(void);
void net_poll(OnlineView *view);
void net_vote(unsigned track);
int net_at_menu(void);
int net_valid_name(const char *s);
