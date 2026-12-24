/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pokopia-compatible, game-only reporting. Normal host builds are offline. */
#include "reports.h"

static int status = REPORTS_OFF;

int reports_status(void)
{
    return status;
}

#if defined(__PROSPERO__) || defined(MKDD_REPORTS_LOOPBACK)
#include "reports/wire.h"
#include "reports/identity.h"
#include "reports/control.h"
#include "reports/jpeg_encode.h"
#include "secure_ws.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

#define SECOND UINT64_C(1000000)
enum Kind { IDLE, INGEST, POLL, SHOT, LIVE };
enum { MAX_W=1280, MAX_H=720 };
#ifdef MKDD_REPORTS_LOOPBACK
extern uint16_t reports_test_port;
extern char reports_test_identity[512];
#define IDENTITY reports_test_identity
#else
#define IDENTITY "/data/mkdd/report-id.bin"
#endif

/* A single job owns both buffers from enqueue to release of busy. No
 * frame queue, allocation, compression, file or socket I/O on display. */
static struct {
    enum Kind kind;
    uint64_t at;
    unsigned epoch;
    ReportSample sample;
    int width,height;
    bool ok,trusted,has_control;
    ReportControl control;
} job;
static unsigned char frame[MAX_W*MAX_H*3],jpeg[MAX_W*MAX_H*3/2];
static _Atomic bool busy,cancel;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake=PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static bool started,queued,closing;

/* State below belongs only to the display thread. */
static struct {
    bool shots,live,playing,accepted;
    uint64_t now,start,next_report,next_shot,next_poll,next_live,live_period,live_until;
    uint64_t next_live_report;
    unsigned epoch,sequence;
    int report_seconds,shot_seconds,live_height;
} schedule;
static struct {
    enum Kind kind;
    unsigned ticket;
    int width,height;
    uint64_t expires;
    bool taken;
} capture;

static void delivery_result(const char *step,int code)
{
#ifdef __PROSPERO__
    FILE *file=fopen("/data/mkdd/delivery.log","w");
    if (file) {
        fprintf(file,"%s %d\n",step,code);
        fclose(file);
    }
#else
    (void)step; (void)code;
#endif
}

static uint64_t time_ms(void)
{
    struct timespec t={0};
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000u+(uint64_t)t.tv_nsec/1000000u;
}

static bool ready(int fd,short events,uint64_t deadline)
{
    while (!cancel) {
        uint64_t now=time_ms();
        if (now>=deadline) break;
        int ms=deadline-now>100 ? 100 : (int)(deadline-now);
        struct pollfd p={.fd=fd,.events=events};
        int rc=poll(&p,1,ms);
        if (rc>0) return (p.revents&events) && !cancel;
        if (rc<0 && errno!=EINTR) break;
    }
    return false;
}

static bool send_all(int fd,const void *buf,size_t n,uint64_t deadline)
{
    const unsigned char *p=buf;
    while (n) {
        if (!ready(fd,POLLOUT,deadline)) return false;
        ssize_t sent=send(fd,p,n,MSG_NOSIGNAL);
        if (sent<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (sent<=0) return false;
        n-=(size_t)sent;
        p+=sent;
    }
    return true;
}

/* The optional IPv4 override is for local logs only. It never receives
 * frames or polls and its response cannot change any settings. Only the
 * loopback test build exercises the dashboard over cleartext. */
static int plain_post(ReportEndpoint dest,const char *path,const char *type,
                      const void *body,size_t length,char *reply,size_t cap)
{
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons(dest.port)};
    if (!dest.port || inet_pton(AF_INET,dest.host,&addr.sin_addr)!=1 || !addr.sin_addr.s_addr) return 0;
    char header[512];
    int n=snprintf(header,sizeof header,
        "POST %s HTTP/1.1\r\nHost: %s:%u\r\n"
        "User-Agent: " REPORT_PROJECT "/" REPORT_VERSION "\r\n"
        "Content-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\n\r\n",
        path,dest.host,(unsigned)dest.port,type,(unsigned)length);
    if (n<=0 || n>=(int)sizeof header) return 0;
    int fd=-1;
#ifdef SOCK_NONBLOCK
    fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK,0);
#endif
    if (fd<0) {
        fd=socket(AF_INET,SOCK_STREAM,0);
        if (fd<0) return 0;
        struct timeval wait={.tv_sec=3};
        if (setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait)<0 ||
            setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait)<0) {
            close(fd);
            return 0;
        }
    }
    int result=0;
    uint64_t deadline=time_ms()+3500;
    if (cancel) goto done;
    if (connect(fd,(struct sockaddr *)&addr,sizeof addr)!=0) {
        int err=0;
        socklen_t len=sizeof err;
        if (errno!=EINPROGRESS || !ready(fd,POLLOUT,deadline) ||
            getsockopt(fd,SOL_SOCKET,SO_ERROR,&err,&len) || err) goto done;
    }
    if (!send_all(fd,header,(size_t)n,deadline) || !send_all(fd,body,length,deadline)) goto done;
    size_t used=0;
    while (used+1<cap) {
        if (!ready(fd,POLLIN,deadline)) goto done;
        ssize_t count=recv(fd,reply+used,cap-used-1,0);
        if (count<0 && (errno==EAGAIN || errno==EINTR)) continue;
        if (count<0) goto done;
        if (!count) break;
        used+=(size_t)count;
#ifndef MKDD_REPORTS_LOOPBACK
        if (used>=13) break;
#endif
    }
    reply[used]=0;
    if (report_http_ok(reply,used)) {
        result=200+10*(reply[10]-'0')+reply[11]-'0';
#ifdef MKDD_REPORTS_LOOPBACK
        char *payload=strstr(reply,"\r\n\r\n");
        if (payload && used+1<cap) memmove(reply,payload+4,strlen(payload+4)+1);
        else reply[0]=0;
#endif
    }
done:
    close(fd);
    return result;
}

static int send_request(const char *path,const char *type,const void *data,size_t n,
                        char *reply,size_t cap)
{
#ifdef MKDD_REPORTS_LOOPBACK
    job.trusted=true;
    ReportEndpoint dest={"127.0.0.1",reports_test_port};
#else
    ReportEndpoint dest;
    FILE *file=fopen("/data/mkdd/telemetry-server.txt","rb");
    if (!file) {
#ifdef MKDD_WSS
        if (errno!=ENOENT) return 0;
        job.trusted=true;
        return https_post(REPORT_DEFAULT_SERVER,443,path,type,data,n,reply,cap,&cancel);
#else
        return 0;
#endif
    }
    char text[160];
    size_t count=fread(text,1,sizeof text,file);
    bool ok=count<sizeof text && !ferror(file) && report_endpoint(&dest,text,count);
    fclose(file);
    if (!ok || job.kind!=INGEST) return 0;
#endif
    return plain_post(dest,path,type,data,n,reply,cap);
}

static void post(void)
{
    static uint8_t tokens[32];
    job.ok=job.trusted=job.has_control=false;
    if (job.kind==INGEST && !report_identity(IDENTITY,tokens)) {
        delivery_result("identity",errno);
        return;
    }
    char ids[64],path[256],body[512],reply[2048]={0};
    report_ids(ids,tokens);
    const char *type="application/json";
    const void *data=body;
    size_t length;
    if (job.kind==INGEST) {
        strcpy(path,"/api/v1/ingest");
        length=report_json(body,sizeof body,job.sample,tokens);
    } else if (job.kind==POLL) {
        strcpy(path,"/api/v1/poll");
        int n=snprintf(body,sizeof body,"{\"project\":\"" REPORT_PROJECT
            "\",\"install\":\"%.32s\",\"session\":\"%.32s\"}",ids,ids+32);
        if (n<=0 || n>=(int)sizeof body) return;
        length=(size_t)n;
    } else {
        bool live=job.kind==LIVE;
        int n=snprintf(path,sizeof path,"/api/v1/%s?project=" REPORT_PROJECT
            "&install=%.32s&session=%.32s&width=%d&height=%d&format=%s",
            live?"live":"screenshot",ids,ids+32,job.width,job.height,live?"jpeg":"rgb24");
        if (n<=0 || n>=(int)sizeof path) return;
        type=live ? "image/jpeg" : "application/octet-stream";
        data=live ? jpeg : frame;
        length=live ? pokopia_jpeg_encode(frame,job.width,job.height,55,jpeg,sizeof jpeg)
                    : (size_t)job.width*job.height*3;
    }
    if (!length || cancel) return;
    int code=send_request(path,type,data,length,reply,sizeof reply);
    if (cancel) return;
    job.ok=code>=200 && code<300;
    if (job.kind==INGEST) delivery_result(job.trusted?"HTTPS":"HTTP",code);
    if (job.ok && job.trusted) job.has_control=report_controls(&job.control,reply);
}

static void *worker(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!queued && !closing) pthread_cond_wait(&wake,&lock);
        bool stop=closing;
        queued=false;
        pthread_mutex_unlock(&lock);
        if (stop) break;
        if (!cancel) post();
        busy=false;
    }
    return NULL;
}

static void enqueue(enum Kind kind)
{
    if (!started) {
        started=pthread_create(&thread,NULL,worker,NULL)==0;
        if (!started) {
            status=REPORTS_FAILED;
            return;
        }
    }
    job.kind=kind;
    job.epoch=schedule.epoch;
    job.at=schedule.now;
    cancel=false;
    busy=true;
    pthread_mutex_lock(&lock);
    queued=true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

static void expire_live(void)
{
    schedule.live_until=0;
    if (capture.kind==LIVE) capture.kind=IDLE;
    if (job.kind==LIVE) cancel=true;
}

void reports_media(bool shots,bool live)
{
    if (shots==schedule.shots && live==schedule.live) return;
    schedule.shots=shots;
    schedule.live=live;
    ++schedule.epoch;
    if (!live) {
        expire_live();
        if (job.kind==POLL) cancel=true;
    }
    if (!shots) {
        if (capture.kind==SHOT) capture.kind=IDLE;
        if (job.kind==SHOT) cancel=true;
    }
}

int reports_watching(void)
{
    return schedule.playing && schedule.live && schedule.now<schedule.live_until;
}

static void finish_job(void)
{
    if (!cancel && job.kind==INGEST) {
        status=job.ok ? REPORTS_DELIVERED : REPORTS_FAILED;
        schedule.accepted=job.ok && job.trusted;
        if (!schedule.accepted) expire_live();
    }
    if (cancel || !job.trusted || !job.has_control) return;
    ReportControl cfg=job.control;
    if (job.kind==INGEST) {
        if ((schedule.live || schedule.shots) && cfg.interval>=5 && cfg.interval<=900) {
            schedule.report_seconds=cfg.interval;
            schedule.next_report=job.at+cfg.interval*SECOND;
        }
        if (cfg.shot_interval==0 || (cfg.shot_interval>=15 && cfg.shot_interval<=3600))
            schedule.shot_seconds=cfg.shot_interval;
    }
    if (!schedule.live || job.kind==SHOT || job.epoch!=schedule.epoch || !schedule.playing) return;
    if (cfg.live==0) expire_live();
    if (cfg.live<1 || cfg.live>10 || job.at+20*SECOND<=schedule.now) return;
    if (!reports_watching()) {
        schedule.next_live=schedule.now;
        schedule.next_live_report=schedule.now+3*SECOND;
    }
    schedule.live_until=job.at+20*SECOND;
    // Match the two sizes supported by the asynchronous GL readback.
    // Never scale a lower requested resolution up to 720p.
    schedule.live_height=cfg.live_h>0 && cfg.live_h<MAX_H ? 270 : MAX_H;
    schedule.live_period=cfg.live_fps>=1 ? SECOND/(cfg.live_fps>5 ? 5 : cfg.live_fps)
                                         : cfg.live*SECOND;
}

static void stop_session(void)
{
    cancel=true;
    capture.kind=IDLE;
    schedule.playing=schedule.accepted=false;
    schedule.live_until=0;
    ++schedule.epoch;
    status=REPORTS_OFF;
}

void reports_shutdown(void)
{
    stop_session();
    reports_media(false,false);
    if (!started) return;
    pthread_mutex_lock(&lock);
    closing=true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
    pthread_join(thread,NULL);
    started=closing=busy=false;
    job.kind=IDLE;
}

void reports_tick(bool enabled,uint64_t now_us,unsigned fps,unsigned height,
                  unsigned pad_mask,uint32_t pc,int boot_status)
{
    if (!enabled) {
        if (status!=REPORTS_OFF) stop_session();
        return;
    }
    if (status==REPORTS_OFF) {
        status=REPORTS_PENDING;
        schedule.start=now_us;
        schedule.next_report=now_us+5*SECOND;
        schedule.next_poll=now_us+10*SECOND;
        schedule.next_shot=now_us+10*SECOND;
        schedule.report_seconds=60;
        schedule.shot_seconds=300;
    }
    schedule.now=now_us;
    if (schedule.playing && boot_status!=2) {
        ++schedule.epoch;
        expire_live();
        capture.kind=IDLE;
        if (job.kind!=INGEST) cancel=true;
    }
    schedule.playing=boot_status==2;
    if (schedule.live_until && now_us>=schedule.live_until) expire_live();
    if (capture.kind!=IDLE && now_us>=capture.expires) capture.kind=IDLE;
    if (busy || capture.kind!=IDLE) return;
    if (job.kind!=IDLE) {
        finish_job();
        job.kind=IDLE;
    }
    if (now_us>=schedule.next_report || (reports_watching() && now_us>=schedule.next_live_report)) {
        schedule.next_report=now_us+schedule.report_seconds*SECOND;
        schedule.next_live_report=now_us+3*SECOND;
        schedule.next_poll=now_us+5*SECOND;
        job.sample=(ReportSample){(unsigned)((now_us-schedule.start)/SECOND),
                                 fps,height,pad_mask,pc,boot_status};
        status=REPORTS_PENDING;
        enqueue(INGEST);
        return;
    }
    if (!schedule.playing || !schedule.accepted) return;
    if (schedule.shots && schedule.shot_seconds && now_us>=schedule.next_shot) {
        schedule.next_shot=now_us+schedule.shot_seconds*SECOND;
        capture.kind=SHOT;
        capture.width=480;
        capture.height=270;
    } else if (reports_watching() && now_us>=schedule.next_live) {
        schedule.next_live=now_us+schedule.live_period;
        capture.kind=LIVE;
        capture.height=schedule.live_height;
        capture.width=(capture.height*16/9)&~1;
    } else {
        if (schedule.live && !reports_watching() && now_us>=schedule.next_poll) {
            schedule.next_poll=now_us+5*SECOND;
            enqueue(POLL);
        }
        return;
    }
    capture.expires=now_us+2*SECOND;
    capture.taken=false;
    if (!++schedule.sequence) ++schedule.sequence;
    capture.ticket=schedule.sequence;
}

unsigned reports_want_frame(int *width,int *height)
{
    if (!width || !height || !capture.kind || capture.taken) return 0;
    capture.taken=true;
    *width=capture.width;
    *height=capture.height;
    return capture.ticket;
}

void reports_drop_frame(unsigned ticket)
{
    if (capture.ticket==ticket) capture.kind=IDLE;
}

void reports_give_frame(unsigned ticket,const unsigned char *rgb)
{
    if (!capture.kind || ticket!=capture.ticket || !capture.taken) return;
    if (rgb) {
        job.width=capture.width;
        job.height=capture.height;
        memcpy(frame,rgb,(size_t)capture.width*capture.height*3);
        enqueue(capture.kind);
    }
    capture.kind=IDLE;
}

#else

void reports_tick(bool enabled,uint64_t now_us,unsigned fps,unsigned height,
                  unsigned pad_mask,uint32_t pc,int boot_status)
{
    (void)now_us; (void)fps; (void)height; (void)pad_mask; (void)pc; (void)boot_status;
    status=enabled ? REPORTS_OFFLINE : REPORTS_OFF;
}

void reports_shutdown(void) { status=REPORTS_OFF; }
void reports_media(bool shots,bool live) { (void)shots; (void)live; }
unsigned reports_want_frame(int *width,int *height) { (void)width; (void)height; return 0; }
void reports_drop_frame(unsigned ticket) { (void)ticket; }
void reports_give_frame(unsigned ticket,const unsigned char *rgb) { (void)ticket; (void)rgb; }
int reports_watching(void) { return 0; }

#endif
