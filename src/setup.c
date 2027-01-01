/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Local ISO and texture pack setup. Uses the port and address discovery approach
 * from CallMeBrado/Pokopia-PS5-Recomp, gfx-bridge/setup_web.c. */
#include "setup.h"
#include "texpack.h"
#include "mods.h"
#include "random_bytes.h"
#include "setup/page.h"
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

/* One listener and one writer. No user-controlled filenames or file reads
 * over HTTP. The UI takes a snapshot instead of waiting for disk or network. */
enum { BLOCK = 256 * 1024, HEAD_LIMIT = 8192 };
typedef struct {
    char path[512], part[512], target[32];
} Destination;

static struct {
    pthread_t thread;
    bool started;
    _Atomic bool stop;
    int listener;
    Destination disc, pack;
    char dir[512],image[512];
    char check[32];
    SetupStatus status;
} server;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

void setup_poll(SetupStatus *out)
{
    pthread_mutex_lock(&lock);
    *out = server.status;
    pthread_mutex_unlock(&lock);
}

static void update(const char *message, uint64_t received, uint64_t total)
{
    pthread_mutex_lock(&lock);
    server.status.received = received;
    server.status.total = total;
    if (message) snprintf(server.status.message, sizeof server.status.message, "%s", message);
    pthread_mutex_unlock(&lock);
}

static int unavailable(const char *message)
{
    update(message, 0, 0);
    pthread_mutex_lock(&lock);
    server.status.failed = 1;
    pthread_mutex_unlock(&lock);
    return 0;
}

static uint64_t milliseconds(void)
{
    struct timespec ts = {0};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static bool pin(char *out)
{
    uint32_t value;
    bool ok = random_bytes(&value, sizeof value);
    if (ok) snprintf(out, 8, "%06u", value % 1000000u);
    return ok;
}

static void address(void)
{
#ifdef __PROSPERO__
    /* Let the kernel choose the source address for the default route.
     * A connected UDP socket sends nothing without a send/write call. */
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) return;
    struct sockaddr_in route = { .sin_family = AF_INET, .sin_port = htons(53) }, local;
    socklen_t len = sizeof local;
    char host[64] = "";
    inet_pton(AF_INET, "192.0.2.1", &route.sin_addr);
    if (!connect(fd, (struct sockaddr *)&route, sizeof route) &&
        !getsockname(fd, (struct sockaddr *)&local, &len) && local.sin_addr.s_addr)
        inet_ntop(AF_INET, &local.sin_addr, host, sizeof host);
    close(fd);
#else
    const char host[] = "127.0.0.1";
#endif
    pthread_mutex_lock(&lock);
    snprintf(server.status.host, sizeof server.status.host, "%s", host);
    pthread_mutex_unlock(&lock);
}

static bool local_peer(uint32_t addr)
{
    uint32_t ip = ntohl(addr);
    return ip >> 24 == 127 || ip >> 24 == 10 || ip >> 20 == 0xac1 ||
           ip >> 16 == 0xc0a8 || ip >> 16 == 0xa9fe;
}

/* Bounded waits allow setup_stop to join even if an uploader stalls. */
static int transfer(int fd, void *ptr, size_t n, bool sending, uint64_t deadline)
{
    while (!server.stop && milliseconds() < deadline) {
        int rc = sending ? send(fd, ptr, n, MSG_NOSIGNAL) : recv(fd, ptr, n, 0);
        if (rc >= 0) return rc;
        if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) break;
        struct pollfd pending = { .fd = fd, .events = sending ? POLLOUT : POLLIN };
        if (poll(&pending, 1, 150) < 0 && errno != EINTR) break;
    }
    return -1;
}

static bool send_text(int fd, const char *text)
{
    uint64_t end = milliseconds() + 3000;
    for (size_t left = strlen(text); left;) {
        int n = transfer(fd, (void *)text, left, true, end);
        if (n <= 0) return false;
        left -= n;
        text += n;
    }
    return true;
}

static void respond(int fd, const char *code, const char *message, bool html)
{
    char head[512];
    snprintf(head, sizeof head,
             "HTTP/1.1 %s\r\nContent-Type: %s; charset=utf-8\r\nContent-Length: %zu\r\n"
             "Cache-Control: no-store\r\nConnection: close\r\nReferrer-Policy: no-referrer\r\n"
             "X-Content-Type-Options: nosniff\r\nX-Frame-Options: DENY\r\n\r\n",
             code, html ? "text/html" : "text/plain", strlen(message));
    if (send_text(fd, head)) send_text(fd, message);
}

static void reply(int fd, const char *code, const char *message)
{
    respond(fd, code, message, false);
}

static void page(int fd, char *buffer)
{
    /* The first request already knows the session type. Keep the PIN out
     * of the page and use the same bundled HTML for both modes. */
    _Static_assert(sizeof setup_page <= BLOCK, "Setup page exceeds transfer buffer");
    memcpy(buffer, setup_page, sizeof setup_page);
    if (server.status.pack_only) {
        static const char flag[] = "<body data-pack-only=\"0\"";
        char *p = strstr(buffer, flag);
        if (!p) {
            reply(fd, "500 Internal Server Error", "Setup page is incomplete.");
            return;
        }
        p[sizeof flag - 3] = '0'+server.status.pack_only;
    }
    respond(fd, "200 OK", buffer, true);
}

typedef struct {
    char method[8], path[96];
    char mod_name[MOD_NAME];
    uint64_t size;
    size_t buffered;
    bool expect;
} Request;

static bool read_header(int fd, Request *req, char *buffer)
{
    uint64_t end = milliseconds() + 3500;
    size_t used = 0;
    char *body;
    do {
        if (used == HEAD_LIMIT) return false;
        int got = transfer(fd, buffer + used, HEAD_LIMIT - used, false, end);
        if (got <= 0) return false;
        used += got;
        buffer[used] = 0;
        body = strstr(buffer, "\r\n\r\n");
    } while (!body);
    body += 4;
    char version[16], extra;
    char *line = strstr(buffer, "\r\n");
    *line = 0;
    if (sscanf(buffer, "%7s %95s %15s %c", req->method, req->path, version, &extra) != 3 ||
        (strcmp(version, "HTTP/1.1") && strcmp(version, "HTTP/1.0"))) return false;
    bool have_size = false;
    while ((line += 2) < body-2) {
        char *next = strstr(line, "\r\n");
        if (!next) return false;
        *next = 0;
        char *colon = strchr(line, ':');
        if (!colon || colon == line || strcspn(line, " \t") < (size_t)(colon-line)) return false;
        *colon++ = 0;
        while (*colon == ' ' || *colon == '\t') ++colon;
        if (!strcasecmp(line, "Transfer-Encoding")) return false;
        if (!strcasecmp(line,"X-Mod-Name"))
            snprintf(req->mod_name,sizeof req->mod_name,"%.*s",MOD_NAME-1,colon);
        if (!strcasecmp(line, "Expect")) {
            if (strcasecmp(colon, "100-continue")) return false;
            req->expect = true;
        }
        if (!strcasecmp(line, "Content-Length")) {
            if (have_size || *colon < '0' || *colon > '9') return false;
            have_size = true;
            do {
                if (req->size > SETUP_MAX_ISO) return false;
                req->size = req->size * 10 + (*colon++ - '0');
            } while (*colon >= '0' && *colon <= '9');
            while (*colon == ' ' || *colon == '\t') ++colon;
            if (*colon) return false;
        }
        line = next;
    }
    req->buffered = used - (size_t)(body - buffer);
    memmove(buffer, body, req->buffered);
    return req->buffered <= req->size;
}

static bool reject(int fd, const Destination *dst, const char *code, const char *message)
{
    remove(dst->part);
    update(message, 0, 0);
    reply(fd, code, message);
    return false;
}

static int cancelled(void)
{
    return server.stop;
}

static bool upload(int fd, const Request *r, char *buffer, const Destination *dst)
{
    bool pack = dst == &server.pack;
    bool mod = server.status.pack_only==SETUP_MOD;
    if (!r->size || r->size > (pack ? TEXPACK_MAX_ZIP : SETUP_MAX_ISO)) {
        reply(fd, "413 Content Too Large", mod ? "Choose a mod ZIP up to 1,459,978,240 bytes."
                                          : pack ? "Select one texture ZIP up to 1,459,978,240 bytes."
                                                : "Select an uncompressed GameCube ISO up to 1,459,978,240 bytes.");
        return false;
    }
    FILE *file = fopen(dst->part, "wb");
    if (!file) return reject(fd, dst, "507 Insufficient Storage", "Cannot open the temporary file. Check storage.");
    if (r->expect) send_text(fd, "HTTP/1.1 100 Continue\r\n\r\n");
    update(mod ? "Receiving mod" : pack ? "Receiving textures" : "Receiving ISO", 0, r->size);
    uint64_t written = 0;
    int n = (int)r->buffered;
    bool error = false;
    while (!server.stop && written < r->size) {
        uint64_t left = r->size - written;
        if (!n) n = transfer(fd, buffer, left < BLOCK ? left : BLOCK, false, milliseconds() + 30000);
        if (n <= 0) break;
        if (fwrite(buffer, 1, n, file) != (size_t)n) { error = true; break; }
        written += n;
        update(NULL, written, r->size);
        n = 0;
    }
    /* The launch check reads little of the disc. Store all of it before the
     * rename, so a power cut cannot leave gaps in an accepted file. */
    if (!error && written == r->size && (fflush(file) || fsync(fileno(file)))) error = true;
    if (fclose(file) || error)
        return reject(fd, dst, "507 Insufficient Storage", "Write failed. Check free space and retry.");
    if (written != r->size || server.stop)
        return reject(fd, dst, "400 Bad Request", "Transfer interrupted. Select the file again.");
    if (mod) {
        char message[128];
        update("Checking mod files",written,written);
        if (!mods_install(server.dir,server.image,dst->part,r->mod_name,cancelled,message))
            return reject(fd,dst,"422 Unprocessable Content",message);
        remove(dst->part);
        reply(fd,"200 OK",message);
        update(message,0,0);
    } else if (pack) {
        update("Checking textures", written, written);
        int count = texpack_validate_until(dst->part, cancelled);
        if (count <= 0 || server.stop)
            return reject(fd, dst, "422 Unprocessable Content", "Use a valid Dolphin texture ZIP with BC7 DDS or PNG files.");
        if (rename(dst->part, dst->path))
            return reject(fd, dst, "507 Insufficient Storage", "Could not install the pack. Check storage and retry.");
        char message[96];
        snprintf(message, sizeof message, "%d textures installed. %s", count,
                 server.status.pack_only ? "Restart the game to apply." : "Waiting for your ISO.");
        reply(fd, "200 OK", message);
        update(message, 0, 0);
        if (!server.status.pack_only) return false;
    } else {
        update("Checking disc and game data", written, written);
        if (!setup_valid_disc(dst->part) || server.stop)
            return reject(fd, dst, "422 Unprocessable Content", "Use a complete, uncompressed US GM4E01 ISO.");
        /* Never replace a valid game installed outside this session. */
        if (setup_valid_disc(dst->path)) remove(dst->part);
        else if (rename(dst->part, dst->path))
            return reject(fd, dst, "507 Insufficient Storage", "Could not save the ISO. Check storage and retry.");
        reply(fd, "200 OK", "ISO validated. Starting the game.");
        update("Starting game", written, written);
    }
    pthread_mutex_lock(&lock);
    server.status.complete = 1;
    pthread_mutex_unlock(&lock);
    return true;
}

static bool handle(int fd, char *buffer)
{
    Request req = {0};
    if (!read_header(fd, &req, buffer))
        reply(fd, "400 Bad Request", "Invalid request.");
    else if (!strcmp(req.method, "GET") &&
             (!strcmp(req.path, "/") || !strncmp(req.path, "/?key=", 6)))
        page(fd, buffer);
    /* Check a code before the browser starts sending a large request.
     * Closing a socket with unread upload bytes can hide the HTTP error. */
    else if ((!strcmp(req.method, "PUT") && ((server.status.pack_only==SETUP_MOD ?
              !strncmp(req.path,"/mod?",5) : !strncmp(req.path, "/pack?", 6)) ||
              (!server.status.pack_only && !strncmp(req.path, "/iso?", 5)))) ||
             (!strcmp(req.method, "POST") && !strncmp(req.path, "/check?", 7) && !req.size)) {
        if (!strcmp(req.path, server.pack.target)) return upload(fd, &req, buffer, &server.pack);
        if (!strcmp(req.path, server.disc.target)) return upload(fd, &req, buffer, &server.disc);
        if (!strcmp(req.path, server.check)) reply(fd, "200 OK", "Code accepted.");
        else {
            reply(fd, "403 Forbidden", "Check the six-digit code shown on the console.");
            poll(NULL, 0, 300);
        }
    } else
        reply(fd, "404 Not Found", "Open the address shown on the console.");
    return false;
}

/* Closing with unread upload bytes resets the connection, and the browser can
 * lose the reply. Finish sending, then discard what is still on its way. */
static void finish(int fd, char *buffer)
{
    if (shutdown(fd, SHUT_WR)) return;
    uint64_t end = milliseconds() + 2000;
    while (transfer(fd, buffer, BLOCK, false, end) > 0) {}
}

static void *serve(void *unused)
{
    (void)unused;
    char *buffer = malloc(BLOCK);
    if (!buffer) unavailable("Out of memory. Restart setup.");
    uint64_t refresh = milliseconds() + 3000;
    while (buffer && !server.stop) {
        if (milliseconds() >= refresh) {
            address();
            refresh = milliseconds() + 3000;
        }
        struct pollfd pending = { .fd = server.listener, .events = POLLIN };
        int rc = poll(&pending, 1, 200);
        if (!rc || (rc < 0 && errno == EINTR)) continue;
        if (rc < 0 || !(pending.revents & POLLIN)) {
            unavailable("Lost network access. Restart setup.");
            break;
        }
        struct sockaddr_in peer = {0};
        socklen_t len = sizeof peer;
        int fd = accept(server.listener, (struct sockaddr *)&peer, &len);
        if (fd < 0) continue;
        // Use socket timeouts on accepted connections too. PS5 can deny
        // F_GETFL and F_SETFL even when accept() succeeds.
        struct timeval wait = { .tv_usec = 150000 };
        bool usable = local_peer(peer.sin_addr.s_addr) &&
                      !setsockopt(fd,SOL_SOCKET,SO_RCVTIMEO,&wait,sizeof wait) &&
                      !setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&wait,sizeof wait);
        bool ready = usable && handle(fd,buffer);
        if (usable && !ready) finish(fd,buffer);
        close(fd);
        if (ready) break;
    }
    close(server.listener);
    free(buffer);
    return NULL;
}

static bool destination(Destination *dst, const char *dir, const char *name)
{
    int len = snprintf(dst->part, sizeof dst->part, "%s/%s.part", dir, name);
    if (len <= 0 || len >= (int)sizeof dst->part) return false;
    snprintf(dst->path, sizeof dst->path, "%s/%s", dir, name);
    return true;
}

void setup_discard_partial(const char *data_dir)
{
    Destination file;
    if (destination(&file, data_dir, "game.iso")) remove(file.part);
    if (destination(&file, data_dir, "textures.zip")) remove(file.part);
    if (destination(&file, data_dir, "mod.zip")) remove(file.part);
    mods_discard_partial(data_dir);
}

static int start(const char *data_dir, int pack_only,const char *disc)
{
    setup_stop();
    server.status = (SetupStatus){.pack_only = pack_only};
    server.stop = false;
    bool mod=pack_only==SETUP_MOD;
    if (!destination(&server.disc, data_dir, "game.iso") ||
        !destination(&server.pack, data_dir, mod ? "mod.zip" : "textures.zip") ||
        (mod && (!disc || strlen(disc)>=sizeof server.image)))
        return unavailable("Invalid game directory.");
    if (mod) {
        strcpy(server.dir,data_dir);
        strcpy(server.image,disc);
    }
    if (!pack_only && setup_valid_disc(server.disc.path)) {
        server.status.complete = 1;
        return 1;
    }
    if (!pin(server.status.key)) return unavailable("Could not create a setup code.");
    snprintf(server.disc.target, sizeof server.disc.target, "/iso?key=%s", server.status.key);
    snprintf(server.pack.target, sizeof server.pack.target, mod ? "/mod?key=%s" : "/pack?key=%s", server.status.key);
    snprintf(server.check, sizeof server.check, "/check?key=%s", server.status.key);
    for (unsigned port = 8080; port < 8090; ++port) {
        int fd = socket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0) break;
        int on = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
        struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(port) };
#ifndef __PROSPERO__
        at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
#endif
        if (bind(fd, (struct sockaddr *)&at, sizeof at) || listen(fd, 4)) {
            close(fd);
            continue;
        }
        server.listener = fd;
        server.status.port = port;
        address();
        update(mod ? "Waiting for a mod ZIP" : pack_only ? "Waiting for a texture pack" : "Waiting for a disc image", 0, 0);
        if (pthread_create(&server.thread, NULL, serve, NULL)) {
            close(fd);
            break;
        }
        server.started = true;
        return 1;
    }
    return unavailable("Setup could not start. Check the network and retry.");
}

int setup_start(const char *data_dir)
{
    return start(data_dir, SETUP_DISC,NULL);
}

int setup_start_pack(const char *data_dir)
{
    return start(data_dir, SETUP_TEXTURES,NULL);
}

int setup_start_mod(const char *data_dir,const char *disc)
{
    return start(data_dir, SETUP_MOD,disc);
}

void setup_stop(void)
{
    if (!server.started) return;
    server.stop = true;
    pthread_join(server.thread, NULL);
    server.started = false;
}
