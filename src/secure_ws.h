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
/* Anonymous population query. No profile data or room code. */
bool https_population(const char *host,unsigned port,char *reply,size_t capacity,const _Atomic bool *cancel);
/* A single verified HTTPS request, with no redirects or retries. Returns
 * the status and a NUL-terminated response body. Transport errors, invalid
 * framing and bodies too large for reply return zero with an empty reply. */
int https_post(const char *host,unsigned port,const char *path,const char *content_type,
               const void *data,size_t length,char *reply,size_t capacity,const _Atomic bool *cancel);
/* The same, leaving the connection open for the next call. Only for requests
 * that are safe to send twice: if an idle connection turns out to be dead, the
 * request is sent once more on a new one. Call both from one thread only. */
int https_post_keep(const char *host,unsigned port,const char *path,const char *content_type,
                    const void *data,size_t length,char *reply,size_t capacity,const _Atomic bool *cancel);
void https_close(void);
#endif
