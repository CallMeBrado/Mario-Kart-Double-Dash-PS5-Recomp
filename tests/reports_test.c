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
    ReportSample s = {5, 60, 1080, 0xfffa, 0x80003154, -3, false, (ReportDiagnostics){0}};
    const ReportConsole console = {"7.20", "soc 100-000000575"};
    char body[REPORT_BODY];
    assert(report_json(body, 8, &s, ids, &console) == 0);
    size_t n = report_json(body, sizeof body, &s, ids, &console);
    assert(n && n == strlen(body));
    assert(!strcmp(body,
        "{\"project\":\"mkdd-ps5\",\"install\":\"00000000000000000000000000000000\","
        "\"session\":\"fefefefefefefefefefefefefefefefe\",\"version\":\"" REPORT_VERSION "\","
        "\"platform\":\"PS5\",\"firmware\":\"7.20\",\"hardware\":\"soc 100-000000575\",\"state\":\"stopped\","
        "\"detail\":\"60 fps, 1080p, 2 pads\",\"uptime\":5,"
        "\"diag\":{\"stage\":\"\",\"fps\":0.0,\"target\":0,\"low_fps\":0,\"stalls\":0,\"errors\":0,"
        "\"slow\":false,\"stalled\":false,\"stalled_seconds\":0,\"last_issue\":\"\"},"
        "\"log\":\"boot=-3 pc=0x80003154 fps=60 render=1080p pads=2\\n\"}"));
    s.boot_status = 1;
    assert(report_json(body, sizeof body, &s, ids, &console) && strstr(body, "\"state\":\"loading\""));
    s.boot_status = 2;
    s.render_height = 2160;
    assert(report_json(body, sizeof body, &s, ids, &console) && strstr(body, "\"state\":\"in game\""));
    assert(strstr(body, "60 fps, 2160p, 2 pads") && strstr(body, "render=2160p"));
    assert(report_http_ok("HTTP/1.1 204 ", 13));
    assert(!report_http_ok("HTTP/1.1 200", 12));
    assert(!report_http_ok("HTTP/1.1 301 ", 13));
    assert(!report_http_ok("HTTP/1.1 2xx ", 13));
}

static void test_console(void)
{
    ReportConsole c;
    report_describe(&c, " 7.20 ", 0x07200001, "100-000000575   ");
    assert(!strcmp(c.firmware, "7.20") && !strcmp(c.hardware, "soc 100-000000575"));
    report_describe(&c, "  ", 0x07200001, "");
    assert(!strcmp(c.firmware, "7.20") && !c.hardware[0]);
    report_describe(&c, "", 0, " ");
    assert(!c.firmware[0] && !c.hardware[0]);
    report_describe(&c, "a\"\\\n\x80", 0, "b\",\"x\":\"");
    assert(!strcmp(c.firmware, "a????") && !strcmp(c.hardware, "soc b?,?x?:?"));
    /* The longest values still fit in the report buffer. */
    char longest[101] = {0};
    memset(longest, 'x', 100);
    report_describe(&c, longest, 0, longest);
    assert(strlen(c.firmware) == 31 && strlen(c.hardware) == 67);
    const uint8_t ids[32] = {0};
    ReportSample s = {UINT32_MAX, UINT32_MAX, UINT32_MAX, 15, UINT32_MAX, INT32_MIN, false, (ReportDiagnostics){0}};
    s.diag.fps10 = s.diag.target = s.diag.low = s.diag.freezes = s.diag.errors = s.diag.still = UINT32_MAX;
    memset(s.diag.stage, 's', sizeof s.diag.stage - 1);
    memset(s.diag.issue, 'i', sizeof s.diag.issue - 1);
    memset(s.diag.alerts, 'a', sizeof s.diag.alerts - 1);
    char body[REPORT_BODY];
    assert(report_json(body, sizeof body, &s, ids, &c));
#ifndef __PROSPERO__
    report_console(&c);
    assert(!c.firmware[0] && !c.hardware[0]);
#endif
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
    assert(report_controls(&c," { \"ok\": true, \"shot_interval\":0, \"interval\":15 } "));
    assert(c.interval==15 && !c.shot_interval);
    assert(report_controls(&c,"{\"notice\":\"ignore \\\"shot_interval\\\":1\",\"save_request\":54}"));
    assert(c.shot_interval==-1 && c.interval==-1);
    const char *bad[]={"{\"interval\":1", "{\"interval\":1,\"interval\":0}", "{\"shot_interval\":1}extra",
                       "{\"interval\":\"1\"}", "{\"shot_interval\":1.1}", "{\"more\":{\"interval\":1}}"};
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
char reports_test_identity[512], reports_test_crash[512];
static char newest[REPORT_BODY]; /* the body of the last report received */

/* The game draws, unless a test counts its frames. */
static unsigned drawn;
static bool counted;
static void tick(unsigned second)
{
    if (!counted) reports_game(++drawn, 0, "");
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
    char req[REPORT_BODY + 512] = {0};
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
    strcpy(newest, body + 4);
    return client;
}

/* A relaunch keeps the installation ID and starts another session. */
static void expect_relaunch(const char before[90],const char after[90])
{
    enum { INSTALL=11, SESSION=56, HEX=32 };
    assert(!memcmp(before,"\"install\":\"",INSTALL) && !memcmp(before+44,",\"session\":\"",12));
    assert(!memcmp(before,after,SESSION));
    assert(memcmp(before+SESSION,after+SESSION,HEX));
    uint8_t saved[32];
    char ids[64];
    assert(report_identity(reports_test_identity,saved));
    report_ids(ids,saved);
    assert(!memcmp(after+INSTALL,ids,HEX) && memcmp(after+SESSION,ids+HEX,HEX));
}

static void respond_code(int client,int code,const char *body)
{
    char reply[4096];
    int n=snprintf(reply,sizeof reply,"HTTP/1.1 %d Test\r\nConnection: close\r\n"
                   "Content-Length: %zu\r\n\r\n%s",code,strlen(body),body);
    assert(n>0 && n<(int)sizeof reply && send(client,reply,n,0)==n);
    close(client);
}

static void respond(int client,const char *body) { respond_code(client,200,body); }

/* Only the game and its version. No IDs. */
static int receive_check(int server,unsigned second)
{
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<400 && poll(&p,1,5)!=1;i++) tick(second);
    assert(p.revents&POLLIN);
    int client=accept(server,NULL,NULL);
    assert(client>=0);
    char request[1024]={0};
    size_t size=0;
    p.fd=client;
    do {
        assert(poll(&p,1,2000)==1);
        ssize_t n=recv(client,request+size,sizeof request-size-1,0);
        assert(n>0);
        size+=(size_t)n;
    } while (request[size-1]!='}');
    assert(strstr(request,"POST /api/v1/release HTTP/1.1\r\nHost: 127.0.0.1:")==request);
    const char *body=strstr(request,"\r\n\r\n");
    assert(body && !strcmp(body+4,"{\"project\":\"mkdd-ps5\",\"version\":\"" REPORT_VERSION "\"}"));
    return client;
}

static void answer_check(int server,unsigned second,int code,const char *body,int state)
{
    respond_code(receive_check(server,second),code,body);
    for (int i=0;i<400 && reports_update()->state!=state;i++) {
        usleep(5000);
        tick(second);
    }
    assert(reports_update()->state==state);
}

static void ingest(int server,unsigned second,const char *body)
{
    char ids[90];
    tick(second);
    respond(receive_report(server,ids),body);
    wait_for_result(second,REPORTS_DELIVERED);
}

static void no_traffic(int server,unsigned second)
{
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<10;i++) {
        tick(second);
        assert(poll(&p,1,5)==0);
    }
}

static const char current[]="{\"ok\":true,\"update\":0,\"latest\":\"2.10.0\",\"notes\":\"\"}";

static void test_updates(int server)
{
    const ReportUpdate *u=reports_update();
    const char *quiet="{\"interval\":900,\"shot_interval\":0}";
    assert(u->state==UPDATE_OFF);
    reports_screenshots(true);
    tick(0);
    assert(u->state==UPDATE_CHECKING);
    ingest(server,5,quiet);
    no_traffic(server,19);
    answer_check(server,20,200,"{\"ok\": true, \"update\": 1, \"latest\": \"2.10.0\", "
                 "\"notes\": \"- One \\\"two\\\"\\n- caf\\u00e9 \\\\ \\ttab\"}",UPDATE_AVAILABLE);
    assert(!strcmp(u->latest,"2.10.0") && !strcmp(u->notes,"- One \"two\"\n- caf? \\  tab"));
    /* Asking again too soon changes nothing. */
    reports_check_update();
    assert(u->state==UPDATE_AVAILABLE);
    no_traffic(server,29);
    ingest(server,905,quiet);
    ingest(server,1805,quiet);
    no_traffic(server,1819);
    /* A background failure keeps the answer and is retried in two minutes. */
    answer_check(server,1820,500,"{}",UPDATE_AVAILABLE);
    no_traffic(server,1821);
    assert(u->state==UPDATE_AVAILABLE);
    no_traffic(server,1939);
    answer_check(server,1941,200,current,UPDATE_CURRENT);
    assert(reports_status()==REPORTS_DELIVERED);
    static const struct { int code; const char *body; int state; } answers[]={
        {503,"{\"error\": \"not checked yet\"}",UPDATE_UNLISTED},
        {503,"<html>",UPDATE_FAILED},
        {200,"{\"ok\":true,\"update\":1}",UPDATE_FAILED},
        {200,"{\"latest\":\"3\",\"update\":\"1\"}",UPDATE_FAILED},
        {400,"{\"error\":\"bad project\"}",UPDATE_FAILED},
        {200,current,UPDATE_CURRENT},
    };
    for (unsigned i=0;i<sizeof answers/sizeof answers[0];i++) {
        unsigned second=1952+11*i;
        tick(second);
        reports_check_update();
        assert(u->state==UPDATE_CHECKING);
        answer_check(server,second,answers[i].code,answers[i].body,answers[i].state);
    }
    /* Turning logs off cancels a check in progress. */
    tick(2100);
    reports_check_update();
    int client=receive_check(server,2100);
    reports_tick(false,2101*UINT64_C(1000000),0,0,0,0,0);
    assert(u->state==UPDATE_OFF);
    char byte;
    struct pollfd p={.fd=client,.events=POLLIN};
    assert(poll(&p,1,1000)==1 && recv(client,&byte,1,0)==0);
    close(client);
    reports_check_update();
    assert(u->state==UPDATE_OFF);
    reports_shutdown();
}

static void test_notices(int server)
{
    char text[128]="";
    const char *first="{\"ok\": true, \"interval\": 5, \"notice_id\": 1001002003, "
                      "\"notice\": \"Say \\\"hi\\\"\\nnow \\u2019\"}";
    assert(!reports_notice(text,sizeof text));
    reports_screenshots(false);
    reports_screenshots(true);
    tick(0);
    ingest(server,5,"{\"interval\":5,\"shot_interval\":0}");
    reports_check_update();
    answer_check(server,6,200,current,UPDATE_CURRENT);
    /* It waits until the display takes it, then never repeats in this run. */
    ingest(server,10,first);
    ingest(server,15,first);
    assert(reports_notice(text,sizeof text) && !strcmp(text,"Say \"hi\" now ?"));
    ingest(server,20,first);
    assert(!reports_notice(text,sizeof text));
    ingest(server,25,"{\"interval\":5,\"notice_id\":7,\"notice\":\"Next\"}");
    assert(reports_notice(text,sizeof text) && !strcmp(text,"Next"));
    /* A malformed notice is ignored and leaves the timing in charge. */
    static const char *const bad[]={
        "{\"interval\":5,\"notice_id\":0,\"notice\":\"zero\"}", "{\"interval\":5,\"notice_id\":8}",
        "{\"interval\":5,\"notice\":\"no id\"}", "{\"interval\":5,\"notice_id\":9,\"notice\":null}",
        "{\"interval\":5,\"notice_id\":\"9\",\"notice\":\"text id\"}",
        "{\"interval\":5,\"notice_id\":9,\"notice\":\"a\",\"notice\":\"b\"}",
    };
    unsigned second=30;
    for (unsigned i=0;i<sizeof bad/sizeof bad[0];i++,second+=5) {
        ingest(server,second,bad[i]);
        assert(!reports_notice(text,sizeof text));
    }
    /* Text inside a notice cannot change the timing, and long text is cut. */
    char longest[600];
    snprintf(longest,sizeof longest,"{\"interval\":5,\"notice_id\":11,\"notice\":\"\\\",\\\"interval\\\":900%0300d\"}",0);
    ingest(server,second,longest);
    ingest(server,second+5,longest);
    assert(reports_notice(text,sizeof text) && strlen(text)==127 && !strncmp(text,"\",\"interval\":9",14));
    /* Switching logs off drops a waiting notice. A relaunch shows it again. */
    ingest(server,second+10,"{\"interval\":5,\"notice_id\":12,\"notice\":\"Wait\"}");
    reports_tick(false,(second+11)*UINT64_C(1000000),0,0,0,0,0);
    assert(!reports_notice(text,sizeof text));
    reports_shutdown();
    tick(0);
    ingest(server,5,first);
    assert(reports_notice(text,sizeof text) && !strncmp(text,"Say",3));
    reports_shutdown();
}

static unsigned char *buffer;
static int picture_w, picture_h;

static unsigned take_frame(uint64_t now)
{
    for (int i=0;i<400;i++) {
        reports_tick(true,now,60,900,5,0x80003154,2);
        unsigned ticket=reports_want_frame(&buffer,&picture_w,&picture_h);
        if (ticket) {
            assert(!reports_want_frame(&buffer,&picture_w,&picture_h));
            return ticket;
        }
        usleep(5000);
    }
    assert(0);
    return 0;
}

static int expect_screenshot(int server,unsigned second,const char *ids)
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
    snprintf(expected,sizeof expected,"POST /api/v1/screenshot?project=mkdd-ps5&install=%s&session=%s"
             "&width=480&height=270&format=rgb24 HTTP/1.1\r\n",install,session);
    assert(strstr(header,expected)==header);
    assert(strstr(header,"Content-Type: application/octet-stream\r\n"));
    assert(size==480*270*3);
    for (unsigned j=0;j<size;j++) assert(body[j]==(unsigned char)j);
    free(body);
    return client;
}

static void test_screenshots(int server)
{
    unsigned char *none;
    char byte;
    int w,h;
    char ids[91]={0},other[91]={0};
    struct pollfd p={.fd=server,.events=POLLIN};
    reports_screenshots(true);
    tick(300);
    tick(305);
    respond(receive_report(server,ids),"{\"shot_interval\":15,\"unknown\":1}");
    wait_for_result(305,REPORTS_DELIVERED);
    /* Get the first update check out of the way of the exact counts below. */
    reports_check_update();
    answer_check(server,306,200,current,UPDATE_CURRENT);
    tick(309);
    assert(!reports_want_frame(&none,&w,&h));
    unsigned first=take_frame(310000000);
    assert(picture_w==REPORT_SHOT_W && picture_h==REPORT_SHOT_H);
    for (unsigned i=0;i<REPORT_SHOT_BYTES;i++) buffer[i]=(unsigned char)i;
    reports_give_frame(first);
    respond(expect_screenshot(server,310,ids),"{\"shot_interval\":0}");
    // Screenshot replies carry no controls. Nothing can request a second
    // image or generate extra network traffic before the scheduled time.
    for (unsigned i=311;i<325;i++) {
        tick(i);
        assert(!reports_want_frame(&none,&w,&h) && poll(&p,1,5)==0);
    }
    unsigned expired=take_frame(325000000);
    tick(327);
    reports_give_frame(expired);
    assert(poll(&p,1,30)==0);
    unsigned next=take_frame(340000000);
    assert(next!=expired);
    reports_give_frame(expired);
    assert(picture_w==REPORT_SHOT_W && picture_h==REPORT_SHOT_H);
    for (unsigned i=0;i<REPORT_SHOT_BYTES;i++) buffer[i]=(unsigned char)i;
    reports_give_frame(next);
    int active=expect_screenshot(server,340,ids);
    reports_screenshots(false);
    reports_screenshots(true);
    struct pollfd wait={.fd=active,.events=POLLIN};
    assert(poll(&wait,1,1000)==1 && recv(active,&byte,1,0)==0);
    close(active);

    unsigned paused=take_frame(355000000);
    reports_tick(true,356000000,60,900,5,0x80003154,1);
    reports_give_frame(paused);
    assert(!reports_want_frame(&none,&w,&h) && poll(&p,1,30)==0);
    tick(365);
    respond(receive_report(server,other),"{\"shot_interval\":0,\"interval\":30}");
    wait_for_result(365,REPORTS_DELIVERED);
    assert(!memcmp(ids,other,90));
    tick(394);
    assert(!reports_want_frame(&none,&w,&h) && poll(&p,1,30)==0);
    tick(395);
    respond(receive_report(server,other),"{\"shot_interval\":15}");
    wait_for_result(395,REPORTS_DELIVERED);
    unsigned disabled=take_frame(395000000);
    reports_screenshots(false);
    reports_give_frame(disabled);
    tick(410);
    assert(!reports_want_frame(&none,&w,&h) && poll(&p,1,30)==0);
    reports_screenshots(true);
    unsigned dropped=take_frame(410000000);
    reports_drop_frame(dropped);
    reports_give_frame(dropped);
    tick(425);
    respond(receive_report(server,other),"{\"shot_interval\":15}");
    wait_for_result(425,REPORTS_DELIVERED);
    unsigned last=take_frame(425000000);
    reports_tick(false,425000001,0,0,0,0,0);
    reports_give_frame(last);
    assert(!reports_want_frame(&none,&w,&h) && poll(&p,1,30)==0);
    reports_shutdown();
}

/* Take one request of any kind and return its first line and body size. */
static int receive_any(int server,uint64_t now,char line[256],unsigned *size,unsigned char start[2])
{
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<400 && poll(&p,1,5)!=1;i++) reports_tick(true,now,60,900,5,0x80003154,2);
    assert(p.revents&POLLIN);
    int client=accept(server,NULL,NULL);
    assert(client>=0);
    p.fd=client;
    char head[512];
    size_t n=0;
    do {
        assert(n+1<sizeof head && poll(&p,1,2000)==1 && recv(client,head+n,1,0)==1);
        ++n;
    } while (n<4 || memcmp(head+n-4,"\r\n\r\n",4));
    head[n]=0;
    const char *length=strstr(head,"Content-Length:");
    assert(length && sscanf(length,"Content-Length: %u",size)==1);
    snprintf(line,256,"%.*s",(int)strcspn(head,"\r"),head);
    for (unsigned used=0;used<*size;) {
        unsigned char part[4096];
        assert(poll(&p,1,2000)==1);
        ssize_t got=recv(client,part,sizeof part,0);
        assert(got>0);
        if (!used) memcpy(start,part,2);
        used+=(unsigned)got;
    }
    return client;
}

/* Submit the next picture and check what arrives. The caller answers. */
static int live_picture(int server,uint64_t now,int width,int height)
{
    char line[256],size[48];
    unsigned bytes=0;
    unsigned char start[2]={0};
    unsigned ticket=take_frame(now);
    assert(picture_w==width && picture_h==height);
    for (int i=0;i<width*height*3;i++) buffer[i]=(unsigned char)(i/3%width*255/width);
    reports_give_frame(ticket);
    int client=receive_any(server,now,line,&bytes,start);
    snprintf(size,sizeof size,"&width=%d&height=%d&format=jpeg ",width,height);
    assert(strstr(line,"POST /api/v1/live?project=mkdd-ps5&install=")==line && strstr(line,size));
    assert(bytes>600 && bytes<(unsigned)(width*height) && start[0]==0xff && start[1]==0xd8);
    return client;
}

/* Read the last reply without asking for the next picture. */
static void rest(int server,uint64_t now)
{
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<10;i++) {
        reports_tick(true,now,60,900,5,0x80003154,2);
        assert(!poll(&p,1,5));
    }
}

/* A shorter interval counts from the last screenshot. It must not wait for
 * the one planned at the old interval. */
static void test_shot_interval(int server)
{
    unsigned char *none;
    int w,h;
    char ids[91]={0};
    reports_screenshots(true);
    tick(0);
    tick(5);
    respond(receive_report(server,ids),"{\"interval\":30,\"shot_interval\":300}");
    wait_for_result(5,REPORTS_DELIVERED);
    reports_check_update();
    answer_check(server,6,200,current,UPDATE_CURRENT);
    unsigned ticket=take_frame(10000000);
    for (unsigned i=0;i<REPORT_SHOT_BYTES;i++) buffer[i]=(unsigned char)i;
    reports_give_frame(ticket);
    respond(expect_screenshot(server,10,ids),"{}");
    tick(34);
    assert(!reports_want_frame(&none,&w,&h));
    struct pollfd p={.fd=server,.events=POLLIN};
    for (int i=0;i<400;i++) {
        tick(35);
        if (poll(&p,1,5)==1) break;
    }
    respond(receive_report(server,ids),"{\"interval\":900,\"shot_interval\":30}");
    wait_for_result(35,REPORTS_DELIVERED);
    tick(39);
    assert(!reports_want_frame(&none,&w,&h));
    ticket=take_frame(40000000);
    reports_drop_frame(ticket);
    tick(69);
    assert(!reports_want_frame(&none,&w,&h));
    reports_drop_frame(take_frame(70000000));
    reports_shutdown();
}

static void test_live(int server)
{
    const char *on="{\"ok\":true,\"shot_interval\":0,\"live\":1,\"live_fps\":5,\"live_h\":720}";
    const char *light="{\"ok\":true,\"shot_interval\":0,\"live\":1,\"live_fps\":1,\"live_h\":270}";
    const char *off="{\"ok\":true,\"shot_interval\":0}";
    char line[256],ids[91]={0};
    unsigned bytes;
    unsigned char start[2],*none;
    int w,h;
    reports_screenshots(true);
    tick(0);
    ingest(server,5,on);
    /* Not during online play, whatever the server says. */
    no_traffic(server,10);
    assert(!reports_want_frame(&none,&w,&h));
    reports_live_view(true);
    /* The game asks. Only an answer that someone is watching starts it. */
    int client=receive_any(server,UINT64_C(11000000),line,&bytes,start);
    assert(!strcmp(line,"POST /api/v1/poll HTTP/1.1") && bytes==sizeof
        "{'project':'mkdd-ps5','install':'00000000000000000000000000000000','session':'00000000000000000000000000000000'}"-1);
    respond(client,off);
    no_traffic(server,12);
    client=receive_any(server,UINT64_C(16000000),line,&bytes,start);
    assert(!strcmp(line,"POST /api/v1/poll HTTP/1.1"));
    respond(client,on);
    /* Status comes first, then every three seconds. */
    for (int i=0;i<400;i++) {
        struct pollfd p={.fd=server,.events=POLLIN};
        tick(16);
        if (poll(&p,1,5)==1) break;
    }
    respond(receive_report(server,ids),on);
    wait_for_result(16,REPORTS_DELIVERED);
    respond(live_picture(server,16000000,1280,720),on);
    respond(live_picture(server,16200000,1280,720),light);
    rest(server,16200000);
    respond(live_picture(server,17000000,480,270),off);
    rest(server,17000000);
    no_traffic(server,18);
    assert(!reports_want_frame(&none,&w,&h));
    /* Going online stops a picture on its way and nothing follows. */
    client=receive_any(server,UINT64_C(23000000),line,&bytes,start);
    if (strstr(line,"/release")) { /* due at 20 */
        respond(client,current);
        client=receive_any(server,UINT64_C(23000000),line,&bytes,start);
    }
    assert(!strcmp(line,"POST /api/v1/poll HTTP/1.1"));
    respond(client,on);
    client=receive_any(server,UINT64_C(23000000),line,&bytes,start);
    assert(!strcmp(line,"POST /api/v1/ingest HTTP/1.1"));
    respond(client,on);
    client=live_picture(server,23000000,1280,720);
    reports_live_view(false);
    char byte;
    struct pollfd p={.fd=client,.events=POLLIN};
    assert(poll(&p,1,1000)==1 && recv(client,&byte,1,0)==0);
    close(client);
    no_traffic(server,24);
    no_traffic(server,40);
    assert(reports_status()==REPORTS_DELIVERED && !reports_want_frame(&none,&w,&h));
    reports_shutdown();
}

/* Fifteen a second needs the next picture read while the last is sent. */
static void test_fast_live(int server)
{
    const char *on="{\"ok\":true,\"shot_interval\":0,\"live\":1,\"live_fps\":15,\"live_h\":720}";
    char line[256];
    unsigned bytes;
    unsigned char start[2],*none;
    int w,h;
    reports_screenshots(true);
    reports_live_view(true);
    tick(0);
    ingest(server,5,on);
    respond(live_picture(server,5000000,1280,720),on);
    rest(server,5000000);
    int first=live_picture(server,5066667,1280,720);
    const unsigned char *sending=buffer;
    /* The server has not answered. The second picture uses the other buffer. */
    rest(server,5133331);
    assert(!reports_want_frame(&none,&w,&h));
    unsigned ticket=take_frame(5133334);
    assert(buffer!=sending && picture_w==1280);
    memset(buffer,99,1280*720*3);
    reports_give_frame(ticket);
    /* It waits its turn, and there is no third. */
    rest(server,5300000);
    assert(!reports_want_frame(&none,&w,&h));
    respond(first,on);
    int second=receive_any(server,5300000,line,&bytes,start);
    assert(strstr(line,"POST /api/v1/live?")==line && start[0]==0xff);
    /* A waiting picture is dropped when the player goes online. */
    ticket=take_frame(5400000);
    assert(buffer==sending);
    reports_give_frame(ticket);
    reports_live_view(false);
    char byte;
    struct pollfd p={.fd=second,.events=POLLIN};
    assert(poll(&p,1,1000)==1 && recv(second,&byte,1,0)==0);
    close(second);
    rest(server,5500000);
    reports_live_view(true);
    rest(server,5500000);
    /* So is one that nobody is waiting for any more. The report due while a
     * picture is read goes out first. */
    int client=receive_any(server,10500000,line,&bytes,start);
    assert(!strcmp(line,"POST /api/v1/poll HTTP/1.1"));
    respond(client,on);
    client=receive_any(server,10500000,line,&bytes,start);
    assert(!strcmp(line,"POST /api/v1/ingest HTTP/1.1"));
    respond(client,on);
    first=live_picture(server,11000000,1280,720);
    ticket=take_frame(11100000);
    reports_give_frame(ticket);
    respond(first,"{\"ok\":true}");
    rest(server,11200000);
    assert(!reports_want_frame(&none,&w,&h));
    reports_shutdown();
}

/* The same rules as the framework's own tests: a problem is reported within
 * seconds, and a crash at the next start. */
static void test_problems(int server)
{
    char ids[90], crashed[90];
    const char *quiet="{\"shot_interval\":0}";
    unsigned shown=0;
    counted=true;
    reports_game(0,0,"");
    tick(1000);
    tick(1005);
    respond(receive_report(server,ids),quiet);
    wait_for_result(1005,REPORTS_DELIVERED);
    assert(strstr(newest,"\"log\":\"boot=2 "));
    /* Refuse the checks for updates and viewers, and wait for the report. */
    bool sent=false;
    for (unsigned s=1006;s<=1030 && !sent;s++) {
        reports_game(shown+=s<1018 ? 60 : 30,60,"Baby Park");
        tick(s);
        struct pollfd p={.fd=server,.events=POLLIN};
        while (!sent && poll(&p,1,20)==1) {
            char request[REPORT_BODY+512]={0};
            int client=accept(server,NULL,NULL);
            assert(client>=0);
            for (size_t n=0;!n || request[n-1]!='}';) {
                ssize_t got=recv(client,request+n,sizeof request-n-1,0);
                assert(got>0);
                n+=(size_t)got;
            }
            sent=!strncmp(request,"POST /api/v1/ingest ",20);
            if (sent) strcpy(newest,strstr(request,"\r\n\r\n")+4);
            respond_code(client,sent ? 200 : 404,quiet);
            usleep(20000);
            tick(s);
        }
        assert(!sent || s>=1020);
    }
    assert(sent && reports_status()==REPORTS_DELIVERED);
    assert(strstr(newest,"\"stage\":\"Baby Park\",\"fps\":30.0,\"target\":60,\"low_fps\":1,"));
    assert(strstr(newest,"[Alert] Baby Park | Low FPS for 5 seconds: 30.0 of 60\\nboot=2"));
    assert(access(reports_test_crash,F_OK));
    reports_fatal("unimplemented instruction 00000000 at 80001234");
    assert(!access(reports_test_crash,F_OK));
    char kept[REPORT_BODY]="";
    FILE *f=fopen(reports_test_crash,"rb");
    assert(f && fread(kept,1,sizeof kept-1,f) && !fclose(f));
    /* A normal end drops it, and a crash cannot come this far. */
    reports_shutdown();
    assert(access(reports_test_crash,F_OK));
    f=fopen(reports_test_crash,"wb");
    assert(f && fputs(kept,f)>=0 && !fclose(f));
    tick(2000);
    tick(2005);
    respond(receive_report(server,crashed),quiet);
    assert(!strcmp(newest,kept) && !memcmp(ids,crashed,sizeof ids));
    assert(strstr(newest,"\"state\":\"crashed\"") && strstr(newest,"\"errors\":1,"));
    assert(strstr(newest,"\"last_issue\":\"unimplemented instruction 00000000 at 80001234\"}"));
    respond(receive_report(server,ids),quiet);
    wait_for_result(2005,REPORTS_DELIVERED);
    assert(strstr(newest,"\"state\":\"in game\"") && access(reports_test_crash,F_OK));
    expect_relaunch(crashed,ids);
    /* Nothing is kept once the logs are off. */
    reports_fatal("Off");
    assert(!access(reports_test_crash,F_OK));
    reports_tick(false,UINT64_C(2006000000),0,0,0,0,0);
    assert(access(reports_test_crash,F_OK));
    reports_fatal("Off");
    assert(access(reports_test_crash,F_OK));
    reports_shutdown();
}

static void test_loopback(void)
{
    char dir[]="build/report-tests-XXXXXX";
    assert(mkdtemp(dir));
    snprintf(reports_test_identity,sizeof reports_test_identity,"%s/report-id.bin",dir);
    snprintf(reports_test_crash,sizeof reports_test_crash,"%s/crash-report.pending",dir);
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
    const char ok[] = "HTTP/1.1 200 OK\r\n\r\n{\"interval\":5,\"shot_interval\":15}";
    assert(send(client, ok, sizeof ok - 1, 0) == sizeof ok - 1);
    close(client);
    wait_for_result(5, REPORTS_DELIVERED);
    answer_check(server, 20, 200, current, UPDATE_CURRENT);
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
    expect_relaunch(first, next);
    close(client);
    reports_shutdown();
    test_screenshots(server);
    test_updates(server);
    test_notices(server);
    test_shot_interval(server);
    test_live(server);
    test_fast_live(server);
    test_problems(server);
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
    test_console();
    test_endpoint();
    test_dns();
    test_controls();
    assert(reports_status() == REPORTS_OFF);
#ifdef MKDD_REPORTS_LOOPBACK
    test_loopback();
#else
    reports_tick(true, 90000000, 60, 1080, 1, 0x80003154, 1);
    assert(reports_status() == REPORTS_OFFLINE && reports_update()->state == UPDATE_OFFLINE);
    reports_screenshots(true);
    reports_tick(true, 170000000, 60, 1080, 1, 0x80003154, 2);
    unsigned char *none;
    int w,h;
    assert(!reports_want_frame(&none,&w,&h));
#endif
    reports_shutdown();
    assert(reports_status() == REPORTS_OFF);
    puts("reports tests passed");
    return 0;
}
