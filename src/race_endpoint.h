/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "net_client.h"
#include "reports/wire.h"
#include <arpa/inet.h>
#include <sys/socket.h>

#define RACE_DEFAULT "wss://kart.callmebrado.xyz/race"

/* Keep the old IPv4 and port syntax for direct LAN play. Only WSS may
 * carry a remote hostname. A TLS failure never falls back to plaintext. */
static inline bool race_endpoint(NetProfile *p,const char *line,size_t n)
{
    _Static_assert(RACER_NAME_MAX==16,"Update the alias format width");
    if (!n || n>=192 || memchr(line,0,n)) return false;
    char text[192],extra;
    memcpy(text,line,n);
    text[n]=0;
    p->name[0]=0;
    if (!strncmp(text,"wss://",6)) {
        char *path=strchr(text+6,'/');
        if (!path || strncmp(path,"/race",5)) return false;
        if (path[5] && !strchr(" \t\r\n",path[5])) return false;
        if (sscanf(path+5," %16s %c",p->name,&extra)>1) return false;
        ReportEndpoint dest;
        if (!report_endpoint(&dest,text+6,(size_t)(path-text-6))) return false;
        strcpy(p->host,dest.host);
        p->port=memchr(text+6,':',(size_t)(path-text-6)) ? dest.port : 443;
        p->secure=1;
    } else {
        struct in_addr ip;
        int fields=sscanf(text,"%15[0-9.] %5u %16s %c",p->host,&p->port,p->name,&extra);
        if (fields<2 || fields>3 || !p->port || p->port>65535 ||
            inet_pton(AF_INET,p->host,&ip)!=1 || !ip.s_addr) return false;
        p->secure=0;
    }
    return !p->name[0] || net_valid_name(p->name);
}
