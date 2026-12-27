/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

/* The collector returns flat JSON objects. Read only the fields asked for.
 * Text inside a string (a notice or release notes) cannot set another field. */
typedef struct {
    const char *name;
    int64_t *number;           /* unsigned values only, or a text buffer */
    char *text;
    size_t size;
} ReportField;
typedef struct { int64_t interval, shot_interval; } ReportControl;
typedef struct { int64_t id; char text[128]; } ReportNotice;
typedef struct { int64_t every, fps, height; } ReportLive;

static inline const char *report_space(const char *p)
{
    return p + strspn(p, " \r\n\t");
}

static inline const char *report_string(const char *p)
{
    if (*p != '"') return NULL;
    for (++p; *p && (unsigned char)*p >= 32; ++p) {
        if (*p == '"') return p + 1;
        if (*p == '\\') {
            ++p;
            if (*p == 'u') {
                if (strspn(p + 1, "0123456789ABCDEFabcdef") < 4) return NULL;
                p += 4;
            } else if (!*p || !strchr("\"\\/bfnrt", *p)) return NULL;
        }
    }
    return NULL;
}

/* Decode a string checked by report_string into printable ASCII, the only
 * characters the port font has. Newlines stay for multi-line text. */
static inline void report_decode(char *out, size_t size, const char *p)
{
    size_t n = 0;
    for (++p; *p != '"' && n + 1 < size; ++p) {
        char c = *p;
        if (c == '\\') {
            c = *++p;
            if (c == 'n') c = '\n';
            else if (c == 'u') { p += 4; c = '?'; }
            else if (strchr("bfrt", c)) c = ' ';
        } else if ((c & 0xc0) == 0x80) continue; /* rest of a UTF-8 character */
        out[n++] = c == '\n' || (c >= 32 && c < 127) ? c : '?';
    }
    out[n] = 0;
}

/* False for malformed JSON, or a requested field that is repeated or has the
 * wrong type. Fields that are missing keep the caller's value. */
static inline bool report_fields(const char *text, const ReportField *fields, unsigned count)
{
    unsigned seen = 0;
    const char *p = report_space(text);
    if (*p != '{') return false;
    p = report_space(p + 1);
    while (*p != '}') {
        const char *key = p;
        p = report_string(p);
        if (!p) return false;
        const size_t size = (size_t)(p - key);
        p = report_space(p);
        if (*p != ':') return false;
        p = report_space(p + 1);
        const ReportField *field = NULL;
        for (unsigned i = 0; i < count; ++i) {
            if (size != strlen(fields[i].name) + 2 || memcmp(key + 1, fields[i].name, size - 2)) continue;
            if (seen & (1u << i)) return false;
            seen |= 1u << i;
            field = &fields[i];
        }
        if (field && (field->number ? *p < '0' || *p > '9' : *p != '"')) return false;
        if (*p >= '0' && *p <= '9') {
            if (*p == '0' && p[1] >= '0' && p[1] <= '9') return false;
            int64_t n = 0;
            do {
                if (n < INT64_C(1000000000000)) n = n * 10 + (*p - '0');
                ++p;
            } while (*p >= '0' && *p <= '9');
            if (field) *field->number = n;
        } else if (*p == '"') {
            const char *value = p;
            p = report_string(p);
            if (!p) return false;
            if (field) report_decode(field->text, field->size, value);
        } else if (!strncmp(p,"true",4) || !strncmp(p,"null",4)) p += 4;
        else if (!strncmp(p,"false",5)) p += 5;
        else return false;
        p = report_space(p);
        if (*p == '}') break;
        if (*p != ',') return false;
        p = report_space(p + 1);
        if (*p == '}') return false;
    }
    return !*report_space(p + 1);
}

static inline bool report_controls(ReportControl *control, const char *text)
{
    ReportControl cfg = {-1,-1};
    const ReportField fields[] = {
        {.name="interval", .number=&cfg.interval},
        {.name="shot_interval", .number=&cfg.shot_interval},
    };
    if (!report_fields(text, fields, 2)) return false;
    *control = cfg;
    return true;
}

/* Live View. The collector adds these fields to its replies only while the
 * maintainer is watching this session. False means nobody is. */
static inline bool report_live(ReportLive *live, const char *text)
{
    ReportLive next = {0};
    const ReportField fields[] = {
        {.name="live", .number=&next.every},
        {.name="live_fps", .number=&next.fps},
        {.name="live_h", .number=&next.height},
    };
    if (!report_fields(text, fields, 3) || next.every < 1 || next.every > 10) return false;
    next.fps = next.fps < 1 ? 1 : next.fps > 15 ? 15 : next.fps;
    next.height = next.height >= 720 ? 720 : 270;
    *live = next;
    return true;
}

/* Read apart from the timing, so a bad notice cannot stop reports. */
static inline bool report_notice(ReportNotice *notice, const char *text)
{
    ReportNotice next = {0};
    const ReportField fields[] = {
        {.name="notice_id", .number=&next.id},
        {.name="notice", .text=next.text, .size=sizeof next.text},
    };
    if (!report_fields(text, fields, 2) || !next.id || !next.text[0]) return false;
    for (char *p = next.text; *p; ++p) if (*p == '\n') *p = ' ';
    *notice = next;
    return true;
}
