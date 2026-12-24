/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "reports.h"
#include "reports/wire.h"
#include "reports/dns.h"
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

#ifdef MKDD_REPORTS_LOOPBACK
#include <arpa/inet.h>
#include <poll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

uint16_t reports_test_port;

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

static void test_loopback(void)
{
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
    assert(memcmp(first, next, sizeof first));
    close(client);
    wait_for_result(132, REPORTS_FAILED);
    close(server);
}
#endif

int main(void)
{
    test_payload();
    test_endpoint();
    test_dns();
    assert(reports_status() == REPORTS_OFF);
#ifdef MKDD_REPORTS_LOOPBACK
    test_loopback();
#else
    reports_tick(true, 90000000, 60, 1080, 1, 0x80003154, 1);
    assert(reports_status() == REPORTS_OFFLINE);
#endif
    reports_shutdown();
    assert(reports_status() == REPORTS_OFF);
    puts("reports tests passed");
    return 0;
}
