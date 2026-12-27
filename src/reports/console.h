/* SPDX-License-Identifier: GPL-3.0-or-later */
/* What kind of console this is, as reported by CallMeBrado/Pokopia-PS5-Recomp,
 * gfx-bridge/telemetry.c. Both values are the same on every console of a
 * model and firmware. Never add a serial number or another unique value. */
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { char firmware[32], hardware[72]; } ReportConsole;

/* Trim spaces and keep only characters that need no JSON escaping. */
static inline void report_text(char *text)
{
    size_t start = strspn(text, " "), n = strlen(text + start);
    memmove(text, text + start, n + 1);
    while (n && text[n - 1] == ' ') text[--n] = 0;
    for (char *p = text; *p; ++p)
        if (*p < 0x20 || *p > 0x7e || *p == '"' || *p == '\\') *p = '?';
}

/* The dashboard finds the model from the SoC part number ("100-000000575"
 * on a PS5). Unknown values stay empty and show as not reported. */
static inline void report_describe(ReportConsole *c, const char *version, uint32_t number, const char *soc)
{
    char part[64];
    snprintf(c->firmware, sizeof c->firmware, "%s", version);
    report_text(c->firmware);
    if (!c->firmware[0] && number)
        snprintf(c->firmware, sizeof c->firmware, "%x.%02x", (unsigned)(number >> 24), (unsigned)(number >> 16 & 0xff));
    snprintf(part, sizeof part, "%s", soc);
    report_text(part);
    c->hardware[0] = 0;
    if (part[0]) snprintf(c->hardware, sizeof c->hardware, "soc %s", part);
}

static inline void report_console(ReportConsole *c)
{
    char version[0x1c + 1] = "", soc[64] = "";
    uint32_t number = 0;
#ifdef __PROSPERO__
    struct { size_t size; char text[0x1c]; uint32_t version; } sw = {.size = sizeof sw};
    extern int32_t sceKernelGetSystemSwVersion(void *);
    extern int sysctlbyname(const char *, void *, size_t *, const void *, size_t);
    if (sceKernelGetSystemSwVersion(&sw) == 0) {
        memcpy(version, sw.text, sizeof sw.text);
        number = sw.version;
    }
    size_t size = sizeof soc - 1;
    if (sysctlbyname("hw.model", soc, &size, NULL, 0) != 0) soc[0] = 0;
#endif
    report_describe(c, version, number, soc);
}
