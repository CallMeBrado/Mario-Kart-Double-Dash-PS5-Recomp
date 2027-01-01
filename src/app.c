// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"
#include "guest.h"
#include "reports.h"
#include "setup.h"
#include "ui.h"
#include "rumble.h"
#ifdef MKDD_OPENGL
#include "gl_display.h"
#endif
#include <stdlib.h>
#ifdef MKDD_GUEST
#include "player_menu.h"
#include "online.h"
#include "net_client.h"
#include "nameplates.h"
#include "course_preview.h"
#include "team_art.h"
#endif
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

enum { FAILED = -1, SETUP, LOADING, RUNNING };
static struct {
    Ui ui;
    UiStats stats;
    char ini[512], image[512], data[512], log[512];
    int stage, sound;
    int32_t save_user;
    const char *failure;
    bool booted, blocked, first_frame, previews;
    bool test_start, setup_active, choosing;
    int pack_setup;
    uint64_t test_time, capture_poll;
    uint64_t readback_start;
    unsigned ticket;
    unsigned char *rgb; // Owned by the reports, valid while a ticket is out.
    int shot_width, shot_height;
    unsigned test_step;
    struct {
        bool active, second, race, grid, filters;
        int steer;
        uint64_t moving, slow_since, turn_until, reverse_until;
        uint64_t start, found, measure, last, longest, last_image, longest_image;
        unsigned vi, gx, interp, seen, seen_interp, slow, slow_images;
    } menu;
    unsigned previous, samples, last_vi, last_gx, last_interp, audio_peak;
    uint64_t mark, notice_end;
} app;

static void record(const char *message) {
    FILE *f = fopen(app.log, "a");
    if (f) {
        fprintf(f, "stage=%d %s\n", app.stage, message);
        fclose(f);
    }
}

static void cancel_images(void) {
    reports_screenshots(false);
    reports_live_view(false);
    if (app.ticket) {
        reports_drop_frame(app.ticket);
        app.ticket=0;
    }
    if (app.rgb) {
#ifdef MKDD_OPENGL
        if (app.ui.gpu) gl_display_cancel_game();
#endif
        app.rgb=NULL;
    }
}

// Called on the display thread before any port UI. One game image at
// a time, with no disk access or wait for the GPU or network.
static void game_images(const uint32_t *pixels,int stride,uint64_t now) {
#ifdef MKDD_OPENGL
    if (app.ticket) {
        int ready=gl_display_take_game(app.rgb,app.shot_width,app.shot_height);
        if (!ready && now-app.readback_start<1000000) return;
        if (ready>0) reports_give_frame(app.ticket);
        else {
            gl_display_cancel_game();
            reports_drop_frame(app.ticket);
        }
        app.ticket=0;
    }
#else
    (void)now;
#endif
    unsigned ticket=reports_want_frame(&app.rgb,&app.shot_width,&app.shot_height);
    if (!ticket) return;
    const int w=app.shot_width,h=app.shot_height;
#ifdef MKDD_OPENGL
    if (app.ui.gpu) {
        if (!gl_display_request_game(w,h)) { reports_drop_frame(ticket); return; }
        app.readback_start=now;
        app.ticket=ticket;
        return;
    }
#endif
    // Software rendering has just refreshed the 1920x1080 game canvas.
    for (int y=0;y<h;y++) {
        const uint32_t *row=pixels+stride*(y*1080/h);
        unsigned char *out=app.rgb+3*w*y;
        for (int x=0;x<w;x++) {
            uint32_t c=row[x*1920/w];
            *out++=(unsigned char)(c>>16);
            *out++=(unsigned char)(c>>8);
            *out++=(unsigned char)c;
        }
    }
    reports_give_frame(ticket);
}

static void begin_game(void) {
#if defined(MKDD_GUEST) && defined(MKDD_WSS)
    net_disc(app.image);
#endif
    app.stage=LOADING;
    app.blocked=true;
    app.stats.pc=0x80003154;
    record("GM4E01 disc and executable verified");
    char marker[512];
    int n=snprintf(marker,sizeof marker,"%s/boot-test.once",app.data);
    if (n>0 && n<(int)sizeof marker && !remove(marker)) {
        app.test_start=true;
        record("One-shot boot diagnostics armed");
    }
#ifdef MKDD_GUEST
    n=snprintf(marker,sizeof marker,"%s/menu-test.once",app.data);
    if (n>0 && n<(int)sizeof marker) {
        FILE *f=fopen(marker,"rb");
        if (f) {
            app.menu.second=fgetc(f)=='2';
            fclose(f);
            app.menu.active=!remove(marker);
            if (app.menu.active) record("One-shot player menu test armed");
        }
    }
    n=snprintf(marker,sizeof marker,"%s/race-test.once",app.data);
    if (n>0 && n<(int)sizeof marker) {
        FILE *f=fopen(marker,"rb");
        if (f) {
            int first=fgetc(f);
            fclose(f);
            if (!remove(marker) && !app.menu.active) {
                app.menu.active=app.menu.race=true;
                app.menu.grid=first=='g';
                app.menu.filters=first=='f';
                record(app.menu.grid ? "One-shot grid start test armed" :
                                       "One-shot single-player race test armed");
                if (app.menu.filters) record("Testing high anti-aliasing and sharpness");
            }
        }
    }
#endif
}

void app_init(const char *game_dir, const char *data_dir, unsigned hz) {
    memset(&app, 0, sizeof app);
#ifdef __PROSPERO__
    app.save_user=-1;
#else
    app.save_user=1; // Isolated local profile for host smoke tests.
#endif
    snprintf(app.data, sizeof app.data, "%s", data_dir);
    snprintf(app.image, sizeof app.image, "%s/game.iso", game_dir);
    snprintf(app.ini, sizeof app.ini, "%s/port-settings.ini", data_dir);
    snprintf(app.log, sizeof app.log, "%s/boot.log", data_dir);
    ui_init(&app.ui, app.ini);
    app.stats.active_height = app.ui.render_height;
    app.stats.active_widescreen = app.ui.widescreen;
    app.stats.display_hz = hz;
    setup_discard_partial(app.data);
    // Leave the setup service completely dormant on a normal launch.
    if (!setup_valid_disc(app.image)) {
        snprintf(app.image, sizeof app.image, "%s/game.iso", data_dir);
        if (!setup_valid_disc(app.image)) {
            app.stage=SETUP;
            app.setup_active=true;
            record(setup_start(app.data) ? "Waiting for browser upload" : "Setup unavailable");
            return;
        }
    }
    begin_game();
}

void app_save_user(int32_t user) {
    if (!app.booted) app.save_user=user;
}

int app_target_fps(void) { return app.ui.target_fps; }
int app_launch_ready(void) {
    return app.stage==RUNNING || app.stage==FAILED || app.setup_active || app.pack_setup || app.choosing;
}
#ifdef MKDD_OPENGL
/* The one-shot test height is never persisted to port-settings.ini. */
void app_test_height(int height) {
    app.stats.active_height=height;
    app.ui.choose_resolution=0;
}
#endif

static const char *status(void) {
    switch (reports_status()) {
        case REPORTS_OFFLINE: return "Offline host";
        case REPORTS_FAILED: return "Failed, will retry";
        case REPORTS_PENDING: return "Pending";
        case REPORTS_DELIVERED: return "Sent";
        default: return "Off";
    }
}

#ifdef MKDD_GUEST
static void live_options(void) {
    Ui *u=&app.ui;
    guest_tuning(&u->tune);
    int limit=guest_options(u->volume,u->dead_zone,u->sensitivity,u->interpolation,u->anisotropy);
    u->gpu=limit>0;
    u->max_anisotropy=limit>0 ? limit : 1;
#ifdef MKDD_OPENGL
    if (u->gpu) gl_display_picture(u->picture);
#endif
}

// Local one-shot tests never override physical input.
static bool menu_intro(AppPad pads[4], uint64_t now, bool consumed) {
    if (!app.menu.start) app.menu.start=now;
    unsigned ms=(unsigned)((now-app.menu.start)/1000);
    bool race=app.menu.race;
    for (unsigned i=0;i<4;i++) {
        AppPad p=pads[i];
        if (p.connected && (p.buttons || p.lx<96 || p.lx>160 || p.ly<96 || p.ly>160 ||
            p.rx<96 || p.rx>160 || p.ry<96 || p.ry>160 || p.l2 || p.r2))
            consumed=true;
    }
    unsigned limit=app.menu.found ? (race ? 58000 : 35000) : (race ? 46000 : 22000);
    if (app.menu.grid) limit=app.menu.found ? 88000 : 40000;
    if (consumed || ms>limit) {
        app.menu.active=false;
        record(consumed ? "Test yielded to controller" : "Test timed out");
        return false;
    }
    if (!race && app.menu.found) {
        // Reproduce the two-player highlight with one connected pad.
        // Never confirm the selection or start a multiplayer game.
        uint64_t age=now-app.menu.found;
        if (!app.menu.second || age>=1000000) return false;
        pads[0]=(AppPad){0,128,age>=900000 ? 255 : 128,128,128,0,0,1};
        return true;
    }
    // Cross through the default choices, then accelerate only after the HUD appears.
    bool cross=(ms>8500 && ms%1400<240) || (race && app.menu.found && ms>=42000);
    pads[0]=(AppPad){cross ? 0x4000u : 0,(uint8_t)(128+app.menu.steer),128,128,128,0,0,1};
    if (app.menu.grid && now<app.menu.reverse_until) {
        pads[0].buttons=0x2000;
        pads[0].lx=(uint8_t)(128-app.menu.steer);
        pads[0].ly=255;
    }
    return true;
}

// Optional grid test only. Aim for the grey asphalt on Luigi Circuit
// using a few rows above the kart, before the port draws its overlay.
static int grid_steer(const uint32_t *pixels,int stride,int previous) {
    int sum=0,count=0;
    for (int y=365;y<=440;y+=15) for (int x=480;x<=1440;x+=8) {
        uint32_t p=pixels[y*stride+x];
        int r=(p>>16)&255,g=(p>>8)&255,b=p&255;
        if (r>=55 && r<=102 && g>=r-12 && g<=r+5 && b>=r-20 && b<=r+2) {
            sum+=x-960;
            ++count;
        }
    }
    if (count<20) return previous;
    int aim=3*sum/(4*count);
    if (aim>127) aim=127;
    if (aim< -127) aim=-127;
    return (3*previous+aim)/4;
}

static bool speedometer_active(const uint32_t *pixels,int stride) {
    // The second speedometer segment changes from grey to green at speed.
    int edge=app.stats.active_widescreen ? 240 : 0;
    uint32_t bar=pixels[950*stride+1415+edge];
    unsigned green=(bar>>8)&255;
    return green>150 && green>((bar>>16)&255)+60;
}

static void grid_drive(const uint32_t *pixels,int stride,uint64_t now,bool moving) {
    // Let the kart pull away straight. The countdown used to count as a
    // stall and trigger a full-lock reverse before the kart reached speed.
    uint64_t age=now-app.menu.start;
    if (age<44000000) return;
    if (moving) app.menu.slow_since=0;
    else if (!app.menu.slow_since) app.menu.slow_since=now;
    if (now<app.menu.turn_until) return;
    if (app.menu.slow_since && now-app.menu.slow_since>550000 && age>=46000000) {
        app.menu.steer=app.menu.steer<0 ? -127 : 127;
        // Back off a barrier before accelerating into the recovery turn.
        app.menu.reverse_until=now+630000;
        app.menu.turn_until=now+1490000;
        app.menu.slow_since=0;
        return;
    }
    app.menu.steer=grid_steer(pixels,stride,app.menu.steer);
}

// Single-player TIME at top right and green LAP at bottom left, before overlays.
static bool race_hud(const uint32_t *pixels,int stride) {
    int edge=app.stats.active_widescreen ? 240 : 0;
    if (menu_yellow(pixels,stride,1120+edge,1235+edge)<120) return false;
    unsigned green=0;
    for (int y=943;y<1000;y+=3) for (int x=308-edge;x<432-edge;x+=3) {
        uint32_t p=pixels[y*stride+x];
        unsigned r=(p>>16)&255,g=(p>>8)&255;
        if (r>100 && g>185 && g>r+35 && (p&255)<120) ++green;
    }
    return green>=100;
}

static void menu_progress(const uint32_t *pixels,int stride,uint64_t now,
                          unsigned vi,unsigned gx,unsigned interp) {
    // A repeat refresh counts toward neither image cadence nor game cadence.
    if (gx==app.menu.seen && interp==app.menu.seen_interp) return;
    app.menu.seen_interp=interp;
    if (app.menu.measure) {
        uint64_t gap=now-app.menu.last_image;
        app.menu.last_image=now;
        if (gap>app.menu.longest_image) app.menu.longest_image=gap;
        if (gap>12500) ++app.menu.slow_images;
    }
    if (gx==app.menu.seen) return;
    app.menu.seen=gx;
    bool race=app.menu.race;
    if (now-app.menu.start<(race ? 28000000u : 10000000u)) return;
    uint64_t settle=app.menu.second ? 1800000 : 1000000;
    if (race) {
        // Verify both ends of the interval, but count every GX frame in between.
        if (!app.menu.measure && !race_hud(pixels,stride)) return;
    } else {
        int row=selected_player(pixels,stride);
        if (app.menu.found && now-app.menu.found>=settle && (!row || (app.menu.second && row!=2))) {
            app.menu.active=false;
            record("Menu test lost player selection");
            return;
        }
        if (!row) return;
    }
    if (!app.menu.found) {
        app.menu.found=now;
        record(race ? "Race HUD detected" : "Player selection detected");
    }
    unsigned start=app.menu.grid ? 35000000 : 42000000;
    if (now-app.menu.found<settle || (race && now-app.menu.start<start)) return;
    if (!app.menu.measure) {
        app.menu.measure=app.menu.last=app.menu.last_image=now;
        app.menu.vi=vi;
        app.menu.gx=gx;
        app.menu.interp=interp;
        return;
    }
    uint64_t gap=now-app.menu.last, elapsed=now-app.menu.measure;
    if (race) {
        bool moving=speedometer_active(pixels,stride);
        if (moving) app.menu.moving+=gap;
        if (app.menu.grid) grid_drive(pixels,stride,now,moving);
    }
    app.menu.last=now;
    if (gap>app.menu.longest) app.menu.longest=gap;
    if (gap>21000) ++app.menu.slow;
    if (elapsed<(app.menu.grid ? 45000000 : 10000000)) return;
    app.menu.active=false;
    if (race && !race_hud(pixels,stride)) {
        record("Race test lost HUD");
        return;
    }
    char line[256];
    unsigned generated=interp-app.menu.interp;
    snprintf(line,sizeof line,"%s %up %u ms VI=%u GX=%u over21ms=%u longest_us=%u"
             " interp=%u rendered=%u over12500us=%u image_max_us=%u",
             app.menu.grid ? "Grid start" : race ? "Single-player race" : "Player menu",
             app.stats.active_height,
             (unsigned)(elapsed/1000),vi-app.menu.vi,gx-app.menu.gx,
             app.menu.slow,(unsigned)app.menu.longest,generated,gx-app.menu.gx+generated,
             app.menu.slow_images,(unsigned)app.menu.longest_image);
    record(line);
    if (race) {
        snprintf(line,sizeof line,"%s speedometer active %u ms",app.menu.grid ? "Grid" : "Race",
                 (unsigned)(app.menu.moving/1000));
        record(line);
    }
}

static UiRect online_panel(const OnlineView *view,uint32_t *pixels,int stride) {
    Tuning controls=app.ui.tune;
    controls.wide_menus &= app.stats.active_widescreen;
    return online_draw_controls(view,pixels,stride,&controls);
}

// Capture only the game's own output. Publish a completed file so a local
// tools client never sees a partial image, even when the write is slow.
static void save_frame(const uint32_t *pixels,int stride,const char *name) {
    char path[512],tmp[512];
    int n=snprintf(path,sizeof path,"%s/%s",app.data,name);
    if (n<=0 || n+4>=(int)sizeof path) return;
    snprintf(tmp,sizeof tmp,"%s.tmp",path);
#ifdef MKDD_OPENGL
    static uint32_t *capture;
    if (gl_display_active()) {
        if (!capture) capture=malloc(1920*1080*4);
        if (capture && gl_display_capture(capture,1920,0)) {
            // The GL readback contains just the game. Include the online
            // panel in requested local captures as it appears on screen.
            if (app.ui.open || app.ui.pause_guide) ui_draw(&app.ui,capture,1920,&app.stats);
            else {
                const OnlineView *view=online_view();
                const NetTag *tags=view->phase==NET_RACE ? net_display_tags(view->seed) : NULL;
                if (tags) {
                    // Only this explicit local capture needs visibility on
                    // the CPU. Normal gameplay keeps the mask on the GPU.
                    NetTag visible[8];
                    memcpy(visible,tags,sizeof visible);
                    unsigned mask=gl_display_tag_mask();
                    for (unsigned i=0;i<8;i++) if (!(mask&(1u<<i))) visible[i].depth=0;
                    nameplates_draw(view,visible,capture,1920,app.stats.active_widescreen,0);
                }
                online_panel(view,capture,1920);
            }
            pixels=capture;
            stride=1920;
        }
    }
#endif
    FILE *file=fopen(tmp,"wb");
    if (!file) {record("Capture open failed"); return;}
    int ok=1;
    if (stride==1920) ok=fwrite(pixels,4,1920*1080,file)==1920*1080;
    else for (int y=0;y<1080 && ok;++y)
        ok=fwrite(pixels+y*stride,4,1920,file)==1920;
    if (fclose(file)) ok=0;
    if (ok && rename(tmp,path)) ok=0;
    if (!ok) remove(tmp);
    record(ok ? "Local frame saved" : "Capture write failed");
}

static void boot_progress(const uint32_t *pixels, int stride, uint64_t now, unsigned vi, unsigned gx) {
    if (now>=app.capture_poll) {
        app.capture_poll=now+500000;
        char marker[512];
        int n=snprintf(marker,sizeof marker,"%s/capture.once",app.data);
        if (n>0 && n<(int)sizeof marker && !remove(marker))
            save_frame(pixels,stride,"capture.bgra");
    }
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
    save_frame(pixels,stride,due==15 ? "boot-15.bgra" : "boot-30.bgra");
}
#endif

// From the online menu to the results. Player selection only offers it.
static bool online_play(void) {
#ifdef MKDD_GUEST
    unsigned phase=online_view()->phase;
    return phase!=NET_OFF && phase!=NET_HINT;
#else
    return false;
#endif
}

// Notices sent from the dashboard, across the top for eight seconds. One that
// arrives while notifications are off waits until they are switched on, and
// one that arrives during online play waits until it ends.
static void show_notice(uint64_t now) {
    Ui *u=&app.ui;
    bool allow=u->notifications && !online_play();
    if (!allow || now>=app.notice_end) u->notice[0]=0;
    if (allow && !u->notice[0] && reports_notice(u->notice,sizeof u->notice)) {
        app.notice_end=now+8000000;
        record("Notice shown");
    }
}

static void start_upload(void) {
    if (app.pack_setup==SETUP_MOD) setup_start_mod(app.data,app.image);
    else setup_start_pack(app.data);
}

void app_frame(uint32_t *dst, int stride, uint64_t now, const AppPad pads[4]) {
    uint32_t buttons = pads[0].connected ? pads[0].buttons : 0;
    unsigned pressed = buttons & ~app.previous;
    app.previous = buttons;
    if (app.pack_setup) {
        SetupStatus state;
        setup_poll(&state);
        if (!(pressed & (0x2000 | 0x100000))) {
            if (state.failed && (pressed & 0x4000)) {
                start_upload();
                setup_poll(&state);
            }
            setup_draw(dst,stride,&state,app.ui.tune.glyphs);
            return;
        }
        setup_stop();
        setup_poll(&state);
        if (state.complete && app.pack_setup==SETUP_MOD) {
            mods_list(app.data,app.ui.mods);
            app.ui.mod_changed=1;
        } else if (state.complete) ui_pack_installed(&app.ui);
        app.pack_setup = false;
        app.ui.wait_release = 1;
    }
    if (app.setup_active) {
        SetupStatus state;
        setup_poll(&state);
        if (!state.complete) {
            if (state.failed && (pressed&0x4000)) {
                setup_start(app.data);
                setup_poll(&state);
            }
            setup_draw(dst,stride,&state,app.ui.tune.glyphs);
            return;
        }
        setup_stop();
        app.setup_active=false;
        begin_game();
    }
    // The game reads its resolution once, when it starts. One-shot tests
    // have nobody to ask.
    if (app.stage==LOADING && !app.booted && app.ui.choose_resolution && !app.test_start && !app.menu.active) {
        unsigned held=buttons;
        if (pads[0].connected && !(held&0xf0)) {
            if (pads[0].ly<64) held|=0x10;
            else if (pads[0].ly>192) held|=0x40;
        }
        if (!app.choosing) app.ui.wait_release=1;
        app.choosing=ui_choose_resolution(&app.ui,held,now)!=0;
        if (app.choosing) {
            resolution_draw(dst,stride,app.ui.choice,app.ui.tune.glyphs);
            return;
        }
        app.stats.active_height=app.ui.render_height;
        record("Resolution chosen");
    }
    int consume = 0;
    app.ui.mod_online=online_play();
#ifdef MKDD_GUEST
    const OnlineView *online=online_view();
    if (app.stage==RUNNING) {
        unsigned menu_buttons=buttons;
        if ((online->phase==NET_MODE || online->phase==NET_FRIENDS || online->phase==NET_BOARD || online->phase==NET_COURSES ||
             online->phase==NET_TIMES || online->phase==NET_DRIVER || online->phase==NET_PARTNER ||
             online->phase==NET_KART || online->phase==NET_VOTE || online->phase==NET_CODE) &&
            pads[0].connected && !(buttons&0xf0)) {
            int x=(int)pads[0].lx-128, y=(int)pads[0].ly-128;
            if (abs(x)>abs(y) && abs(x)>64) menu_buttons|=x>0 ? 0x20 : 0x80;
            else if (abs(y)>64) menu_buttons|=y>0 ? 0x40 : 0x10;
        }
        consume=online_update(menu_buttons,now,app.data,app.save_user,
                              !app.ui.open && !app.ui.wait_release && !app.menu.active);
    }
    if (online->phase==NET_MODE && !app.previews) {
        course_previews_load(app.image);
        team_art_load(app.image);
        app.previews=true;
    }
    if (consume || online->phase==NET_RACE) app.ui.previous=buttons;
    else
#endif
        consume=ui_pad_input(&app.ui,pads,buttons,now);
    if (app.ui.mod_command) {
        int removing=app.ui.mod_command==2;
        if (!online_play() && mods_change(app.data,app.ui.mod_row-1,removing)) {
            mods_list(app.data,app.ui.mods);
            app.ui.mod_changed=1;
            if (removing) app.ui.mod_row=0;
        } else app.ui.mod_failed=1;
        app.ui.mod_command=0;
    }
    if (app.ui.upload_pack==SETUP_MOD && online_play()) app.ui.upload_pack=0;
    if (app.ui.upload_pack) {
        cancel_images();
        app.pack_setup=app.ui.upload_pack;
        app.ui.upload_pack = 0;
        start_upload();
    }
    app.stats.pad_mask = 0;
    for (unsigned i=0;i<4;++i)
        if (pads[i].connected) app.stats.pad_mask |= 1u<<i;
    unsigned vi=0, gx=0, interp=0;
#ifdef MKDD_GUEST
    if (app.stage==LOADING && (app.save_user<0 || app.save_user==0xff)) {
        app.stage=FAILED;
        app.failure="Save profile unavailable. Relaunch from a registered PS5 user.";
        reports_problem("Save profile unavailable");
        record("No registered launch profile");
    }
    if (app.stage==LOADING && !app.booted) {
        app.ui.controller_art=guest_controller_art();
        live_options(); // Respect a saved mute from the first audio block.
        if (app.test_start) app.test_time=now;
        record("Starting game");
        app.ui.pack_installed = guest_texture_pack(app.data, app.ui.hd_textures) != 0;
        app.ui.pack_active = app.ui.pack_installed && app.ui.hd_textures;
        mods_list(app.data,app.ui.mods);
        app.ui.mod_count=mods_mount(app.data,app.image,buttons&0x400);
        if (app.ui.mod_count) record(app.ui.mod_count>0 ? "Local mods mounted" : "Could not mount mods. Using disc.");
        record(app.stats.active_widescreen ? "Aspect 16:9" : "Aspect 4:3");
        app.sound = guest_boot(app.image, app.data, app.stats.active_height,
                               app.stats.active_widescreen, app.save_user);
        app.booted = app.sound>=0;
        if (!app.booted) {
            app.stage=FAILED;
            reports_problem(app.sound==GUEST_SAVE_FAILED ? "Memory card unavailable" : "Game startup failed");
        }
        if (app.sound==GUEST_SAVE_FAILED) {
            app.failure="Cannot open this save. Check storage and the memory card backup.";
            record("Memory card unavailable");
        } else record(!app.booted ? "Bad entry" : app.sound ? "Guest started with audio" : "Guest started silently");
    }
    if (app.booted) {
        if (!app.first_frame || app.ui.open) live_options();
        app.ui.stick_x=pads[0].connected ? (int)pads[0].lx-128 : 0;
        app.ui.stick_y=pads[0].connected ? (int)pads[0].ly-128 : 0;
        AppPad input[4];
        memcpy(input,pads,sizeof input);
        if (!buttons) app.blocked=false;
        int capture=consume || app.blocked;
        if (app.ui.editing) capture|=1<<app.ui.player;
        for (int i=0;i<4;i++) if (capture&(1<<i))
            input[i]=(AppPad){0,128,128,128,128,0,0,pads[i].connected};
        const AppPad *frame_input = input;
        // The worker takes over as soon as the one-shot intro ends.
        bool intro=app.menu.active && menu_intro(input,now,consume || app.blocked);
#ifdef __PROSPERO__
        if (!intro && ps5_capture_pad(capture)) frame_input=NULL;
#else
        (void)intro;
#endif
        // The filter benchmark has the same inputs as the short race.
        // Never write its temporary choices to the UI or settings file.
        bool filters=app.menu.active && app.menu.filters;
#ifdef MKDD_OPENGL
        /* Only a one-shot test requests GPU feedback. Use the retained
         * image before submitting the next one to avoid stalling the GPU. */
        static uint64_t next_probe;
        if (app.menu.active && now>=next_probe &&
            now-app.menu.start>=(app.menu.race ? 28000000u : 10000000u)) {
            gl_display_capture(dst,stride,app.menu.race ? 2 : 1);
            next_probe=now+100000;
        }
#endif
        app.stats.layout=guest_update(frame_input,dst,stride,
            filters ? 2 : app.ui.anti_aliasing,filters ? 2 : app.ui.sharpness);
        if (!app.ui.gpu) picture_apply(app.ui.picture,dst,stride,app.stats.layout!=FRAME_STANDARD);
        vi = guest_retraces();
        app.ui.pause_guide=guest_pause_guide();
        gx = guest_presented();
        interp = guest_interpolated();
        if (app.menu.active) menu_progress(dst,stride,now,vi,gx,interp);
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

#endif
    if (!app.mark || now<app.mark) {
        app.mark=now; app.samples=0;
        app.last_vi=vi; app.last_gx=gx; app.last_interp=interp;
    } else ++app.samples;
    if (now-app.mark>=500000) {
        float scale=1000000.f/(float)(now-app.mark);
        app.stats.fps=app.samples*scale;
        app.stats.sim_hz=(vi-app.last_vi)*scale;
        app.stats.gx_fps=(gx-app.last_gx)*scale;
        app.stats.interpolated_fps=(interp-app.last_interp)*scale;
        app.stats.audio_peak=app.audio_peak;
        app.audio_peak=0;
        app.mark=now; app.samples=0; app.last_vi=vi; app.last_gx=gx; app.last_interp=interp;
    }
    app.stats.stage = app.stage==FAILED ? "BOOT FAILED" : app.stage==LOADING ? "BOOTING" : "RUNNING";
    const bool images=app.ui.anonymous_logs && app.stage==RUNNING &&
                      app.first_frame && !app.pack_setup;
    if (images) {
        reports_screenshots(true);
        // A steady upload could slow the race for everyone in the room.
        reports_live_view(!online_play());
    } else cancel_images();
#ifdef MKDD_GUEST
    if (app.stage==RUNNING) {
        char stage[48];
        const unsigned target=guest_context(stage,sizeof stage);
        reports_game(gx,target,stage);
    }
#endif
    reports_tick(app.ui.anonymous_logs,now,(unsigned)(app.stats.gx_fps+.5f),
                 app.stats.active_height,app.stats.pad_mask,app.stats.pc,app.stage);
    app.stats.log_status=status();
    app.ui.update=reports_update();
    if (app.ui.check_update) {
        app.ui.check_update=0;
        reports_check_update();
    }
    if (app.stage!=RUNNING) {
        for (int y=0;y<1080;y++) memset(dst+stride*y,0,1920*sizeof *dst);
        if (app.stage==FAILED)
            ui_label(dst,stride,230,550,38,0xffffffff,
                     app.failure ? app.failure : "Game startup failed. Check the local boot log.");
        return;
    }
    if (images) game_images(dst,stride,now);
#ifdef MKDD_GUEST
    if (online->phase==NET_RACE && !app.ui.open)
        nameplates_draw(online,net_display_tags(online->seed),dst,stride,app.stats.active_widescreen,app.ui.gpu);
#endif
    show_notice(now);
    UiPanels panels=ui_draw(&app.ui,dst,stride,&app.stats);
#ifdef MKDD_GUEST
    if (online->phase!=NET_OFF && !app.ui.open) {
        UiRect net=online_panel(online,dst,stride);
        if (net.w && panels.count<5) panels.rects[panels.count++]=net;
    }
#endif
#ifdef MKDD_OPENGL
    /* Only the opaque panels are transferred. Leave the 3D image on the GPU. */
    for (int i=0;i<panels.count;++i) {
        UiRect r=panels.rects[i];
        gl_display_overlay(dst,r.x,r.y,r.w,r.h);
    }
#else
    (void)panels;
#endif
#ifdef MKDD_GUEST
    boot_progress(dst,stride,now,vi,gx);
#endif
}

void app_rumble(uint64_t now,uint8_t levels[4]) {
    memset(levels,0,4);
#ifdef MKDD_GUEST
    if (app.stage!=RUNNING || !app.booted) return;
    unsigned motors=guest_motor_mask();
    if (app.pack_setup || app.menu.active) return;
    const OnlineView *v=online_view();
    const int online=v->phase==NET_RACE;
    if (app.ui.open) {
        motors=now<app.ui.test_until ? 1u<<app.ui.player : 0;
    } else if (v->phase!=NET_OFF && !online) return;
    rumble_levels(&app.ui.tune,motors,app.stats.pad_mask,online,v->seat,levels);
#else
    (void)now;
#endif
}

void app_shutdown(void) {
    cancel_images();
    if (app.setup_active || app.pack_setup) setup_stop();
    reports_shutdown();
#ifdef MKDD_GUEST
    online_stop();
    course_previews_load(NULL);
    team_art_load(NULL);
    if (app.booted) guest_shutdown();
    mods_close();
#endif
    record("Closing");
}
