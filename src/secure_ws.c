/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifdef MKDD_WSS
#ifdef __PROSPERO__
// Expose the SDK's per-call MSG_DONTWAIT flag for the TLS callbacks.
#undef _XOPEN_SOURCE
#endif
#include "secure_ws.h"
#include "race_roots.h"
#include "random_bytes.h"
#include "reports/dns.h"
#include "mbedtls/base64.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/entropy.h"
#include "mbedtls/sha1.h"
#include "mbedtls/ssl.h"
#include "psa/crypto.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

struct RaceWS {
    int fd;
    const _Atomic bool *cancel;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_ssl_config config;
    mbedtls_ssl_context ssl;
    mbedtls_x509_crt roots;
    bool fragmented;
};

static uint64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000+t.tv_nsec/1000000;
}

static bool wait_io(int fd,short event,uint64_t end,const _Atomic bool *cancel) {
    while (!*cancel) {
        uint64_t now=now_ms();
        if (now>=end) break;
        struct pollfd p={fd,event,0};
        int rc=poll(&p,1,end-now>50 ? 50 : (int)(end-now));
        if (rc>0) return (p.revents&event)!=0;
        if (rc<0 && errno!=EINTR) break;
    }
    return false;
}

bool race_resolve(const char *host,struct in_addr *ip,const _Atomic bool *cancel) {
#ifdef MKDD_LOOPBACK_TEST
    (void)host;
    (void)cancel;
    return inet_pton(AF_INET,"127.0.0.1",ip)==1;
#else
    if (inet_pton(AF_INET,host,ip)==1) return ip->s_addr!=0;
    // The console runtime lacks getaddrinfo. Use the same bounded A-record
    // lookup as reports. TLS still verifies the configured DNS name.
    uint16_t id;
    uint8_t query[512],answer[512];
    if (!random_bytes(&id,sizeof id)) return false;
    size_t n=report_dns_query(query,host,id);
    if (!n) return false;
    const char *resolvers[]={"1.1.1.1","1.0.0.1"};
    for (unsigned i=0;i<2 && !*cancel;i++) {
        struct sockaddr_in dns={.sin_family=AF_INET,.sin_port=htons(53)};
        inet_pton(AF_INET,resolvers[i],&dns.sin_addr);
        int fd=socket(AF_INET,SOCK_DGRAM,0);
        if (fd<0) return false;
        ip->s_addr=0;
        if (!connect(fd,(struct sockaddr *)&dns,sizeof dns) &&
            send(fd,query,n,MSG_NOSIGNAL)==(ssize_t)n && wait_io(fd,POLLIN,now_ms()+1600,cancel)) {
            ssize_t got=recv(fd,answer,sizeof answer,MSG_DONTWAIT);
            if (got>0) ip->s_addr=report_dns_answer(query,n,answer,got);
        }
        close(fd);
        if (ip->s_addr) return true;
    }
    return false;
#endif
}

static int tls_send(void *ctx,const unsigned char *src,size_t n) {
    ssize_t r=send(((RaceWS*)ctx)->fd,src,n,MSG_NOSIGNAL|MSG_DONTWAIT);
    if (r>=0) return (int)r;
    return errno==EAGAIN || errno==EINTR ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int tls_recv(void *ctx,unsigned char *dst,size_t n) {
    ssize_t r=recv(((RaceWS*)ctx)->fd,dst,n,MSG_DONTWAIT);
    if (r>=0) return (int)r;
    return errno==EAGAIN || errno==EINTR ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static bool retry(RaceWS *w,int rc,uint64_t end) {
    if (rc!=MBEDTLS_ERR_SSL_WANT_READ && rc!=MBEDTLS_ERR_SSL_WANT_WRITE) return false;
    return wait_io(w->fd,rc==MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT,end,w->cancel);
}

static bool transfer(RaceWS *w,bool write,void *buffer,size_t n,uint64_t end) {
    unsigned char *p=buffer;
    while (n) {
        if (*w->cancel || now_ms()>=end) return false;
        int r=write ? mbedtls_ssl_write(&w->ssl,p,n) : mbedtls_ssl_read(&w->ssl,p,n);
        if (r>0) { p+=r; n-=(size_t)r; }
        else if (!retry(w,r,end)) return false;
    }
    return true;
}

static bool contains_token(const char *p,const char *token) {
    size_t len=strlen(token);
    while (*p) {
        p+=strspn(p," \t,");
        size_t n=strcspn(p," \t,");
        if (n==len && !strncasecmp(p,token,len)) return true;
        p+=n;
    }
    return false;
}

static bool upgrade(RaceWS *w,const char *host,unsigned port,uint64_t end) {
    // RFC 6455 challenge and response. No extensions or subprotocols.
    unsigned char nonce[16],key[64],digest[20],accept[40];
    size_t len;
    if (mbedtls_ctr_drbg_random(&w->random,nonce,sizeof nonce) ||
        mbedtls_base64_encode(key,sizeof key,&len,nonce,sizeof nonce) || len!=24) return false;
    char request[512],reply[4096];
    int n=snprintf(request,sizeof request,
        "GET /race HTTP/1.1\r\nHost: %s:%u\r\nConnection: Upgrade\r\n"
        "Upgrade: websocket\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Key: %s\r\n\r\n",
        host,port,key);
    if (n<0 || (size_t)n>=sizeof request || !transfer(w,true,request,(size_t)n,end)) return false;
    memcpy(key+24,"258EAFA5-E914-47DA-95CA-C5AB0DC85B11",36);
    if (mbedtls_sha1(key,60,digest) ||
        mbedtls_base64_encode(accept,sizeof accept,&len,digest,sizeof digest)) return false;
    size_t pos=0;
    do {
        if (pos+1>=sizeof reply || !transfer(w,false,reply+pos,1,end) || !reply[pos]) return false;
        pos++;
    } while (pos<4 || memcmp(reply+pos-4,"\r\n\r\n",4));
    reply[pos]=0;
    if (strncmp(reply,"HTTP/1.1 101 ",13)) return false;
    bool switched=false,connection=false,verified=false;
    char *header=strstr(reply,"\r\n")+2;
    while (*header!='\r') {
        char *next=strstr(header,"\r\n");
        if (!next) return false;
        *next=0;
        char *value=strchr(header,':');
        if (!value) return false;
        *value++=0;
        value+=strspn(value," \t");
        if (!strcasecmp(header,"Upgrade")) switched=contains_token(value,"websocket");
        if (!strcasecmp(header,"Connection")) connection=contains_token(value,"upgrade");
        if (!strcasecmp(header,"Sec-WebSocket-Accept")) {
            if (verified || strcmp(value,(const char*)accept)) return false;
            verified=true;
        }
        if (!strcasecmp(header,"Sec-WebSocket-Extensions") ||
            !strcasecmp(header,"Sec-WebSocket-Protocol")) return false;
        header=next+2;
    }
    return switched && connection && verified;
}

void ws_free(RaceWS *w) {
    if (!w) return;
    mbedtls_ssl_free(&w->ssl);
    mbedtls_ssl_config_free(&w->config);
    mbedtls_x509_crt_free(&w->roots);
    mbedtls_ctr_drbg_free(&w->random);
    mbedtls_entropy_free(&w->entropy);
    free(w);
}

RaceWS *ws_open(int fd,const char *host,unsigned port,const _Atomic bool *cancel,const char **error) {
    *error="Could not initialize secure matchmaking.";
    RaceWS *w=calloc(1,sizeof *w);
    if (!w) return NULL;
    w->fd=fd;
    w->cancel=cancel;
    mbedtls_entropy_init(&w->entropy);
    mbedtls_ctr_drbg_init(&w->random);
    mbedtls_ssl_config_init(&w->config);
    mbedtls_ssl_init(&w->ssl);
    mbedtls_x509_crt_init(&w->roots);
    if (psa_crypto_init()!=PSA_SUCCESS ||
        mbedtls_ctr_drbg_seed(&w->random,mbedtls_entropy_func,&w->entropy,NULL,0) ||
        mbedtls_x509_crt_parse(&w->roots,race_roots,sizeof race_roots)<0 ||
        mbedtls_ssl_config_defaults(&w->config,MBEDTLS_SSL_IS_CLIENT,
            MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT)) goto bad;
    mbedtls_ssl_conf_rng(&w->config,mbedtls_ctr_drbg_random,&w->random);
    mbedtls_ssl_conf_ca_chain(&w->config,&w->roots,NULL);
    mbedtls_ssl_conf_authmode(&w->config,MBEDTLS_SSL_VERIFY_REQUIRED);
    if (mbedtls_ssl_setup(&w->ssl,&w->config) || mbedtls_ssl_set_hostname(&w->ssl,host)) goto bad;
    mbedtls_ssl_set_bio(&w->ssl,w,tls_send,tls_recv,NULL);
    *error="Could not verify the race server. Check your clock and connection.";
    uint64_t end=now_ms()+7500;
    int rc;
    while ((rc=mbedtls_ssl_handshake(&w->ssl))!=0)
        if (!retry(w,rc,end)) goto bad;
    if (mbedtls_ssl_get_verify_result(&w->ssl)!=0) goto bad;
    *error="The race server did not accept the WebSocket connection.";
    if (!upgrade(w,host,port,now_ms()+5000)) goto bad;
    return w;
bad:
    ws_free(w);
    return NULL;
}

bool ws_pending(RaceWS *w) {
    return mbedtls_ssl_check_pending(&w->ssl)!=0;
}

static bool send_frame(RaceWS *w,unsigned opcode,const unsigned char *data,size_t n) {
    unsigned char frame[1032];
    if (n>1024) return false;
    frame[0]=0x80|opcode;
    frame[1]=0x80|(n<126 ? n : 126);
    size_t i=2;
    if (n>=126) { frame[i++]=n>>8; frame[i++]=(unsigned char)n; }
    if (mbedtls_ctr_drbg_random(&w->random,frame+i,4)) return false;
    for (size_t j=0;j<n;j++) frame[i+4+j]=data[j]^frame[i+(j&3)];
    return transfer(w,true,frame,i+4+n,now_ms()+2000);
}

bool ws_send(RaceWS *w,const char *data,size_t n) {
    return send_frame(w,2,(const unsigned char*)data,n);
}

int ws_read(RaceWS *w,char *data,size_t size) {
    unsigned char header[2],ext[2];
    uint64_t end=now_ms()+2500;
    if (!transfer(w,false,header,2,end) || (header[0]&0x70) || (header[1]&0x80)) return -1;
    bool final=header[0]&0x80;
    unsigned op=header[0]&15,n=header[1];
    if (op>=8 && (!final || n>125)) return -1;
    if (n==127) return -1;
    if (n==126) {
        if (!transfer(w,false,ext,2,end)) return -1;
        n=ext[0]*256u+ext[1];
        if (n<126) return -1;
    }
    if (n>size || !transfer(w,false,data,n,end)) return -1;
    if (op==9) return send_frame(w,10,(const unsigned char*)data,n) ? 0 : -1;
    if (op==10) return 0;
    if (op>2 || ((op==0)!=w->fragmented)) return -1;
    w->fragmented=!final;
    return (int)n;
}
#endif
