/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdbool.h>
#include <string.h>

/* The collector returns a flat JSON object. Parse only unsigned timing
 * fields. Strings (including escaped notices) cannot authorize a frame. */
typedef struct { int interval, shot_interval, live, live_fps, live_h; } ReportControl;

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

static inline bool report_controls(ReportControl *control, const char *text)
{
    ReportControl cfg = {-1,-1,-1,-1,-1};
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
        int *value = NULL;
#define FIELD(f) if (size == sizeof(#f) + 1 && !memcmp(key + 1,#f,sizeof(#f)-1)) value=&cfg.f
        FIELD(interval);
        FIELD(shot_interval);
        FIELD(live);
        FIELD(live_fps);
        FIELD(live_h);
#undef FIELD
        if (*p >= '0' && *p <= '9') {
            if (*p == '0' && p[1] >= '0' && p[1] <= '9') return false;
            int n = 0;
            do {
                if (n <= 10000) n = n * 10 + (*p - '0');
                ++p;
            } while (*p >= '0' && *p <= '9');
            if (value) {
                if (*value != -1) return false;
                *value = n;
            }
        } else if (value) return false;
        else if (*p == '"') {
            p = report_string(p);
            if (!p) return false;
        } else if (!strncmp(p,"true",4) || !strncmp(p,"null",4)) p += 4;
        else if (!strncmp(p,"false",5)) p += 5;
        else return false;
        p = report_space(p);
        if (*p == '}') break;
        if (*p != ',') return false;
        p = report_space(p + 1);
        if (*p == '}') return false;
    }
    if (*report_space(p + 1)) return false;
    *control = cfg;
    return true;
}
