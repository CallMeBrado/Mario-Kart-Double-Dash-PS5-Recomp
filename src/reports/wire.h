/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Wire format compatible with CallMeBrado/Pokopia-PS5-Recomp,
 * gfx-bridge/telemetry.c. Kept independent of the socket implementation. */
#ifndef MKDD_REPORT_WIRE_H
#define MKDD_REPORT_WIRE_H

#include "console.h"
#include "diagnostics.h"
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define REPORT_VERSION "1.2.0"
#define REPORT_PROJECT "mkdd-ps5"
#define REPORT_DEFAULT_SERVER "logs.callmebrado.xyz"
/* The update check names the game and its version, and carries no IDs. */
#define REPORT_RELEASE "{\"project\":\"" REPORT_PROJECT "\",\"version\":\"" REPORT_VERSION "\"}"

typedef struct {
    char host[128];
    uint16_t port;
} ReportEndpoint;

typedef struct {
    unsigned uptime, fps, render_height, pad_mask;
    uint32_t pc;
    int boot_status;
    bool crashed;
    ReportDiagnostics diag;
} ReportSample;
/* Enough for the longest report. */
enum { REPORT_BODY = 2048 };

/* Validate the entire file before using it as an HTTP Host field. The only
 * supported syntax is one ASCII DNS name or IPv4 address, optionally :port. */
static inline bool report_endpoint(ReportEndpoint *out, const char *text, size_t n)
{
    if (n && text[n - 1] == '\n') --n;
    if (n && text[n - 1] == '\r') --n;
    size_t i = 0, label = 0;
    for (; i < n && text[i] != ':'; ++i) {
        char c = text[i];
        if (c == '.') {
            if (!label || text[i - 1] == '-') return false;
            label = 0;
        } else {
            if (!(('0' <= c && c <= '9') || ('a' <= c && c <= 'z') ||
                  ('A' <= c && c <= 'Z') || (label && c == '-'))) return false;
            if (++label > 63) return false;
        }
    }
    if (!label || text[i - 1] == '-' || i >= sizeof out->host) return false;
    memcpy(out->host, text, i);
    out->host[i] = '\0';
    unsigned port = 80;
    if (i < n) {
        if (n - ++i > 5) return false;
        port = 0;
        for (; i < n; ++i) {
            if (text[i] < '0' || text[i] > '9') return false;
            port = port * 10 + (unsigned)(text[i] - '0');
        }
        if (!port || port > 65535) return false;
    }
    out->port = (uint16_t)port;
    return true;
}

static inline void report_ids(char ids[64], const uint8_t tokens[32])
{
    static const char hex[] = "0123456789abcdef";
    for (unsigned i = 0; i < 32; ++i) {
        ids[2 * i] = hex[tokens[i] >> 4];
        ids[2 * i + 1] = hex[tokens[i] & 15];
    }
}

/* A report contains only the fixed fields below, the console model and
 * firmware, the diagnostics and two random tokens. The log is made here from
 * those values. No log file is read. */
static inline size_t report_json(char *dst, size_t cap, const ReportSample *sample,
                                 const uint8_t tokens[32], const ReportConsole *console)
{
    char ids[64], diag[512];
    const ReportSample s = *sample;
    report_ids(ids, tokens);
    if (!report_diagnostics(diag, sizeof diag, &s.diag)) return 0;
    unsigned pads = 0;
    for (unsigned i = 0; i < 4; ++i) pads += (s.pad_mask >> i) & 1;
    int n = snprintf(dst, cap,
        "{\"project\":\"" REPORT_PROJECT "\",\"install\":\"%.32s\",\"session\":\"%.32s\","
        "\"version\":\"" REPORT_VERSION "\",\"platform\":\"PS5\",\"firmware\":\"%s\","
        "\"hardware\":\"%s\",\"state\":\"%s\",\"detail\":\"%u fps, %up, %u pads\","
        "\"uptime\":%u,\"diag\":%s,\"log\":\"%sboot=%d pc=0x%08x fps=%u render=%up pads=%u\\n\"}",
        ids, ids + 32, console->firmware, console->hardware, s.crashed ? "crashed" : s.boot_status < 0 ? "stopped" : s.boot_status == 2 ? "in game" : "loading", s.fps,
        s.render_height, pads, s.uptime, diag, s.diag.alerts, s.boot_status, (unsigned)s.pc,
        s.fps, s.render_height, pads);
    return n > 0 && (size_t)n < cap ? (size_t)n : 0;
}

static inline bool report_http_ok(const char *p, size_t n)
{
    return n >= 13 && !memcmp(p, "HTTP/1.", 7) && (p[7] == '0' || p[7] == '1') &&
           p[8] == ' ' && p[9] == '2' && p[10] >= '0' && p[10] <= '9' &&
           p[11] >= '0' && p[11] <= '9' && (p[12] == ' ' || p[12] == '\r');
}

#endif
