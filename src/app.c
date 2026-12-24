// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "guest.h"
#include "reports.h"
#include "ui.h"
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { INVALID = -2, FAILED = -1, READY, LOADING, RUNNING };
static struct {
    Ui ui;
    UiStats stats;
    char ini[512], image[512], data[512], log[512];
    int stage, sound;
    bool booted, blocked, first_frame;
    bool test_start;
    uint64_t test_time;
    unsigned test_step;
    unsigned previous, samples, last_vi, last_gx, audio_peak;
    uint64_t mark;
} app;

static void record(const char *message) {
    FILE *f = fopen(app.log, "a");
    if (f) {
        fprintf(f, "stage=%d %s\n", app.stage, message);
        fclose(f);
    }
}

static uint32_t be32(const unsigned char *p) {
    return ((uint32_t)p[0]<<24) | (p[1]<<16) | (p[2]<<8) | p[3];
}

static bool check_image(void) {
    unsigned char hdr[0x440], chunk[8192];
    FILE *f = fopen(app.image, "rb");
    if (!f) return false;
    bool ok = fread(hdr, 1, sizeof hdr, f) == sizeof hdr &&
        !memcmp(hdr, "GM4E01", 6) && !memcmp(hdr + 28, "\xc2\x33\x9f\x3d", 4);
    if (ok) {
        uint32_t offset=be32(hdr+0x420), fst=be32(hdr+0x424);
        uint32_t len=be32(hdr+0x428), cap=be32(hdr+0x42c);
        ok = len>=12 && len<=cap && cap<=0x100000 &&
             !fseek(f,0,SEEK_END) && ftell(f)>=(long)fst+len && !fseek(f,offset,SEEK_SET);
        // Verify the entire DOL before the runtime trusts guest load addresses.
        // This catches partial transfers and the wrong disc revision.
        uint32_t table[256],crc=0xffffffffu;
        for (unsigned i=0;i<256;++i) {
            uint32_t t=i;
            for (int j=0;j<8;++j) t=(t>>1)^((t&1)?0xedb88320u:0);
            table[i]=t;
        }
        for (size_t left=3572640;ok && left;) {
            size_t n=left<sizeof chunk ? left : sizeof chunk;
            if (fread(chunk,1,n,f)!=n) {ok=false;break;}
            for (size_t j=0;j<n;++j) crc=table[(crc^chunk[j])&255]^(crc>>8);
            left-=n;
        }
        ok = ok && ~crc==0xb7efaa26u;
    }
    fclose(f);
    return ok;
}

void app_init(const char *game_dir, const char *data_dir, unsigned hz) {
    memset(&app, 0, sizeof app);
    snprintf(app.data, sizeof app.data, "%s", data_dir);
    snprintf(app.image, sizeof app.image, "%s/game.iso", game_dir);
    snprintf(app.ini, sizeof app.ini, "%s/port-settings.ini", data_dir);
    snprintf(app.log, sizeof app.log, "%s/boot.log", data_dir);
    ui_init(&app.ui, app.ini);
    app.stats.active_height = app.ui.render_height;
    app.stats.display_hz = hz;
    app.stage = check_image() ? READY : INVALID;
    app.stats.pc = app.stage == READY ? 0x80003154 : 0;
    record(app.stage == READY ? "GM4E01 disc header and DOL OK" : "Missing or incompatible disc");
    // Optional local, one-launch diagnostic. Consume the marker before
    // starting the guest so a failed launch cannot create a boot loop.
    char marker[512];
    int n = snprintf(marker, sizeof marker, "%s/boot-test.once", data_dir);
    if (n>0 && n<(int)sizeof marker && app.stage==READY && !remove(marker)) {
        app.test_start=true;
        record("One-shot boot test armed");
    }
}

int app_target_fps(void) { return app.ui.target_fps; }

static const char *status(void) {
    switch (reports_status()) {
        case REPORTS_OFFLINE: return "Offline host";
        case REPORTS_FAILED: return "Failed, will retry";
        case REPORTS_PENDING: return "Pending";
        case REPORTS_DELIVERED: return "Sent";
        default: return "Off";
    }
}

static void panel(uint32_t *dst, int stride) {
    const uint32_t white=0xfff4f6fa, yellow=0xffffce46, muted=0xffb4c6e0, teal=0xff68e3c4;
    for (int y=0; y<1080; ++y) {
        for (int x=0; x<1920; ++x) {
            uint32_t col=0xff101c32;
            if (x+y/2>1690) {
                int tile=((x+y/2)/84 + y/84)&1;
                col=tile ? 0xff213555 : 0xff192a47;
            }
            if (x+y/2>=1660 && x+y/2<1670) col=yellow;
            if (x>=164 && x<1380 && (y==471 || y==718)) col=0xff526883;
            dst[y*stride+x]=col;
        }
    }
    #define text(x,y,size,rgb,str) ui_label(dst,stride,x,y,size,rgb,str)
    text(164,268,28,yellow,"MARIO KART     /     PS5     /     FIRST LOAD");
    text(154,409,118,white,"Double Dash!!");
    const char *title = app.stage==INVALID ? "Check game/game.iso" :
                        app.stage==FAILED ? "Game startup failed" :
                        app.stage==LOADING ? "Waiting for the first game frame..." :
                        "GameCube disc ready";
    text(164,549,42,app.stage<0 ? yellow : teal,title);
    char line[120];
    snprintf(line,sizeof line,"%s     /     %dp     /     %u Hz display     /     %d FPS cap",
             app.stage==INVALID ? "Disc unavailable" : "GM4E01", app.stats.active_height,
             app.stats.display_hz, app.ui.target_fps);
    text(165,610,28,muted,line);
    for (int i=0;i<4;++i) {
        bool connected = (app.stats.pad_mask & (1u<<i))!=0;
        snprintf(line,sizeof line,"P%d   %s",i+1,connected ? "Connected" : "Offline");
        text(165+290*i,676,26,connected ? white : muted,line);
    }
#ifdef MKDD_GUEST
    const char *hint = app.stage==READY ? (app.stats.pad_mask&1 ? "Press Cross to start" :
                            "Connect a controller to start") :
                       app.stage==LOADING ? "Starting the recompiled game" :
                           "Check the local boot log";
#else
    const char *hint = "Diagnostics build   /   No game code linked";
#endif
    text(164,820,38,white,hint);
    text(165,880,27,muted,"Hold the touchpad for one second to open Port settings.");
    #undef text
}

#ifdef MKDD_GUEST
// The boot test records only this game's own framebuffer. No network use.
static void boot_progress(const uint32_t *pixels, int stride, uint64_t now, unsigned vi, unsigned gx) {
    static const unsigned seconds[] = {1, 5, 15, 30};
    if (!app.test_time || app.test_step>=sizeof seconds/sizeof seconds[0] || now<app.test_time) return;
    unsigned due = seconds[app.test_step];
    if (now-app.test_time < due*1000000ull) return;
    ++app.test_step;
    char line[144];
    snprintf(line,sizeof line,"boot test %us VI=%u GX=%u pads=%u audio=%u",
             due,vi,gx,app.stats.pad_mask,app.stats.audio_peak);
    record(line);
    if (due!=15 && due!=30) return;
    char path[512];
    int n=snprintf(path,sizeof path,"%s/boot-%u.bgra",app.data,due);
    if (n<=0 || n>=(int)sizeof path) return;
    FILE *file=fopen(path,"wb");
    if (!file) {record("Capture open failed"); return;}
    int ok=1;
    if (stride==1920) ok=fwrite(pixels,4,1920*1080,file)==1920*1080;
    else for (int y=0;y<1080 && ok;++y)
        ok=fwrite(pixels+y*stride,4,1920,file)==1920;
    if (fclose(file)) ok=0;
    record(ok ? "Local frame saved" : "Capture write failed");
}
#endif

void app_frame(uint32_t *dst, int stride, uint64_t now, const AppPad pads[4]) {
    uint32_t buttons = pads[0].connected ? pads[0].buttons : 0;
    unsigned pressed = buttons & ~app.previous;
    app.previous = buttons;
    int consume = ui_input(&app.ui, buttons, now);
    app.stats.pad_mask = 0;
    for (unsigned i=0;i<4;++i)
        if (pads[i].connected) app.stats.pad_mask |= 1u<<i;
    unsigned vi=0, gx=0;
#ifdef MKDD_GUEST
    if (app.stage==READY && !consume && ((pressed&0x4000) || app.test_start)) {
        if (app.test_start) {
            app.test_start=false;
            app.test_time=now;
        }
        app.blocked = true;
        app.stage = LOADING;
        record("Starting game");
    } else if (app.stage==LOADING && !app.booted) {
        app.sound = guest_boot(app.image, app.data, app.stats.active_height);
        app.booted = app.sound>=0;
        if (!app.booted) app.stage=FAILED;
        record(!app.booted ? "Bad entry" : app.sound ? "Guest started with audio" : "Guest started silently");
    }
    if (app.booted) {
        AppPad input[4];
        memcpy(input,pads,sizeof input);
        if (!buttons) app.blocked=false;
        if (consume || app.blocked) input[0]=(AppPad){0,128,128,128,128,0,0,pads[0].connected};
        guest_update(input,dst,stride);
        vi = guest_retraces();
        gx = guest_presented();
        unsigned peak=guest_peak();
        if (peak>app.audio_peak) app.audio_peak=peak;
        if (gx && !app.first_frame) {
            app.stage=RUNNING;
            app.first_frame=true;
            record("First GX frame");
        }
    }
#else
    (void)consume;
    (void)pressed;
#endif
    if (!app.mark || now<app.mark) {app.mark=now; app.samples=0;}
    else ++app.samples;
    if (now-app.mark>=500000) {
        float scale=1000000.f/(float)(now-app.mark);
        app.stats.fps=app.samples*scale;
        app.stats.sim_hz=(vi-app.last_vi)*scale;
        app.stats.gx_fps=(gx-app.last_gx)*scale;
        app.stats.audio_peak=app.audio_peak;
        app.audio_peak=0;
        app.mark=now; app.samples=0; app.last_vi=vi; app.last_gx=gx;
    }
    app.stats.stage = app.stage==INVALID ? "DISC ERROR" : app.stage==FAILED ? "BOOT FAILED" :
        app.stage==READY ? "READY" : app.stage==LOADING ? "BOOTING" : "RUNNING";
    reports_tick(app.ui.anonymous_logs,now,(unsigned)(app.stats.gx_fps+.5f),
                 app.stats.active_height,app.stats.pad_mask,app.stats.pc,app.stage);
    app.stats.log_status=status();
    if (app.stage!=RUNNING) panel(dst,stride);
    ui_draw(&app.ui,dst,stride,&app.stats);
#ifdef MKDD_GUEST
    boot_progress(dst,stride,now,vi,gx);
#endif
}

void app_shutdown(void) {
    reports_shutdown();
#ifdef MKDD_GUEST
    if (app.booted) guest_shutdown();
#endif
    record("Closing");
}
