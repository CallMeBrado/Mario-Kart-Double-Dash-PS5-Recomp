/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#ifdef MKDD_WSS
#include <netinet/in.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct RaceWS RaceWS;
bool race_resolve(const char *host,struct in_addr *ip,const _Atomic bool *cancel);
RaceWS *ws_open(int fd,const char *host,unsigned port,const _Atomic bool *cancel,const char **error);
void ws_free(RaceWS *ws);
bool ws_pending(RaceWS *ws);
bool ws_send(RaceWS *ws,const char *data,size_t size);
/* One data frame or control message. Zero indicates a handled control message. */
int ws_read(RaceWS *ws,char *data,size_t size);
#endif
