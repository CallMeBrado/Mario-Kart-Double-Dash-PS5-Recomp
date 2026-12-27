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
#include <netinet/tcp.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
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

static pthread_once_t psa_once=PTHREAD_ONCE_INIT;
static bool psa_ready;

static void init_psa(void) {
    psa_ready=psa_crypto_init()==PSA_SUCCESS;
}

static RaceWS *tls_open(int fd,const char *host,const _Atomic bool *cancel,const char **error) {
    *error="Could not initialize secure matchmaking.";
    if (*cancel || pthread_once(&psa_once,init_psa) || !psa_ready) return NULL;
    RaceWS *w=calloc(1,sizeof *w);
    if (!w) return NULL;
    w->fd=fd;
    w->cancel=cancel;
    mbedtls_entropy_init(&w->entropy);
    mbedtls_ctr_drbg_init(&w->random);
    mbedtls_ssl_config_init(&w->config);
    mbedtls_ssl_init(&w->ssl);
    mbedtls_x509_crt_init(&w->roots);
    if (mbedtls_ctr_drbg_seed(&w->random,mbedtls_entropy_func,&w->entropy,NULL,0) ||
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
    return w;
bad:
    ws_free(w);
    return NULL;
}

RaceWS *ws_open(int fd,const char *host,unsigned port,const _Atomic bool *cancel,const char **error) {
    RaceWS *w=tls_open(fd,host,cancel,error);
    if (!w) return NULL;
    if (upgrade(w,host,port,now_ms()+5000)) return w;
    *error="The race server did not accept the WebSocket connection.";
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

static int http_connect(const char *host,unsigned port,const _Atomic bool *cancel) {
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(port)};
    if (!race_resolve(host,&addr.sin_addr,cancel) || *cancel) return -1;
    int fd=-1;
#ifdef SOCK_NONBLOCK
    fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);
#endif
    if (fd<0) {
        fd=socket(AF_INET,SOCK_STREAM,0);
        if (fd<0) return -1;
        struct timeval timeout={.tv_sec=3};
        if (setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&timeout,sizeof timeout)) goto bad;
    }
    if (connect(fd,(struct sockaddr *)&addr,sizeof addr)) {
        int err=0;
        socklen_t len=sizeof err;
        if (errno!=EINPROGRESS || !wait_io(fd,POLLOUT,now_ms()+3500,cancel) ||
            getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len) || err) goto bad;
    }
    return fd;
bad:
    close(fd);
    return -1;
}

// Bound both individual lines and the aggregate header/chunk overhead.
// Read exactly to CRLF so a header and its body may share a TLS record.
static bool http_line(RaceWS *w,char *line,size_t cap,size_t *budget,uint64_t end) {
    size_t n=0;
    while (n<cap && *budget) {
        unsigned char c;
        if (!transfer(w,false,&c,1,end)) return false;
        --*budget;
        if (c=='\r') {
            if (!*budget || !transfer(w,false,&c,1,end) || c!='\n') return false;
            --*budget;
            while (n && (line[n-1]==' ' || line[n-1]=='\t')) n--;
            line[n]=0;
            return true;
        }
        if ((c<32 && c!='\t') || c==127) return false;
        line[n++]=(char)c;
    }
    return false;
}

static bool http_size(const char *p,unsigned base,size_t *out) {
    if (!*p || *p==';') return false;
    size_t n=0;
    for (;*p;p++) {
        if (base==16 && *p==';') break; // Optional chunk extension.
        unsigned d;
        if (*p>='0' && *p<='9') d=*p-'0';
        else if (*p>='a' && *p<='f') d=*p-'a'+10;
        else if (*p>='A' && *p<='F') d=*p-'A'+10;
        else return false;
        if (d>=base || n>(SIZE_MAX-d)/base) return false;
        n=n*base+d;
    }
    *out=n;
    return true;
}

// reusable is set once a complete, framed reply leaves the connection open.
static int http_reply(RaceWS *w,char *reply,size_t cap,uint64_t end,bool *reusable) {
    char line[2048];
    size_t budget=16384,used=0,length=0;
    int status;
    bool chunked=false,known=false,open;
    *reusable=false;
    for (;;) {
        if (!http_line(w,line,sizeof line,&budget,end) ||
            (strncmp(line,"HTTP/1.1 ",9) && strncmp(line,"HTTP/1.0 ",9)) ||
            strspn(line+9,"0123456789")!=3 || (line[12] && line[12]!=' ')) return 0;
        open=line[7]=='1';
        status=atoi(line+9);
        if (status<100 || status>599 || status==101) return 0;
        for (;;) {
            if (!http_line(w,line,sizeof line,&budget,end)) return 0;
            if (!*line) break;
            char *v=strchr(line,':');
            if (!v || v==line || strcspn(line," \t")<(size_t)(v-line)) return 0;
            *v++=0;
            v+=strspn(v," \t");
            if (!strcasecmp(line,"Content-Length")) {
                if (known || chunked || !http_size(v,10,&length)) return 0;
                known=true;
            } else if (!strcasecmp(line,"Transfer-Encoding")) {
                if (known || chunked || strcasecmp(v,"chunked")) return 0;
                chunked=true;
            } else if (!strcasecmp(line,"Connection") && strcasecmp(v,"keep-alive")) open=false;
        }
        if (status>=200) break;
        if (known || chunked) return 0;
    }
    if (status==204 || status==304) {
        *reusable=open;
        return status;
    }
    if (known) {
        if (length>=cap || !transfer(w,false,reply,length,end)) return 0;
        used=length;
    } else if (chunked) {
        for (;;) {
            if (!http_line(w,line,sizeof line,&budget,end) || !http_size(line,16,&length)) return 0;
            if (!length) break;
            char tail[2];
            if (length>=cap-used || !transfer(w,false,reply+used,length,end) ||
                !transfer(w,false,tail,2,end) || memcmp(tail,"\r\n",2)) return 0;
            used+=length;
        }
        do {
            if (!http_line(w,line,sizeof line,&budget,end)) return 0;
        } while (*line); // Trailers.
    } else {
        // Without length framing, require an authenticated end of stream.
        while (!*w->cancel && now_ms()<end) {
            int r=mbedtls_ssl_read(&w->ssl,(unsigned char *)reply+used,cap-used);
            if (r==MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) goto complete;
            if (r>0) {
                used+=(size_t)r;
                if (used>=cap) return 0;
            } else if (!retry(w,r,end)) return 0;
        }
        return 0;
    }
    *reusable=open;
complete:
    reply[used]=0;
    return status;
}

bool https_population(const char *host,unsigned port,char *reply,size_t capacity,const _Atomic bool *cancel) {
    if (!host || !*host || !port || port>65535 || !reply || !capacity || !cancel || *cancel ||
        host[strspn(host,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-")]) return false;
    char request[384];
    int n=snprintf(request,sizeof request,
                   "GET /online HTTP/1.1\r\nHost: %s:%u\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n",
                   host,port);
    if (n<=0 || (size_t)n>=sizeof request) return false;
    int fd=http_connect(host,port,cancel);
    if (fd<0) return false;
    const char *error;
    RaceWS *w=tls_open(fd,host,cancel,&error);
    uint64_t end=now_ms()+3000;
    bool reusable;
    bool ok=w && transfer(w,true,request,(size_t)n,end) && http_reply(w,reply,capacity,end,&reusable)==200;
    ws_free(w);
    close(fd);
    return ok && !*cancel;
}

// One idle connection, owned by the single thread that makes keep requests.
static struct { RaceWS *tls; char host[254]; unsigned port; uint64_t used; } idle;

static void hang_up(RaceWS *w) {
    if (!w) return;
    int fd=w->fd;
    ws_free(w);
    close(fd);
}

void https_close(void) {
    hang_up(idle.tls);
    idle.tls=NULL;
}

static RaceWS *dial(const char *host,unsigned port,const _Atomic bool *cancel) {
    int fd=http_connect(host,port,cancel);
    if (fd<0) return NULL;
#ifdef TCP_NODELAY
    int on=1; // A small body must not wait for the header's ACK.
    setsockopt(fd,IPPROTO_TCP,TCP_NODELAY,&on,sizeof on);
#endif
    const char *error;
    RaceWS *w=tls_open(fd,host,cancel,&error);
    if (!w) close(fd);
    return w;
}

static int request(const char *host,unsigned port,const char *path,const char *content_type,
                   const void *data,size_t length,char *reply,size_t capacity,
                   const _Atomic bool *cancel,bool keep) {
    static const _Atomic bool never=false;
    if (!cancel) cancel=&never;
    if (!reply || !capacity) return 0;
    reply[0]=0;
    if (*cancel || !host || !*host || !port || port>65535 || !path || *path!='/' ||
        !content_type || !*content_type || (!data && length) || strlen(host)>253 ||
        host[strspn(host,"0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ.-")]) return 0;
    for (const char *p=path;*p;p++) if (*p<'!' || *p>'~' || *p=='#') return 0;
    for (const char *p=content_type;*p;p++) if (*p<' ' || *p>'~') return 0;

    char head[2048];
    int n=snprintf(head,sizeof head,
        "POST %s HTTP/1.1\r\nHost: %s:%u\r\nContent-Type: %s\r\nContent-Length: %zu\r\n"
        "Accept-Encoding: identity\r\nConnection: %s\r\n\r\n",path,host,port,content_type,length,
        keep ? "keep-alive" : "close");
    if (n<0 || (size_t)n>=sizeof head) return 0;
    RaceWS *w=NULL;
    if (keep && idle.tls) {
        if (idle.port!=port || strcmp(idle.host,host) || now_ms()-idle.used>30000) https_close();
        w=idle.tls;
        idle.tls=NULL;
    }
    for (;;) {
        bool reused=w!=NULL,open=false;
        if (!w) w=dial(host,port,cancel);
        if (!w) return 0;
        w->cancel=cancel;
        int status=0;
        uint64_t end=now_ms()+20000;
        if (transfer(w,true,head,(size_t)n,end) && transfer(w,true,(void *)data,length,end))
            status=http_reply(w,reply,capacity,now_ms()+(reused ? 5000 : 10000),&open);
        if (*cancel) status=0;
        if (status && keep && open) {
            idle.tls=w;
            idle.port=port;
            strcpy(idle.host,host);
            idle.used=now_ms();
            return status;
        }
        hang_up(w);
        w=NULL;
        if (status) return status;
        reply[0]=0;
        // The server may have closed an idle connection. Dial once more.
        if (!reused || *cancel) return 0;
    }
}

int https_post(const char *host,unsigned port,const char *path,const char *content_type,
               const void *data,size_t length,char *reply,size_t capacity,const _Atomic bool *cancel) {
    return request(host,port,path,content_type,data,length,reply,capacity,cancel,false);
}

int https_post_keep(const char *host,unsigned port,const char *path,const char *content_type,
                    const void *data,size_t length,char *reply,size_t capacity,const _Atomic bool *cancel) {
    return request(host,port,path,content_type,data,length,reply,capacity,cancel,true);
}
#endif
