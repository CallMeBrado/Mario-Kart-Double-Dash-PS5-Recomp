/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Pokopia-compatible, game-only reporting. Normal host builds are offline. */
#include "reports.h"

static int status = REPORTS_OFF;
static ReportUpdate update;

int reports_status(void)
{
    return status;
}

const ReportUpdate *reports_update(void)
{
    return &update;
}

#if defined(__PROSPERO__) || defined(MKDD_REPORTS_LOOPBACK)
#include "reports/wire.h"
#include "reports/identity.h"
#include "reports/control.h"
#include "reports/jpeg.h"
#include "secure_ws.h"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>

#define SECOND UINT64_C(1000000)
enum Kind { IDLE, INGEST, SHOT, RELEASE, POLL, LIVE_FRAME };
enum { POLL_SECONDS=5, URGENT_SECONDS=15, LIVE_REPORT_SECONDS=3, LIVE_HOLD_SECONDS=20 };
#ifdef MKDD_REPORTS_LOOPBACK
extern uint16_t reports_test_port;
extern char reports_test_identity[512];
#define IDENTITY reports_test_identity
extern char reports_test_crash[512];
#define CRASH reports_test_crash
#else
#define IDENTITY "/data/mkdd/report-id.bin"
#define CRASH "/data/mkdd/crash-report.pending"
#endif

/* A picture job owns its buffer until busy clears. */
static struct {
    enum Kind kind;
    uint64_t at;
    ReportSample sample;
    const unsigned char *pixels;
    int width,height;
    bool keep,ok,trusted,has_control,watched;
    ReportControl control;
    ReportLive live;
    ReportNotice notice;
    ReportUpdate update;
} job;
/* One picture can be read back while the other is being sent. */
static unsigned char frames[2][REPORT_LIVE_W*REPORT_LIVE_H*3];
static _Atomic bool busy,cancel;
static pthread_mutex_t lock=PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t wake=PTHREAD_COND_INITIALIZER;
static pthread_t thread;
static bool started,queued,closing,hang_up;

/* State below belongs only to the display thread. */
static struct {
    bool shots,accepted,live_allowed;
    uint64_t now,start,next_report,next_shot,last_shot,next_update,last_update,
             last_report,next_poll,next_live,live_until;
    ReportLive live;
    unsigned sequence;
    int report_seconds,shot_seconds;
} schedule;
static struct {
    unsigned ticket;
    uint64_t expires;
    bool taken,full; /* full while waiting for the worker */
    enum Kind kind;
    unsigned char *pixels;
    int width,height;
} capture;

/* A server repeats a notice in every reply while it lasts. Show it once. */
static struct {
    ReportNotice next;
    int64_t shown[8];
    unsigned count;
} notices;

/* Display thread only. */
static ReportDiagnostics diag;
static struct { unsigned frames, target; char stage[sizeof diag.stage]; } game;
static bool discarded; /* a crash report from when the logs were still on */

/* What a crash report needs, readable from the thread that crashes. */
static struct {
    pthread_mutex_t lock;
    bool on, saved, checked;
    ReportSample sample;
    char message[sizeof diag.issue];
} last = {.lock=PTHREAD_MUTEX_INITIALIZER};
static _Atomic bool noted;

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
 * screenshots and its response cannot change any settings. Only the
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
#ifdef MKDD_REPORTS_LOOPBACK
    /* Error replies can explain themselves in the body, as over HTTPS. */
    if (used>=13 && !memcmp(reply,"HTTP/1.1 ",9)) {
#else
    if (report_http_ok(reply,used)) {
#endif
        result=100*(reply[9]-'0')+10*(reply[10]-'0')+reply[11]-'0';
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
        return (job.keep ? https_post_keep : https_post)
            (REPORT_DEFAULT_SERVER,443,path,type,data,n,reply,cap,&cancel);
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

/* The saved installation ID, then a session ID for this launch only. The
 * collector keeps one entry per session, so reusing one overwrites the
 * previous launch and pushes out its screenshots. The file keeps its v1.0.1
 * size. Its second half was the permanent session ID and is now ignored. */
static uint8_t tokens[32];
static ReportConsole console;
static bool identified;

static bool load_ids(void)
{
    if (identified) return true;
    identified=report_identity(IDENTITY,tokens) && random_bytes(tokens+16,16);
    if (identified) report_console(&console);
    return identified;
}

static bool identify(void)
{
    pthread_mutex_lock(&last.lock);
    const bool ok=load_ids();
    pthread_mutex_unlock(&last.lock);
    return ok;
}

void reports_fatal(const char *message)
{
    static char body[REPORT_BODY];
    static ReportSample sample;
    static char temp[sizeof CRASH+4];
    pthread_mutex_lock(&last.lock);
    if (last.on) {
        report_plain(last.message,sizeof last.message,message);
        noted=true;
        sample=last.sample;
        sample.crashed=true;
        report_error(&sample.diag,last.message);
        const size_t size=load_ids() ? report_json(body,sizeof body,&sample,tokens,&console) : 0;
        snprintf(temp,sizeof temp,"%s.tmp",CRASH);
        FILE *f=size ? fopen(temp,"wb") : NULL;
        if (f) {
            const bool ok=fwrite(body,1,size,f)==size;
            if (fclose(f)==0 && ok && rename(temp,CRASH)==0) last.saved=true;
            else remove(temp);
        }
    }
    pthread_mutex_unlock(&last.lock);
}

/* The last run ended with a crash. Its report goes out before the first one
 * of this run, and stays for the next start if the server is away. */
static void send_crash(void)
{
    static char body[REPORT_BODY];
    char reply[256];
    pthread_mutex_lock(&last.lock);
    const bool skip=last.checked || last.saved;
    last.checked=true;
    pthread_mutex_unlock(&last.lock);
    if (skip) return;
    FILE *f=fopen(CRASH,"rb");
    if (!f) return;
    const size_t size=fread(body,1,sizeof body,f);
    const bool whole=size && size<sizeof body && !ferror(f) && !memchr(body,0,size) && body[size-1]=='}';
    fclose(f);
    int code=400;
    if (whole) {
        body[size]=0;
        code=send_request("/api/v1/ingest","application/json",body,size,reply,sizeof reply);
    }
    if ((code>=200 && code<300) || code==400) remove(CRASH);
}

static void read_release(int code, const char *reply)
{
    ReportUpdate *u=&job.update;
    int64_t newer=0;
    char error[32]="";
    const ReportField fields[]={
        {.name="update",.number=&newer},
        {.name="latest",.text=u->latest,.size=sizeof u->latest},
        {.name="notes",.text=u->notes,.size=sizeof u->notes},
        {.name="error",.text=error,.size=sizeof error},
    };
    if (!report_fields(reply,fields,4)) return;
    if (code==503 && !strcmp(error,"not checked yet")) u->state=UPDATE_UNLISTED;
    if (code==200 && u->latest[0]) u->state=newer ? UPDATE_AVAILABLE : UPDATE_CURRENT;
}

/* A picture path with the IDs of the accepted report. */
static bool picture_path(char *path,size_t size,const char *step,const char *format)
{
    char ids[64];
    report_ids(ids,tokens);
    int n=snprintf(path,size,"/api/v1/%s?project=" REPORT_PROJECT
        "&install=%.32s&session=%.32s&width=%d&height=%d&format=%s",
        step,ids,ids+32,job.width,job.height,format);
    return n>0 && (size_t)n<size;
}

static void post(void)
{
    static unsigned char jpeg[sizeof frames[0]/2];
    static char reply[8192]; /* release notes can fill several KiB */
    job.ok=job.trusted=job.has_control=job.watched=false;
    job.notice.id=0;
    reply[0]=0;
    if (job.kind==RELEASE) {
        job.update=(ReportUpdate){.state=UPDATE_FAILED};
        int code=send_request("/api/v1/release","application/json",REPORT_RELEASE,
                              sizeof REPORT_RELEASE-1,reply,sizeof reply);
        if (!cancel && job.trusted) read_release(code,reply);
        return;
    }
    if (job.kind==INGEST) {
        if (!identify()) {
            delivery_result("identity",errno);
            return;
        }
        send_crash();
        if (cancel) return;
        job.trusted=false;
    }
    char path[256],body[REPORT_BODY];
    const char *type="application/json";
    const void *data=body;
    size_t length;
    if (job.kind==INGEST) {
        strcpy(path,"/api/v1/ingest");
        length=report_json(body,sizeof body,&job.sample,tokens,&console);
    } else if (job.kind==POLL) {
        char ids[64];
        report_ids(ids,tokens);
        strcpy(path,"/api/v1/poll");
        length=(size_t)snprintf(body,sizeof body,"{\"project\":\"" REPORT_PROJECT
                                "\",\"install\":\"%.32s\",\"session\":\"%.32s\"}",ids,ids+32);
    } else if (job.kind==LIVE_FRAME) {
        if (!picture_path(path,sizeof path,"live","jpeg")) return;
        type="image/jpeg";
        data=jpeg;
        length=report_jpeg(job.pixels,(uint32_t)job.width,(uint32_t)job.height,55,jpeg,sizeof jpeg);
    } else {
        if (!picture_path(path,sizeof path,"screenshot","rgb24")) return;
        type="application/octet-stream";
        data=job.pixels;
        length=(size_t)job.width*(size_t)job.height*3;
    }
    if (!length || cancel) return;
    int code=send_request(path,type,data,length,reply,sizeof reply);
    if (cancel) return;
    job.ok=code>=200 && code<300;
    if (job.kind==INGEST) delivery_result(job.trusted?"HTTPS":"HTTP",code);
    if (!job.ok || !job.trusted || job.kind==SHOT) return;
    job.watched=report_live(&job.live,reply);
    if (job.kind==INGEST) job.has_control=report_controls(&job.control,reply);
    if (job.kind!=LIVE_FRAME) report_notice(&job.notice,reply);
}

static void *worker(void *unused)
{
    (void)unused;
    for (;;) {
        pthread_mutex_lock(&lock);
        while (!queued && !closing && !hang_up) pthread_cond_wait(&wake,&lock);
        bool stop=closing,work=queued,drop=hang_up;
        queued=hang_up=false;
        pthread_mutex_unlock(&lock);
#ifdef MKDD_WSS
        if (stop || drop) https_close();
#else
        (void)drop;
#endif
        if (stop) break;
        if (!work) continue;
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
            update.state=UPDATE_FAILED;
            return;
        }
    }
    job.kind=kind;
    job.at=schedule.now;
    /* Checks and live pictures share one connection. A handshake for each
     * would cost more than the request. */
    job.keep=kind==POLL || kind==LIVE_FRAME || (kind==INGEST && schedule.now<schedule.live_until);
    cancel=false;
    busy=true;
    pthread_mutex_lock(&lock);
    queued=true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

static void cancel_live(void)
{
    schedule.live_until=0;
    if (capture.kind==LIVE_FRAME) {
        capture.ticket=0;
        capture.full=false;
    }
    if (job.kind==LIVE_FRAME) cancel=true;
}

static void cancel_shot(void)
{
    cancel_live();
    capture.ticket=0;
    capture.full=false;
    if (job.kind==SHOT) cancel=true;
}

void reports_live_view(bool enabled)
{
    schedule.live_allowed=enabled;
    if (!enabled) cancel_live();
}

void reports_screenshots(bool enabled)
{
    schedule.shots=enabled;
    if (!enabled) cancel_shot();
}

static void receive_notice(void)
{
    if (!job.notice.id) return;
    for (unsigned i=0;i<8;++i) if (notices.shown[i]==job.notice.id) return;
    notices.shown[notices.count++%8]=job.notice.id;
    notices.next=job.notice;
}

/* Every reply says whether the maintainer is still watching. Stop on the first
 * that does not, and after a while without any reply. */
static void receive_live(void)
{
    if (job.kind==POLL && !job.ok) schedule.next_poll=schedule.now+30*SECOND;
    if (!job.ok) return;
    schedule.live_until=job.watched && schedule.live_allowed ? job.at+LIVE_HOLD_SECONDS*SECOND : 0;
    if (job.watched) schedule.live=job.live;
    if (job.kind!=POLL) schedule.next_poll=schedule.now+POLL_SECONDS*SECOND;
}

static void finish_job(void)
{
    if (cancel) return;
    if (job.kind==RELEASE) {
        bool failed=job.update.state==UPDATE_FAILED;
        if (failed) schedule.next_update=schedule.now+120*SECOND;
        /* A background check that fails keeps the last good answer. */
        if (!failed || update.state==UPDATE_CHECKING) update=job.update;
        return;
    }
    if (job.kind==SHOT) return;
    receive_live();
    if (job.kind==LIVE_FRAME) return;
    receive_notice();
    if (job.kind==POLL) return;
    status=job.ok ? REPORTS_DELIVERED : REPORTS_FAILED;
    schedule.accepted=job.ok && job.trusted;
    if (job.ok) report_alerts_sent(&diag,job.sample.diag.used);
    if (!schedule.accepted || !job.has_control) return;
    ReportControl cfg=job.control;
    if (schedule.shots && cfg.interval>=5 && cfg.interval<=900) {
        schedule.report_seconds=cfg.interval;
        schedule.next_report=job.at+cfg.interval*SECOND;
    }
    if (cfg.shot_interval==0 || (cfg.shot_interval>=15 && cfg.shot_interval<=3600)) {
        /* Count from the last screenshot, or a shorter interval would only
         * start after the one already planned. */
        schedule.shot_seconds=cfg.shot_interval;
        if (schedule.last_shot)
            schedule.next_shot=schedule.last_shot+cfg.shot_interval*SECOND;
    }
}

static void stop_session(void)
{
    cancel=true;
    capture.ticket=0;
    capture.full=false;
    schedule.accepted=false;
    schedule.last_update=schedule.last_report=schedule.next_live=schedule.live_until=0;
    status=REPORTS_OFF;
    update.state=UPDATE_OFF;
    diag=(ReportDiagnostics){0};
    pthread_mutex_lock(&last.lock);
    last.on=false;
    pthread_mutex_unlock(&last.lock);
    notices.next.id=0;
    if (!started) return;
    pthread_mutex_lock(&lock);
    hang_up=true;
    pthread_cond_signal(&wake);
    pthread_mutex_unlock(&lock);
}

static void offer_picture(enum Kind kind,int width,int height)
{
    capture.kind=kind;
    capture.width=width;
    capture.height=height;
    capture.expires=schedule.now+2*SECOND;
    capture.taken=false;
    capture.pixels=frames[busy && job.pixels==frames[0]];
    if (!++schedule.sequence) ++schedule.sequence;
    capture.ticket=schedule.sequence;
}

static bool shot_due(void)
{
    return schedule.shots && schedule.shot_seconds && schedule.now>=schedule.next_shot;
}

static bool live_due(void)
{
    return schedule.live_allowed && schedule.now<schedule.live_until && schedule.now>=schedule.next_live;
}

static void offer_live(void)
{
    /* Keep the average rate when the display cannot hit each time exactly. */
    const uint64_t period=SECOND/(uint64_t)schedule.live.fps,next=schedule.next_live+period;
    schedule.next_live=next>schedule.now ? next : schedule.now+period;
    const bool large=schedule.live.height>=REPORT_LIVE_H;
    offer_picture(LIVE_FRAME,large ? REPORT_LIVE_W : REPORT_SHOT_W,
                  large ? REPORT_LIVE_H : REPORT_SHOT_H);
}

static void send_picture(void)
{
    capture.full=false;
    if (capture.kind==LIVE_FRAME && schedule.now>=schedule.live_until) return;
    job.pixels=capture.pixels;
    job.width=capture.width;
    job.height=capture.height;
    enqueue(capture.kind);
}

void reports_game(unsigned frames, unsigned target, const char *stage)
{
    game.frames=frames;
    game.target=target;
    snprintf(game.stage,sizeof game.stage,"%s",stage);
}

void reports_problem(const char *message) { report_error(&diag,message); }

/* Runs on every displayed frame. Skip a turn rather than wait for the disk. */
static void share_sample(ReportSample sample)
{
    if (pthread_mutex_trylock(&last.lock)) return;
    last.on=true;
    if (noted) {
        /* The runtime recorded a fatal error and the game still runs. */
        noted=false;
        report_error(&diag,last.message);
    }
    sample.diag=diag;
    last.sample=sample;
    pthread_mutex_unlock(&last.lock);
}

void reports_check_update(void)
{
    if (status==REPORTS_OFF || (busy && job.kind==RELEASE) ||
        (schedule.last_update && schedule.now<schedule.last_update+10*SECOND)) return;
    schedule.next_update=schedule.now;
    update.state=UPDATE_CHECKING;
}

bool reports_notice(char *out, size_t size)
{
    if (!notices.next.id) return false;
    snprintf(out,size,"%s",notices.next.text);
    notices.next.id=0;
    return true;
}

void reports_shutdown(void)
{
    stop_session();
    memset(&notices,0,sizeof notices);
    schedule.shots=schedule.live_allowed=false;
    if (started) {
        pthread_mutex_lock(&lock);
        closing=true;
        pthread_cond_signal(&wake);
        pthread_mutex_unlock(&lock);
        pthread_join(thread,NULL);
        started=closing=hang_up=busy=identified=false;
        job.kind=IDLE;
    }
    /* The game survived that error and closed normally. */
    if (last.saved) remove(CRASH);
    last.saved=last.checked=discarded=noted=false;
}

void reports_tick(bool enabled,uint64_t now_us,unsigned fps,unsigned height,
                  unsigned pad_mask,uint32_t pc,int boot_status)
{
    if (!enabled) {
        if (status!=REPORTS_OFF) {
            stop_session();
            discarded=false;
        }
        if (!discarded) remove(CRASH);
        discarded=true;
        return;
    }
    schedule.now=now_us;
    if (status==REPORTS_OFF) {
        status=REPORTS_PENDING;
        schedule.start=now_us;
        schedule.next_report=now_us+5*SECOND;
        schedule.next_shot=now_us+10*SECOND;
        schedule.last_shot=0;
        schedule.next_update=now_us+20*SECOND;
        update.state=UPDATE_CHECKING;
        schedule.report_seconds=60;
        schedule.shot_seconds=300;
    }
    report_measure(&diag,now_us,boot_status==2,game.frames,game.target,game.stage);
    const ReportSample sample={.uptime=(unsigned)((now_us-schedule.start)/SECOND),.fps=fps,.render_height=height,
                               .pad_mask=pad_mask,.pc=pc,.boot_status=boot_status};
    share_sample(sample);
    if (boot_status!=2) cancel_shot();
    if (capture.ticket && now_us>=capture.expires) capture.ticket=0;
    const bool playing=boot_status==2 && schedule.accepted;
    if (busy) {
        if (playing && !capture.ticket && !capture.full && live_due() && !shot_due()) offer_live();
        return;
    }
    if (job.kind!=IDLE) {
        finish_job();
        job.kind=IDLE;
    }
    const bool live=now_us<schedule.live_until;
    const bool urgent=diag.urgent && schedule.accepted && now_us>=schedule.last_report+URGENT_SECONDS*SECOND;
    if (now_us>=schedule.next_report || urgent ||
        (live && now_us>=schedule.last_report+LIVE_REPORT_SECONDS*SECOND)) {
        schedule.last_report=now_us;
        schedule.next_report=now_us+schedule.report_seconds*SECOND;
        diag.urgent=false;
        job.sample=sample;
        job.sample.diag=diag;
        status=REPORTS_PENDING;
        enqueue(INGEST);
        return;
    }
    if (now_us>=schedule.next_update) {
        schedule.last_update=now_us;
        schedule.next_update=now_us+1800*SECOND;
        enqueue(RELEASE);
        return;
    }
    if (capture.full) {
        send_picture();
        return;
    }
    if (capture.ticket || boot_status!=2 || !schedule.accepted) return;
    if (shot_due()) {
        schedule.last_shot=now_us;
        schedule.next_shot=now_us+schedule.shot_seconds*SECOND;
        offer_picture(SHOT,REPORT_SHOT_W,REPORT_SHOT_H);
    } else if (live_due()) {
        offer_live();
    } else if (schedule.live_allowed && !live && now_us>=schedule.next_poll) {
        schedule.next_poll=now_us+POLL_SECONDS*SECOND;
        enqueue(POLL);
    }
}

unsigned reports_want_frame(unsigned char **rgb,int *width,int *height)
{
    if (!capture.ticket || capture.taken) return 0;
    capture.taken=true;
    *rgb=capture.pixels;
    *width=capture.width;
    *height=capture.height;
    return capture.ticket;
}

void reports_drop_frame(unsigned ticket)
{
    if (capture.ticket==ticket) capture.ticket=0;
}

void reports_give_frame(unsigned ticket)
{
    if (!ticket || ticket!=capture.ticket || !capture.taken) return;
    capture.ticket=0;
    capture.full=true;
    /* A reply that has not been read yet goes first. */
    if (!busy && job.kind==IDLE) send_picture();
}

#else

void reports_tick(bool enabled,uint64_t now_us,unsigned fps,unsigned height,
                  unsigned pad_mask,uint32_t pc,int boot_status)
{
    (void)now_us; (void)fps; (void)height; (void)pad_mask; (void)pc; (void)boot_status;
    status=enabled ? REPORTS_OFFLINE : REPORTS_OFF;
    update.state=enabled ? UPDATE_OFFLINE : UPDATE_OFF;
}

void reports_check_update(void) {}
bool reports_notice(char *out,size_t size) { (void)out; (void)size; return false; }

void reports_shutdown(void) { status=REPORTS_OFF; update.state=UPDATE_OFF; }
void reports_game(unsigned frames,unsigned target,const char *stage) { (void)frames; (void)target; (void)stage; }
void reports_problem(const char *message) { (void)message; }
void reports_fatal(const char *message) { (void)message; }
void reports_screenshots(bool enabled) { (void)enabled; }
void reports_live_view(bool enabled) { (void)enabled; }
unsigned reports_want_frame(unsigned char **rgb,int *width,int *height)
{
    (void)rgb; (void)width; (void)height;
    return 0;
}
void reports_drop_frame(unsigned ticket) { (void)ticket; }
void reports_give_frame(unsigned ticket) { (void)ticket; }

#endif
