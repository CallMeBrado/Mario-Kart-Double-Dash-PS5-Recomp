/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "reports.h"
#include "reports/wire.h"
#include "reports/dns.h"
#include "reports/control.h"
#include <assert.h>

static void test_payload(void)
{
    uint8_t ids[32] = {0};
    memset(ids + 16, 0xfe, 16);
    ReportSample s = {5, 60, 1080, 0xfffa, 0x80003154, -3};
    char body[512];
    assert(report_json(body, 8, s, ids) == 0);
    size_t n = report_json(body, sizeof body, s, ids);
    assert(n && n == strlen(body));
    assert(!strcmp(body,
        "{\"project\":\"mkdd-ps5\",\"install\":\"00000000000000000000000000000000\","
        "\"session\":\"fefefefefefefefefefefefefefefefe\",\"version\":\"" REPORT_VERSION "\","
        "\"platform\":\"PS5\",\"firmware\":\"\",\"hardware\":\"\",\"state\":\"stopped\","
        "\"detail\":\"60 fps, 1080p, 2 pads\",\"uptime\":5,"
        "\"log\":\"boot=-3 pc=0x80003154 fps=60 render=1080p pads=2\\n\"}"));
    s.boot_status = 1;
    assert(report_json(body, sizeof body, s, ids) && strstr(body, "\"state\":\"loading\""));
    s.boot_status = 2;
    s.render_height = 2160;
    assert(report_json(body, sizeof body, s, ids) && strstr(body, "\"state\":\"in game\""));
    assert(strstr(body, "60 fps, 2160p, 2 pads") && strstr(body, "render=2160p"));
    assert(report_http_ok("HTTP/1.1 204 ", 13));
    assert(!report_http_ok("HTTP/1.1 200", 12));
    assert(!report_http_ok("HTTP/1.1 301 ", 13));
    assert(!report_http_ok("HTTP/1.1 2xx ", 13));
}

static void test_endpoint(void)
{
    ReportEndpoint e;
    const char good[] = "192.168.0.7:8080\r\n";
    assert(report_endpoint(&e, good, sizeof good - 1));
    assert(!strcmp(e.host, "192.168.0.7") && e.port == 8080);
    assert(report_endpoint(&e, REPORT_DEFAULT_SERVER, sizeof REPORT_DEFAULT_SERVER - 1));
    assert(e.port == 80 && !strcmp(e.host, "logs.callmebrado.xyz"));
    const char *bad[] = {"", "server:65536", "server:0", "a:b", "a:", "host:80/x",
        "host\r\nx:80", "a..b", "-x", "x-", ".x", "x.", "http://host", "host:111111111111"};
    for (size_t i = 0; i < sizeof bad / sizeof *bad; ++i)
        assert(!report_endpoint(&e, bad[i], strlen(bad[i])));
    assert(!report_endpoint(&e, "a\0b", 3));
}

static void test_dns(void)
{
    uint8_t query[512], reply[512];
    const uint8_t answer[] = {0xc0, 12, 0, 1, 0, 1, 0, 0, 0, 30, 0, 4, 127, 0, 0, 1};
    size_t q = report_dns_query(query, "local.test", 123);
    assert(q == 28);
    memcpy(reply, query, q);
    reply[2] = 0x81;
    reply[7] = 1;
    memcpy(reply + q, answer, sizeof answer);
    size_t n = q + sizeof answer;
    for (size_t i = 0; i < n; ++i) assert(!report_dns_answer(query, q, reply, i));
    uint32_t ip = report_dns_answer(query, q, reply, n);
    assert(!memcmp(&ip, "\x7f\x00\x00\x01", 4));
    reply[2] |= 2; /* truncated */
    assert(!report_dns_answer(query, q, reply, n));
    reply[2] = 0x81;
    reply[1]++;
    assert(!report_dns_answer(query, q, reply, n));
}

static void test_controls(void)
{
    ReportControl c;
    assert(report_controls(&c," { \"ok\": true, \"shot_interval\":0, \"live\":1,"
                            "\"live_h\":720,\"live_fps\":4,\"interval\":15 } "));
    assert(c.live==1 && c.live_h==720 && c.live_fps==4 && c.interval==15 && !c.shot_interval);
    assert(report_controls(&c,"{\"notice\":\"ignore \\\"live\\\":1\",\"save_request\":54}"));
    assert(c.live==-1 && c.interval==-1);
    const char *bad[]={"{\"live\":1", "{\"live\":1,\"live\":0}", "{\"live\":1}extra",
                       "{\"live\":\"1\"}", "{\"live\":1.1}", "{\"more\":{\"live\":1}}"};
    for (unsigned i=0;i<sizeof bad/sizeof *bad;i++) assert(!report_controls(&c,bad[i]));
}

#ifdef MKDD_REPORTS_LOOPBACK
#include "reports/identity.h"
#include <arpa/inet.h>
#include <poll.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

uint16_t reports_test_port;
char reports_test_identity[512];

static void tick(unsigned second)
{
    reports_tick(true, second * UINT64_C(1000000), 60, 900, 5, 0x80003154, 2);
}

static void wait_for_result(unsigned second, int expected)
{
    for (int i = 0; i < 400 && reports_status() == REPORTS_PENDING; ++i) {
        nanosleep(&(struct timespec){0, 5000000}, NULL);
        tick(second);
    }
    assert(reports_status() == expected);
}

static int receive_report(int server, char ids[90])
{
    struct pollfd wait = { .fd = server, .events = POLLIN };
    assert(poll(&wait, 1, 2000) == 1);
    int client = accept(server, NULL, NULL);
    assert(client >= 0);
    wait.fd = client;
    char req[1024] = {0};
    size_t size = 0;
    for (;;) {
        assert(poll(&wait, 1, 2000) == 1);
        ssize_t n = recv(client, req + size, sizeof req - size - 1, 0);
        assert(n > 0);
        size += (size_t)n;
        if (req[size - 1] == '}') break;
    }
    assert(strstr(req, "POST /api/v1/ingest HTTP/1.1\r\nHost: 127.0.0.1:") == req);
    const char *body = strstr(req, "\r\n\r\n");
    const char *len = strstr(req, "Content-Length:");
    unsigned bytes = 0;
    assert(body && len && sscanf(len, "Content-Length: %u", &bytes) == 1);
    assert(bytes == strlen(body + 4) && strstr(body, "boot=2 pc=0x80003154"));
    const char *id = strstr(body, "\"install\":");
    assert(id && strlen(id) >= 90);
    memcpy(ids, id, 90);
    return client;
}

static void respond(int client,const char *body)
{
    char reply[512];
    int n=snprintf(reply,sizeof reply,"HTTP/1.1 200 OK\r\nConnection: close\r\n"
                   "Content-Length: %zu\r\n\r\n%s",strlen(body),body);
    assert(n>0 && n<(int)sizeof reply && send(client,reply,n,0)==n);
    close(client);
}

static unsigned take_frame(uint64_t now,int w,int h)
{
    int width,height;
    for (int i=0;i<400;i++) {
        reports_tick(true,now,60,900,5,0x80003154,2);
        unsigned ticket=reports_want_frame(&width,&height);
        if (ticket) {
            assert(width==w && height==h && !reports_want_frame(&width,&height));
            return ticket;
        }
        usleep(5000);
    }
    assert(0);
    return 0;
}

static int expect_request(int server,unsigned second,const char *ids,const char *kind)
{
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<400;i++) {
        tick(second);
        if (poll(&p,1,5)==1) break;
    }
    assert(p.revents&POLLIN);
    int client=accept(server,NULL,NULL);
    assert(client>=0);
    p.fd=client;
    char header[512];
    size_t n=0;
    do {
        assert(n+1<sizeof header && poll(&p,1,2000)==1);
        assert(recv(client,header+n,1,0)==1);
        ++n;
    } while (n<4 || memcmp(header+n-4,"\r\n\r\n",4));
    header[n]=0;
    char expected[256],install[33],session[33];
    assert(sscanf(ids,"\"install\":\"%32[0-9a-f]\",\"session\":\"%32[0-9a-f]",install,session)==2);
    unsigned size;
    const char *len=strstr(header,"Content-Length:");
    assert(len && sscanf(len,"Content-Length: %u",&size)==1 && size && size<500000);
    unsigned char *body=calloc(1,size+1);
    assert(body);
    size_t used=0;
    while (used<size) {
        assert(poll(&p,1,2000)==1);
        ssize_t got=recv(client,body+used,size-used,0);
        assert(got>0);
        used+=(size_t)got;
    }
    if (!strcmp(kind,"poll")) {
        assert(strstr(header,"POST /api/v1/poll HTTP/1.1\r\n")==header);
        snprintf(expected,sizeof expected,"{\"project\":\"mkdd-ps5\",\"install\":\"%s\","
                                         "\"session\":\"%s\"}",install,session);
        assert(size==strlen(expected) && !memcmp(body,expected,size));
    } else {
        int live=!strcmp(kind,"live");
        snprintf(expected,sizeof expected,"POST /api/v1/%s?project=mkdd-ps5&install=%s&session=%s"
               "&width=%u&height=%u&format=%s HTTP/1.1\r\n",kind,install,session,
               480,270,live ? "jpeg" : "rgb24");
        assert(strstr(header,expected)==header);
        if (live) {
            assert(strstr(header,"Content-Type: image/jpeg\r\n"));
            assert(size>4 && !memcmp(body,"\xff\xd8",2) && !memcmp(body+size-2,"\xff\xd9",2));
        } else {
            assert(strstr(header,"Content-Type: application/octet-stream\r\n"));
            assert(size==480*270*3);
            for (unsigned j=0;j<size;j++) assert(body[j]==(unsigned char)j);
        }
    }
    free(body);
    return client;
}

static void test_media(int server)
{
    static unsigned char rgb[1280*720*3];
    int w,h;
    char ids[91]={0},other[91]={0};
    struct pollfd p={.fd=server,.events=POLLIN};
    reports_media(true,true);
    tick(300);
    tick(305);
    respond(receive_report(server,ids),"{\"shot_interval\":15}");
    wait_for_result(305,REPORTS_DELIVERED);
    tick(309);
    assert(!reports_want_frame(&w,&h) && !reports_watching());
    unsigned first=take_frame(310000000,480,270);
    for (unsigned i=0;i<480*270*3;i++) rgb[i]=(unsigned char)i;
    reports_give_frame(first,rgb);
    memset(rgb,0,sizeof rgb); // caller can immediately recycle its buffer
    respond(expect_request(server,310,ids,"screenshot"),"{}");
    respond(expect_request(server,310,ids,"poll"),"{\"live\":1,\"live_fps\":99,\"live_h\":135}");
    unsigned live=take_frame(310000000,480,270);
    assert(reports_watching() && live!=first);
    reports_give_frame(first,rgb); // stale completion must not consume a new ticket
    reports_give_frame(live,rgb);
    respond(expect_request(server,310,ids,"live"),"{}");
    for (int i=0;i<20;i++) {
        reports_tick(true,310199999,60,900,5,0x80003154,2);
        assert(!reports_want_frame(&w,&h));
        usleep(1000);
    }
    live=take_frame(310200000,480,270);
    reports_drop_frame(live);
    reports_give_frame(live,rgb);
    tick(313);
    respond(receive_report(server,other),"{\"shot_interval\":0,\"live\":1,\"live_h\":9999}");
    assert(!memcmp(ids,other,90));
    live=take_frame(313000000,1280,720);
    reports_tick(true,314000000,60,900,5,0x80003154,1);
    reports_give_frame(live,rgb);
    assert(!reports_watching() && !reports_want_frame(&w,&h));
    reports_media(true,false);
    tick(325);
    assert(!reports_want_frame(&w,&h) && poll(&p,1,30)==0); // shot_interval=0
    reports_media(true,true);
    respond(expect_request(server,326,ids,"poll"),"{\"live\":5}");
    live=take_frame(326000000,1280,720);
    tick(346);
    assert(!reports_watching());
    reports_give_frame(live,rgb);
    respond(expect_request(server,346,ids,"poll"),"{\"live\":1}");
    live=take_frame(346000000,1280,720);
    reports_media(false,false);
    reports_give_frame(live,rgb);
    tick(347);
    assert(!reports_watching() && !reports_want_frame(&w,&h) && poll(&p,1,30)==0);
    reports_media(false,true);
    respond(expect_request(server,351,ids,"poll"),"{\"live\": 2, \"live_h\": 270}");
    live=take_frame(351000000,480,270);
    reports_give_frame(live,rgb);
    int active=expect_request(server,351,ids,"live");
    // Cancel while the worker is waiting for a reply. Restoring permissions
    // immediately must not resurrect the pending job or renew the lease.
    reports_media(false,false);
    reports_media(true,true);
    struct pollfd wait={.fd=active,.events=POLLIN};
    assert(poll(&wait,1,1000)==1 && recv(active,rgb,1,0)==0);
    close(active);
    tick(352);
    assert(!reports_watching() && !reports_want_frame(&w,&h));
    respond(expect_request(server,356,ids,"poll"),"{\"live\":1}");
    live=take_frame(356000000,1280,720);
    reports_tick(false,356000001,0,0,0,0,0);
    reports_give_frame(live,rgb);
    assert(!reports_watching() && !reports_want_frame(&w,&h) && poll(&p,1,30)==0);
    reports_shutdown();
}

static void test_loopback(void)
{
    char dir[]="build/report-tests-XXXXXX";
    assert(mkdtemp(dir));
    snprintf(reports_test_identity,sizeof reports_test_identity,"%s/report-id.bin",dir);
    int server = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in addr = { .sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    socklen_t len = sizeof addr;
    assert(server >= 0 && bind(server, (struct sockaddr *)&addr, len) == 0);
    assert(getsockname(server, (struct sockaddr *)&addr, &len) == 0 && listen(server, 2) == 0);
    reports_test_port = ntohs(addr.sin_port);
    reports_tick(false, 0, 0, 0, 0, 0, 0);
    tick(0);
    tick(4);
    struct pollfd wait = { .fd = server, .events = POLLIN };
    assert(reports_status() == REPORTS_PENDING && poll(&wait, 1, 50) == 0);
    char first[90], next[90];
    tick(5);
    int client = receive_report(server, first);
    const char ok[] = "HTTP/1.1 200 OK\r\n\r\n{\"interval\":5,\"live\":1}";
    assert(send(client, ok, sizeof ok - 1, 0) == sizeof ok - 1);
    close(client);
    wait_for_result(5, REPORTS_DELIVERED);
    tick(64);
    assert(poll(&wait, 1, 50) == 0);
    tick(65);
    client = receive_report(server, next);
    assert(!memcmp(first, next, sizeof first));
    const char no[] = "HTTP/1.1 403 Forbidden\r\n\r\n";
    assert(send(client, no, sizeof no - 1, 0) == sizeof no - 1);
    close(client);
    wait_for_result(65, REPORTS_FAILED);
    tick(125);
    client = receive_report(server, next);
    reports_tick(false, 126000000, 0, 0, 0, 0, 0);
    assert(reports_status() == REPORTS_OFF);
    wait.fd = client;
    assert(poll(&wait, 1, 1000) == 1 && recv(client, next, 1, 0) == 0);
    close(client);
    tick(127);
    tick(132);
    client = receive_report(server, next);
    assert(!memcmp(first, next, sizeof first));
    close(client);
    wait_for_result(132, REPORTS_FAILED);
    reports_shutdown();
    tick(200);
    tick(205);
    client = receive_report(server, next);
    assert(!memcmp(first, next, sizeof first));
    close(client);
    reports_shutdown();
    test_media(server);
    close(server);
    FILE *f=fopen(reports_test_identity,"wb");
    assert(f && fwrite("bad",1,3,f)==3 && !fclose(f));
    uint8_t ids[32];
    assert(!report_identity(reports_test_identity,ids));
    f=fopen(reports_test_identity,"rb");
    assert(f && fread(ids,1,sizeof ids,f)==3 && !memcmp(ids,"bad",3) && !fclose(f));
    assert(unlink(reports_test_identity)==0 && rmdir(dir)==0);
}
#endif

int main(void)
{
    test_payload();
    test_endpoint();
    test_dns();
    test_controls();
    assert(reports_status() == REPORTS_OFF);
#ifdef MKDD_REPORTS_LOOPBACK
    test_loopback();
#else
    reports_tick(true, 90000000, 60, 1080, 1, 0x80003154, 1);
    assert(reports_status() == REPORTS_OFFLINE);
    reports_media(true,true);
    reports_tick(true, 170000000, 60, 1080, 1, 0x80003154, 2);
    int w,h;
    assert(!reports_want_frame(&w,&h) && !reports_watching());
#endif
    reports_shutdown();
    assert(reports_status() == REPORTS_OFF);
    puts("reports tests passed");
    return 0;
}
