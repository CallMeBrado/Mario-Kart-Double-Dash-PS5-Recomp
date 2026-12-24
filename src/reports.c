/* SPDX-License-Identifier: GPL-3.0-or-later */
/* PS5 log-only subset of CallMeBrado/Pokopia-PS5-Recomp's reporting protocol.
 * The default host build is offline, even if a settings file enables logs. */
#include "reports.h"

static int status = REPORTS_OFF;

int reports_status(void)
{
    return status;
}

#if defined(__PROSPERO__) || defined(MKDD_REPORTS_LOOPBACK)

#include "reports/wire.h"
#include "random_bytes.h"
#include "reports/dns.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* A single job owns the snapshot from pthread_create to the release of busy.
 * No queues, no per-frame I/O. Switching off invalidates an outstanding job
 * even if the user immediately switches back on. */
static struct {
    unsigned run;
    ReportSample sample;
    int result;
} job;
// The worker only ever records a fixed operation name and numeric result.
// The local file holds one line, overwritten on each delivery attempt.
static const char *phase;
static int response;
static void delivery_result(const char *step, int code)
{
#ifdef __PROSPERO__
    FILE *file = fopen("/data/mkdd/delivery.log", "w");
    if (file) {
        fprintf(file, "%s %d\n", step, code);
        fclose(file);
    }
#else
    (void)step;
    (void)code;
#endif
}

static _Atomic bool busy;
static _Atomic unsigned run;
static uint64_t enabled_since, next_due;

static uint64_t time_ms(void)
{
    struct timespec t = {0};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint64_t)t.tv_sec * 1000u + (uint64_t)t.tv_nsec / 1000000u;
}

static bool ready(int fd, short events, uint64_t deadline)
{
    while (job.run == run) {
        uint64_t now = time_ms();
        if (now >= deadline) break;
        int ms = deadline - now > 100 ? 100 : (int)(deadline - now);
        struct pollfd p = { .fd = fd, .events = events };
        int rc = poll(&p, 1, ms);
        if (rc > 0) return (p.revents & events) && job.run == run;
        if (rc < 0 && errno != EINTR) break;
    }
    return false;
}

static int open_socket(int type)
{
    phase = "socket";
    // The PS5 sandbox can deny fcntl on a valid network socket.
    // Request nonblocking at creation, otherwise use socket timeouts.
    int fd;
#ifdef SOCK_NONBLOCK
    fd = socket(AF_INET, type | SOCK_NONBLOCK, 0);
    if (fd>=0) return fd;
#endif
    fd=socket(AF_INET,type,0);
    if (fd<0) return -1;
    phase="socket timeout";
    struct timeval wait = { .tv_sec = type==SOCK_DGRAM ? 1 : 3 };
    if (setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait)<0 ||
        setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait)<0) {
        close(fd);
        return -1;
    }
    return fd;
}

#if defined(MKDD_REPORTS_LOOPBACK)
/* POSIX integration test build. Can only reach a listener on this machine. */
extern uint16_t reports_test_port;
static bool endpoint(ReportEndpoint *dest, struct in_addr *ip)
{
    *dest = (ReportEndpoint){ "127.0.0.1", reports_test_port };
    ip->s_addr = htonl(INADDR_LOOPBACK);
    return dest->port != 0;
}
#else
static bool endpoint(ReportEndpoint *dest, struct in_addr *ip)
{
    *dest = (ReportEndpoint){ REPORT_DEFAULT_SERVER, 80 };
    phase = "settings";
    FILE *f = fopen("/data/mkdd/telemetry-server.txt", "rb");
    if (f) {
        char text[160];
        size_t n = fread(text, 1, sizeof text, f);
        bool ok = n < sizeof text && !ferror(f) && report_endpoint(dest, text, n);
        fclose(f);
        if (!ok) return false;
    } else if (errno != ENOENT) {
        return false;
    }
    if (inet_pton(AF_INET, dest->host, ip) == 1) return ip->s_addr != 0;

    uint16_t id;
    if (!random_bytes(&id, sizeof id)) return false;
    uint8_t query[512], reply[512];
    size_t n = report_dns_query(query, dest->host, id);
    if (!n || job.run != run) return false;
    int fd = open_socket(SOCK_DGRAM);
    if (fd < 0) return false;
    struct sockaddr_in dns = { .sin_family = AF_INET, .sin_port = htons(53) };
    ip->s_addr = 0;
    phase = "DNS";
    if (inet_pton(AF_INET, "1.1.1.1", &dns.sin_addr) == 1 &&
        connect(fd, (struct sockaddr *)&dns, sizeof dns) == 0 && job.run == run &&
        send(fd, query, n, MSG_NOSIGNAL) == (ssize_t)n &&
        ready(fd, POLLIN, time_ms() + 1500)) {
        ssize_t got = recv(fd, reply, sizeof reply, 0);
        if (got > 0) ip->s_addr = report_dns_answer(query, n, reply, (size_t)got);
    }
    close(fd);
    return ip->s_addr != 0;
}
#endif

/* Only the HTTP status is read. Server replies cannot cause another request,
 * a redirect, a screenshot, a file upload, or a change in report frequency. */
static bool exchange(int fd, struct sockaddr_in *addr, const char *p, size_t n)
{
    uint64_t deadline = time_ms() + 3500;
    if (job.run != run) return false;
    phase = "connect";
    if (connect(fd, (struct sockaddr *)addr, sizeof *addr) != 0) {
        int err = 0;
        socklen_t len = sizeof err;
        if (errno != EINPROGRESS || !ready(fd, POLLOUT, deadline) ||
            getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) || err) return false;
    }
    phase = "send";
    while (n) {
        if (!ready(fd, POLLOUT, deadline)) return false;
        ssize_t sent = send(fd, p, n, MSG_NOSIGNAL);
        if (sent < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (sent <= 0) return false;
        n -= (size_t)sent;
        p += sent;
    }
    phase = "read response";
    char reply[13];
    size_t got = 0;
    while (got < sizeof reply) {
        if (!ready(fd, POLLIN, deadline)) return false;
        ssize_t count = recv(fd, reply + got, sizeof reply - got, 0);
        if (count < 0 && (errno == EAGAIN || errno == EINTR)) continue;
        if (count <= 0) return false;
        got += (size_t)count;
    }
    phase = "HTTP";
    if (!memcmp(reply, "HTTP/1.", 7) && reply[9]>='1' && reply[9]<='5' &&
        reply[10]>='0' && reply[10]<='9' && reply[11]>='0' && reply[11]<='9')
        response=(reply[9]-'0')*100+(reply[10]-'0')*10+reply[11]-'0';
    return report_http_ok(reply, got);
}

static bool post(void)
{
    phase = "session random";
    response = 0;
    static unsigned token_run;
    static uint8_t tokens[32];
    if (token_run != job.run) {
        if (!random_bytes(tokens, sizeof tokens)) return false;
        token_run = job.run;
    }
    ReportEndpoint dest;
    struct sockaddr_in addr = { .sin_family = AF_INET };
    if (job.run != run || !endpoint(&dest, &addr.sin_addr)) return false;
    addr.sin_port = htons(dest.port);
    char body[512], request[1024];
    phase = "encode";
    size_t size = report_json(body, sizeof body, job.sample, tokens);
    if (!size) return false;
    int n = snprintf(request, sizeof request,
        "POST /api/v1/ingest HTTP/1.1\r\nHost: %s:%u\r\n"
        "User-Agent: " REPORT_PROJECT "/" REPORT_VERSION "\r\n"
        "Content-Type: application/json\r\nContent-Length: %u\r\n"
        "Connection: close\r\n\r\n%s", dest.host, (unsigned)dest.port, (unsigned)size, body);
    if (n <= 0 || (size_t)n >= sizeof request) return false;
    int fd = open_socket(SOCK_STREAM);
    if (fd < 0) return false;
    bool ok = exchange(fd, &addr, request, (size_t)n);
    close(fd);
    return ok;
}

static void *worker(void *unused)
{
    (void)unused;
    job.result = post() ? REPORTS_DELIVERED : REPORTS_FAILED;
    if (job.run == run) delivery_result(phase, response ? response : errno);
    busy = false;
    return NULL;
}

void reports_shutdown(void)
{
    if (status != REPORTS_OFF) ++run;
    status = REPORTS_OFF;
}

void reports_tick(bool enabled, uint64_t now_us, unsigned fps, unsigned height,
                  unsigned pad_mask, uint32_t pc, int boot_status)
{
    if (!enabled) {
        reports_shutdown();
        return;
    }
    if (status == REPORTS_OFF) {
        ++run;
        status = REPORTS_PENDING;
        enabled_since = now_us;
        next_due = now_us + 5000000;
    }
    if (busy) return;
    if (job.run == run) status = job.result;
    if (now_us < next_due) return;
    next_due = now_us + 60000000;
    job.run = run;
    job.sample = (ReportSample){ (unsigned)((now_us - enabled_since) / 1000000),
                                fps, height, pad_mask, pc, boot_status };
    status = REPORTS_PENDING;
    busy = true;
    pthread_t thread;
    int rc=pthread_create(&thread, NULL, worker, NULL);
    if (rc == 0) {
        pthread_detach(thread);
    } else {
        delivery_result("worker",rc);
        status = job.result = REPORTS_FAILED;
        busy = false;
    }
}

#else

void reports_tick(bool enabled, uint64_t now_us, unsigned fps, unsigned height,
                  unsigned pad_mask, uint32_t pc, int boot_status)
{
    (void)now_us; (void)fps; (void)height; (void)pad_mask; (void)pc; (void)boot_status;
    status = enabled ? REPORTS_OFFLINE : REPORTS_OFF;
}

void reports_shutdown(void)
{
    status = REPORTS_OFF;
}

#endif
