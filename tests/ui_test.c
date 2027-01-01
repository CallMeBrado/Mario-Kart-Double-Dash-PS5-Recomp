/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>

enum {
    UP = 0x10, RIGHT = 0x20, DOWN = 0x40, LEFT = 0x80, L1 = 0x400, R1 = 0x800,
    CIRCLE = 0x2000, CROSS = 0x4000, SQUARE = 0x8000, TOUCH = 0x100000, STRIDE = 1952, H = 1080
};
static uint64_t us;

static int input(Ui *ui, unsigned b)
{
    us += 1000;
    return ui_input(ui, b, us);
}

static void tap(Ui *ui, unsigned b)
{
    assert(input(ui, b));
    input(ui, 0);
}

static void open_menu(Ui *ui)
{
    assert(input(ui, TOUCH));
    us += 998999;
    assert(input(ui, TOUCH) && !ui->open);
    assert(ui_input(ui, TOUCH, ++us) && ui->open);
    assert(input(ui, TOUCH) && ui->open);
    input(ui, 0);
}

static void test_player_settings(const char *path)
{
    FILE *file=fopen(path,"wx");
    assert(file);
    fputs("bind_gas = 13\nbind_brake = 14\ntrigger = 173\n"
          "controller_2 = 1 0 15 64 234 70 111111111111\n"
          "controller_3 = 9 4 15 64 234 70 edfcb8934567\n"
          "controller_4 = 1 0 15 64 234 999 incomplete\n",file);
    assert(!fclose(file));
    Ui u,saved;
    ui_init(&u,path);
    for (int i=0;i<4;i++) {
        assert(u.tune.pad[i].layout==LAYOUT_CUSTOM);
        assert(u.tune.pad[i].keys[0]==13 && u.tune.pad[i].trigger==173);
    }
    open_menu(&u);
    tap(&u,L1); tap(&u,L1);
    tap(&u,RIGHT); // P2
    tap(&u,DOWN); tap(&u,LEFT); // Modern
    PadConfig *p=&u.tune.pad[1];
    assert(p->layout==LAYOUT_MODERN && p->trigger==MODERN_TRIGGER);
    assert(!memcmp(p->keys,modern_keys,BIND_COUNT));
    tap(&u,RIGHT); // restore original custom map
    assert(p->layout==LAYOUT_CUSTOM && p->keys[0]==13 && p->trigger==173);
    tap(&u,LEFT);tap(&u,DOWN);tap(&u,CROSS);
    assert(u.editing && u.binding==0);
    tap(&u,CROSS);
    assert(u.listen);
    AppPad slots[4]={0};
    slots[1].connected=1;
    slots[1].buttons=SQUARE;
    ui_pad_input(&u,slots,0,++us);
    input(&u,0);
    assert(!u.listen && p->layout==LAYOUT_CUSTOM && p->keys[0]==15 && p->keys[2]==9);
    tap(&u,UP); assert(u.binding==BIND_COUNT-1);
    tap(&u,CIRCLE);
    tap(&u,DOWN); tap(&u,RIGHT);assert(u.tune.glyphs==STYLE_XBOX);
    tap(&u,RIGHT);assert(u.tune.glyphs==STYLE_GC);
    tap(&u,DOWN);tap(&u,LEFT);
    tap(&u,DOWN);tap(&u,CROSS);
    assert(u.test_until>us && p->rumble==DEFAULT_RUMBLE-5);
    us=u.test_until;
    input(&u,0);
    assert(!u.test_until);
    ui_init(&saved,path);
    assert(saved.tune.glyphs==STYLE_GC);
    assert(!memcmp(saved.tune.pad,u.tune.pad,sizeof u.tune.pad));
    for (int i=0;i<4;i++) if (i!=1)
        assert(saved.tune.pad[i].keys[0]==13 && saved.tune.pad[i].rumble==DEFAULT_RUMBLE);
    char hint[128];
    assert(!strcmp(pad_hint(hint,sizeof hint,STYLE_XBOX,"Cross Circle Triangle Square L1 R1 L2 R2"),
                   "A B Y X LB RB LT RT"));
    assert(!strcmp(pad_hint(hint,sizeof hint,STYLE_GC,"Options R1 L2 R2"),"Start Z L R"));
    assert(!remove(path));
}

static int saved_text(const char *path, const char *text)
{
    char all[4096];
    FILE *file = fopen(path, "r");
    assert(file);
    size_t n = fread(all, 1, sizeof all - 1, file);
    assert(n && n < sizeof all - 1 && !fclose(file));
    all[n] = 0;
    return strstr(all, text) != NULL;
}

static void test_menu(Ui *ui, const char *path)
{
    ui_init(ui, path);
    assert(!ui->open && ui->show_fps && !ui->show_debug && !ui->anonymous_logs);
    assert(ui->target_fps == 60 && ui->render_height == 448);
    assert(ui->widescreen);
    assert(ui->anti_aliasing == 0 && ui->sharpness == 0);
    assert(!input(ui, CROSS));
    tap(ui, TOUCH);
    assert(!ui->open);
    open_menu(ui);
    tap(ui, RIGHT);
    assert(ui->target_fps == 120);
    tap(ui, CROSS);
    assert(ui->target_fps == 30);
    tap(ui, LEFT);
    assert(ui->target_fps == 120);
    tap(ui, DOWN);
    Ui saved;
    tap(ui, LEFT);
    ui_init(&saved, path);
    assert(ui->render_height == 2160 && saved.render_height == 2160 && saved.widescreen);
    tap(ui, RIGHT);
    assert(ui->render_height == 448);
    const int heights[] = {720, 900, 1080, 1296, 1440, 2160, 448, 720, 900, 1080, 1296};
    for (unsigned i = 0; i < sizeof heights / sizeof heights[0]; ++i) {
        tap(ui, RIGHT);
        assert(ui->render_height == heights[i]);
    }
    tap(ui, DOWN);
    assert(input(ui, CROSS) && !ui->widescreen);
    us += 500000;
    assert(input(ui, CROSS) && !ui->widescreen);
    input(ui, 0);
    ui_init(&saved, path);
    assert(!saved.widescreen && saved.render_height == 1296 && saved.target_fps == 120);
    assert(!saved.anonymous_logs);
    tap(ui, LEFT);
    assert(ui->widescreen);
    tap(ui, DOWN);
    assert(input(ui, CROSS) && ui->anti_aliasing == 1);
    us += 500000;
    assert(input(ui, CROSS) && ui->anti_aliasing == 1);
    input(ui, 0);
    tap(ui, RIGHT);
    assert(ui->anti_aliasing == 2 && !ui->sharpness);
    tap(ui, CROSS);
    assert(!ui->anti_aliasing);
    tap(ui, LEFT);
    assert(ui->anti_aliasing == 2);
    tap(ui, DOWN);
    tap(ui, LEFT);
    assert(ui->sharpness == 2);
    tap(ui, RIGHT);
    assert(!ui->sharpness);
    tap(ui, CROSS);
    assert(ui->sharpness == 1 && ui->anti_aliasing == 2 && !ui->save_failed);
    ui_init(&saved, path);
    assert(saved.widescreen && saved.anti_aliasing == 2 && saved.sharpness == 1);
    assert(!saved.anonymous_logs);
    tap(ui, DOWN);
    assert(ui->row == 5 && !ui->pack_installed && ui->hd_textures);
    tap(ui, CROSS);
    assert(ui->upload_pack);
    ui->upload_pack = 0;
    ui_pack_installed(ui);
    assert(ui->pack_installed && ui->pack_changed && !ui->save_failed);
    tap(ui, CROSS);
    ui_init(&saved, path);
    assert(!ui->hd_textures && !saved.hd_textures);
    tap(ui, RIGHT);
    ui_init(&saved, path);
    assert(ui->hd_textures && saved.hd_textures);
    tap(ui, DOWN);
    assert(ui->row == 6);
    tap(ui, DOWN);
    assert(ui->row == 0);
    tap(ui, R1);
    assert(ui->tab==1 && ui->anisotropy==1 && ui->interpolation);
    tap(ui,RIGHT);
    assert(ui->anisotropy==1);
    ui->gpu=1;
    ui->max_anisotropy=8;
    tap(ui,LEFT);
    assert(ui->anisotropy==8);
    tap(ui,RIGHT);
    assert(ui->anisotropy==1);
    tap(ui,RIGHT);
    tap(ui,DOWN);
    tap(ui,CROSS);
    assert(!ui->interpolation && ui->target_fps==120);
    tap(ui,DOWN);
    tap(ui,LEFT);
    tap(ui,DOWN);
    tap(ui,RIGHT);
    tap(ui,DOWN);
    tap(ui,LEFT);
    ui_init(&saved,path);
    assert(saved.picture.brightness==95 && saved.picture.contrast==105 && saved.picture.saturation==95);
    assert(!saved.interpolation && saved.anisotropy==2);
    tap(ui,SQUARE);
    assert(ui->picture.saturation==100 && ui->picture.contrast==105);
    tap(ui,R1);
    assert(ui->tab==2 && ui->volume==100 && ui->dead_zone==15 && ui->sensitivity==100);
    tap(ui,LEFT);
    tap(ui,DOWN);
    tap(ui,RIGHT);
    tap(ui,DOWN);
    tap(ui,LEFT);
    ui_init(&saved,path);
    assert(saved.volume==95 && saved.dead_zone==16 && saved.sensitivity==95);
    tap(ui,SQUARE);
    assert(ui->sensitivity==100 && ui->dead_zone==16 && !ui->anonymous_logs);
    tap(ui,L1); tap(ui,L1); tap(ui,L1);
    assert(ui->tab==6);
    tap(ui, CROSS);
    assert(!ui->show_fps);
    tap(ui, DOWN);
    tap(ui, LEFT);
    assert(ui->show_debug);
    tap(ui, DOWN);
    assert(input(ui, CROSS) && ui->anonymous_logs);
    us += 500000;
    assert(input(ui, CROSS) && ui->anonymous_logs);
    assert(!ui->save_failed);
    ui_init(&saved, path);
    assert(!saved.show_fps && saved.show_debug && saved.anonymous_logs);
    assert(saved.target_fps == 120 && saved.render_height == 1296);
    assert(saved.anti_aliasing == 2 && saved.sharpness == 1);
    tap(ui, RIGHT);
    assert(!ui->anonymous_logs);
    ui_init(&saved, path);
    assert(!saved.anonymous_logs);
    tap(ui, DOWN);
    tap(ui, CROSS);
    ui_init(&saved, path);
    assert(!ui->notifications && !saved.notifications && !saved.anonymous_logs);
    tap(ui, SQUARE);
    assert(!ui->notifications);
    tap(ui, LEFT);
    ui_init(&saved, path);
    assert(ui->notifications && saved.notifications);
    tap(ui, DOWN);
    tap(ui, CROSS);
    assert(ui->upload_pack);
    ui->upload_pack = 0;
    /* One reporting toggle, then notifications, textures, updates, mods and Close. */
    tap(ui, DOWN);
    tap(ui, RIGHT);
    assert(ui->row==5 && !ui->updates_page && !ui->check_update);
    tap(ui, DOWN);
    assert(ui->row==6);
    tap(ui,CROSS);
    assert(ui->mods_page);
    tap(ui,CROSS);
    assert(ui->upload_pack==2);
    ui->upload_pack=0;
    strcpy(ui->mods[2].name,"Local pack");
    ui->mods[2].files=1;
    tap(ui,DOWN);
    assert(ui->mod_row==3);
    tap(ui,CROSS);
    assert(ui->mod_command==1);
    ui->mod_command=0;
    tap(ui,SQUARE);
    assert(ui->mod_confirm);
    tap(ui,CIRCLE);
    assert(!ui->mod_confirm && !ui->mod_command);
    tap(ui,SQUARE); tap(ui,SQUARE);
    assert(ui->mod_command==2);
    ui->mod_command=0;
    ui->mod_online=1;
    tap(ui,CROSS); tap(ui,SQUARE); tap(ui,DOWN); tap(ui,CROSS);
    assert(!ui->mod_command && !ui->mod_confirm && !ui->upload_pack);
    ui->mod_online=0;
    tap(ui,CIRCLE);
    assert(!ui->mods_page && ui->row==6);
    tap(ui,DOWN);
    assert(ui->row==7);
    tap(ui, DOWN);
    assert(ui->row==0);
    tap(ui, DOWN); tap(ui, DOWN); tap(ui, CROSS);
    ui_init(&saved,path);
    assert(ui->row==2 && saved.anonymous_logs);
    assert(saved_text(path,"anonymous_logs = 1\n") && !saved_text(path,"game_screenshots"));
    tap(ui, CROSS);
    ui_init(&saved,path);
    assert(!ui->anonymous_logs && !saved.anonymous_logs);
    tap(ui,L1); tap(ui,L1); tap(ui,L1);
    assert(ui->tab==3);
    tap(ui,DOWN); tap(ui,LEFT); tap(ui,DOWN); tap(ui,LEFT); tap(ui,DOWN); tap(ui,LEFT);
    ui_init(&saved,path);
    assert(saved.tune.music==95 && saved.tune.engine==95 && saved.tune.effects==95);
    tap(ui,R1); tap(ui,RIGHT); tap(ui,DOWN); tap(ui,RIGHT); tap(ui,DOWN); tap(ui,LEFT);
    tap(ui,DOWN); tap(ui,RIGHT); tap(ui,DOWN); tap(ui,LEFT);
    ui_init(&saved,path);
    assert(saved.tune.fov==105 && saved.tune.distance==105 && saved.tune.hud_scale==95);
    assert(saved.tune.hud_x==52 && saved.tune.hud_y==48);
    assert(saved.tune.wide_menus);
    tap(ui,DOWN); tap(ui,CROSS);
    ui_init(&saved,path);
    assert(!saved.tune.wide_menus && saved.widescreen);
    tap(ui,SQUARE);
    ui_init(&saved,path);
    assert(saved.tune.wide_menus);
    tap(ui,R1); tap(ui,DOWN); tap(ui,DOWN); tap(ui,CROSS); tap(ui,CROSS);
    assert(ui->listen);
    tap(ui,CIRCLE);
    ui_init(&saved,path);
    assert(!ui->listen && saved.tune.pad[0].keys[0]==13 && saved.tune.pad[0].keys[1]==14);
    tap(ui,CROSS); tap(ui,TOUCH);
    assert(!ui->listen && ui->open);
    tap(ui,CIRCLE);
    for (int i=0;i<3;i++) tap(ui,DOWN);
    tap(ui,DOWN); tap(ui,RIGHT); tap(ui,DOWN); tap(ui,RIGHT); tap(ui,DOWN); tap(ui,LEFT);
    ui_init(&saved,path);
    assert(saved.tune.pad[0].swap_sticks && saved.tune.pad[0].right_dead==16 && saved.tune.pad[0].trigger==229);
    tap(ui,DOWN); tap(ui,CROSS);
    ui_init(&saved,path);
    assert(!saved.tune.pad[0].swap_sticks && saved.tune.pad[0].keys[0]==14 && saved.tune.pad[0].keys[1]==13);
    tap(ui,R1);
    tap(ui,R1);
    assert(ui->tab==0);
    tap(ui, UP);
    assert(input(ui, CROSS) && !ui->open);
    assert(input(ui, CROSS) && !ui->open);
    assert(!input(ui, 0));
    open_menu(ui);
    tap(ui, CIRCLE);
    assert(!ui->open);
    open_menu(ui);
    tap(ui, TOUCH);
    assert(!ui->open);
}

static int restart_warning(const uint32_t *p)
{
    for (int y = 210; y < 280; ++y)
        for (int x = 740; x < 1410; ++x)
            if (p[y * STRIDE + x] == 0xffffd678) return 1;
    return 0;
}

static void check_hud(const uint32_t *p, int x, int y, const char *expected)
{
    uint32_t text[14 * STRIDE] = {0};
    ui_text(text, STRIDE, 0, 0, 2, 1, expected);
    for (int j = 0; j < 14; ++j)
        for (int i = 0; i < (int)strlen(expected) * 12; ++i)
            assert((p[(y + j) * STRIDE + x + i] == 0xffe0e0e0) == text[j * STRIDE + i]);
}

static void test_label_reuse(void)
{
    enum { ROWS=142 };
    static uint32_t first[ROWS][STRIDE], next[ROWS][STRIDE];
    /* Different sizes, clipped starts, repeated masks and oversized text
     * that goes through the direct drawing path. */
    for (int pass=0;pass<2;pass++) {
        uint32_t *dst=pass ? next[0] : first[0];
        memset(dst,0x48,sizeof first);
        ui_label(dst,STRIDE,-5,58,31,0xfff0bc12,"Grid 1 / 8");
        ui_label(dst,STRIDE,300,58,31,0xffabc480,"Grid 1 / 8");
        ui_label(dst,STRIDE,650,100,90,0xffffffff,"Results");
        ui_label(dst,STRIDE,1790,95,45,0xff11aaff,"Cup champion");
        if (!pass) {
            for (int size=14;size<70;size++)
                ui_label(next[0],STRIDE,0,91,size,0xff000000,"0123456789 ABCDEFGHIJKLMNOPQRSTUVWXYZ");
        }
    }
    assert(!memcmp(first,next,sizeof first));
}

static void test_draw(void)
{
    static uint32_t fb[H + 2][STRIDE];
    uint32_t *p = fb[1];
    Ui ui;
    ui_init(&ui, NULL);
    UiStats stats = {120.f, 60.f, 5, 120, "Test boot", 0x80003154, 1080, "Off", 60.f, 0.f, 32000, 1, 0};
    ui.render_height = stats.active_height;
    UiPanels panels = ui_draw(&ui, p, STRIDE, &stats);
    assert(panels.count == 1 && panels.rects[0].x == 1780);
    assert(ui.anonymous_logs);
    ui.show_fps=0;
    assert(ui_draw(&ui,p,STRIDE,&stats).count==0);
    ui.anonymous_logs=0;
    assert(ui_draw(&ui,p,STRIDE,&stats).count==0);
    ui.anonymous_logs=ui.show_fps=1;
    memset(p,0,STRIDE*180*sizeof *p);
    ui_draw(&ui,p,STRIDE,&stats);
    assert(p[3 * STRIDE + 12] == 0);
    assert(p[3 * STRIDE + 1920 - 12 - 128] == 0xff585858);
    // Repeated output updates must not inflate the FPS counter.
    check_hud(p, 1788, 11, "FPS 60.0");
    stats.interpolated_fps = 60.f;
    ui_draw(&ui, p, STRIDE, &stats);
    check_hud(p, 1788, 11, "FPS 120.0");
    stats.interpolated_fps = 45.f;
    open_menu(&ui);
    ui.show_debug = 1;
    stats.layout = FRAME_WIDE;
    stats.log_status = "Failed, will retry";
    memset(p, 0, 180 * STRIDE * sizeof *p);
    panels = ui_draw(&ui, p, STRIDE, &stats);
    assert(panels.count == 3);
    assert(p[3 * STRIDE + 12] == 0xff585858 && p[3 * STRIDE + 1907] == 0xff585858);
    check_hud(p, 1788, 11, "FPS 105.0");
    // Verify both GL upload regions and all software pixels. No part of the
    // strip can overlap the split-screen player badges or the race HUD.
    for (int i = 1; i < panels.count; ++i) {
        UiRect r = panels.rects[i];
        assert(r.x == (i == 1 ? 1780 : 12) && r.y == 3);
        assert(r.w == (i == 1 ? 128 : 756) && r.h == 30);
    }
    for (int y = 0; y < 180; ++y) for (int x = 0; x < 1920; ++x) {
        int panel = y >= 3 && y < 33 && ((x >= 12 && x < 768) || (x >= 1780 && x < 1908));
        assert((p[y * STRIDE + x] != 0) == panel);
    }
    uint32_t expected[34 * STRIDE] = {0};
    ui_label(expected, STRIDE, 20, 16, 14, 0xffffffff, "FPS 105.0 GAME 60.0 INTERP 45.0");
    ui_label(expected, STRIDE, 306, 16, 14, 0xffffffff, "OUT 120.0 FPS   VI 60.0 HZ");
    for (int y = 4; y <= 16; ++y) for (int x = 20; x < 510; ++x)
        if (expected[y * STRIDE + x] == 0xffffffff) assert(p[y * STRIDE + x] == 0xffffffff);
    stats.layout = FRAME_WIDE_RESULTS;
    memset(p, 0, 180 * STRIDE * sizeof *p);
    panels = ui_draw(&ui, p, STRIDE, &stats);
    assert(panels.rects[2].x == 12 && panels.rects[2].w == 216);
    assert(p[24 * STRIDE + 12] == 0xff585858);
    assert(p[24 * STRIDE + 240] == 0 && p[24 * STRIDE + 340] == 0);
    assert(p[3 * STRIDE + 1780] == 0xff585858);
    stats.layout = FRAME_STANDARD;
    memset(p, 0, 180 * STRIDE * sizeof *p);
    ui_draw(&ui, p, STRIDE, &stats);
    assert(p[3 * STRIDE + 12] == 0xff585858);
    assert(p[220 * STRIDE + 500] == 0xff263480);
    assert(!restart_warning(p));
    /* The label area stops 600 px from its origin. Leave space for arrows. */
    assert(ui_label_width(25, "Widescreen") < 600);
    assert(ui_label_width(23, "On (16:9)") < 180);
    assert(ui_label_width(23, "Off (4:3)") < 180);
    assert(ui_label_width(23, "2160p (4K)") < 180);
    assert(ui_label_width(25, "Anti-aliasing") < 600);
    assert(ui_label_width(25, "Sharpness") < 600);
    assert(ui_label_width(23, "High") < 180);
    assert(ui_label_width(23, "Low") < 180);
    assert(ui_label_width(19, "The frame rate cap changes display timing without changing game speed.") < 888);
    assert(ui_label_width(19, "Restart to request 120 Hz. Interpolation needs a compatible display.") < 888);
    assert(ui_label_width(19, "OpenGL interpolates race frames at 120 Hz. Game speed stays the same.") < 888);
    assert(ui_label_width(19, "16:9 shows more of the track on both sides. Restart to apply.") < 888);
    assert(ui_label_width(19, "Shares performance data and periodic game screenshots. Off stops both.") < 888);
    assert(ui_label_width(19, "Shows new versions and messages from the maintainer outside online play.") < 888);
    assert(ui_label_width(19, "Messages arrive with reports. Turn on Send anonymous logs to get them.") < 888);
    assert(ui_label_width(19, "Reporting is off. No performance data or screenshots are sent.") < 888);
    assert(ui_label_width(21, "Current render size    2160p  16:9        Display    60 Hz  (limits frame rate)") < 888);
    tap(&ui, DOWN);
    ui.render_height = 2160;
    ui_draw(&ui, p, STRIDE, &stats);
    assert(restart_warning(p));
    stats.active_height = 2160;
    ui_draw(&ui, p, STRIDE, &stats);
    assert(!restart_warning(p));
    tap(&ui, DOWN);
    tap(&ui, RIGHT);
    ui_draw(&ui, p, STRIDE, &stats);
    assert(!ui.widescreen && restart_warning(p));
    assert(p[(200 + 184 + 46 * 2 - 3) * STRIDE + 960] == 0xff00a8ff);
    tap(&ui, CROSS);
    tap(&ui, DOWN);
    tap(&ui, LEFT);
    ui_draw(&ui, p, STRIDE, &stats);
    assert(ui.widescreen && !restart_warning(p));
    assert(p[(200 + 184 + 46 * 3 - 3) * STRIDE + 960] == 0xff00a8ff);
    tap(&ui, DOWN);
    tap(&ui, RIGHT);
    ui_draw(&ui, p, STRIDE, &stats);
    assert(p[(200 + 184 + 46 * 4 - 3) * STRIDE + 960] == 0xff00a8ff);
    tap(&ui, R1);
    ui_draw(&ui, p, STRIDE, &stats);
    ui.max_anisotropy=16;ui.gpu=1;
    ui.stick_x=-128;ui.stick_y=127;
    for (int i=0;i<7;i++) {
        for (int j=0;j<8;j++) {
            ui_draw(&ui,p,STRIDE,&stats);
            tap(&ui,DOWN);
        }
        tap(&ui,R1);
    }
    assert(ui_label_width(60, "AAA") == 123);
    ui_label(p, STRIDE, -20, 10, 60, 0xffffffff, "Cut at top left");
    ui_text(p, STRIDE, 1910, 1075, 4, 0xffffffff, "Cut at bottom right");
    for (int i = 0; i < STRIDE; ++i) assert(!fb[0][i] && !fb[H + 1][i]);
    for (int j = 1; j <= H; ++j)
        for (int i = 1920; i < STRIDE; ++i) assert(!fb[j][i]);
}

static unsigned painted(const uint32_t *p, UiRect r)
{
    unsigned hash=2166136261u;
    for (int y=r.y;y<r.y+r.h;y++) for (int x=r.x;x<r.x+r.w;x++) hash=(hash^p[STRIDE*y+x])*16777619u;
    return hash;
}

static void test_notice(void)
{
    static uint32_t p[H * STRIDE];
    UiStats stats = {.gx_fps = 60.f, .display_hz = 60, .active_height = 448, .active_widescreen = 1};
    Ui ui;
    ui_init(&ui, NULL);
    ui.open = ui.show_debug = 1;
    memset(ui.notice, 'W', sizeof ui.notice - 1);
    /* Clear of the menu and counters, at any text length and in every layout. */
    for (int layout = FRAME_STANDARD; layout <= FRAME_WIDE_RESULTS; ++layout) {
        stats.layout = layout;
        UiPanels out = ui_draw(&ui, p, STRIDE, &stats);
        assert(out.count == 4);
        for (int i = 0; i < 4; ++i) for (int j = 0; j < i; ++j) {
            UiRect a = out.rects[i], b = out.rects[j];
            assert(a.x + a.w <= b.x || b.x + b.w <= a.x || a.y + a.h <= b.y || b.y + b.h <= a.y);
        }
        /* The player selection prompt starts at y=164. */
        UiRect r = out.rects[1];
        assert(r.y + r.h < 164);
        for (int y = r.y + 3; y < r.y + r.h - 3; ++y)
            for (int x = r.x + r.w - 30; x < r.x + r.w - 3; ++x)
                assert(p[STRIDE * y + x] == p[STRIDE * (r.y + 3) + x]);
    }
    ui.notice[0] = 0;
    assert(ui_draw(&ui, p, STRIDE, &stats).count == 3);
}

static void test_updates(void)
{
    static uint32_t p[H * STRIDE];
    static ReportUpdate update;
    const UiStats stats = {.active_height = 448, .active_widescreen = 1};
    Ui ui;
    ui_init(&ui, NULL);
    ui.show_fps = 0;
    ui.update = &update;
    open_menu(&ui);
    tap(&ui, L1);
    for (int i = 0; i < 5; ++i) tap(&ui, DOWN);
    tap(&ui, CROSS);
    assert(ui.updates_page && ui.check_update);
    ui.check_update = 0;
    strcpy(update.latest, "1.2.3");
    unsigned seen[UPDATE_FAILED + 1];
    for (int s = 0; s <= UPDATE_FAILED; ++s) {
        update.state = s;
        UiPanels out = ui_draw(&ui, p, STRIDE, &stats);
        assert(out.count == 1);
        seen[s] = painted(p, out.rects[0]);
        for (int i = 0; i < s; ++i) assert(seen[i] != seen[s]);
    }
    /* Long notes scroll to the end and stop. Every line stays in the box. */
    update.state = UPDATE_AVAILABLE;
    size_t n = 0;
    for (int i = 0; i < 25; ++i) n += (size_t)snprintf(update.notes + n, sizeof update.notes - n,
        "- Item %d fixes a longer problem that needs more than a single line to describe in full\n", i);
    memset(update.notes + n, 'W', sizeof update.notes - n - 1);
    unsigned page = painted(p, ui_draw(&ui, p, STRIDE, &stats).rects[0]);
    for (int i = 0; i < 160; ++i) {
        int before = ui.scroll;
        tap(&ui, DOWN);
        UiRect r = ui_draw(&ui, p, STRIDE, &stats).rects[0];
        for (int y = r.y + 250; y < r.y + 590; ++y)
            for (int x = r.x + r.w - 62; x < r.x + r.w - 40; ++x) assert(p[STRIDE * y + x] == 0xfff7f8fa);
        unsigned next = painted(p, r);
        assert((ui.scroll != before) == (next != page));
        page = next;
    }
    assert(ui.scroll > 30 && ui.scroll < 150);
    int last = ui.scroll;
    tap(&ui, UP);
    assert(ui.scroll == last - 1 && !ui.check_update);
    tap(&ui, CROSS);
    assert(ui.check_update && !ui.scroll && ui.updates_page);
    tap(&ui, CIRCLE);
    assert(ui.open && !ui.updates_page && ui.row == 5);
    tap(&ui, CIRCLE);
    assert(!ui.open);
}

/* Asked once. Players from earlier versions who left 448p are not asked. */
static void test_choice(const char *path)
{
    static const struct { const char *text; int ask, height; } saved[] = {
        {NULL, 1, 448}, {"render_height = 448\n", 1, 448}, {"frame_cap = 120\n", 1, 448},
        {"render_height = 2160\n", 0, 2160}, {"render_height = 448\nresolution_chosen = 1\n", 0, 448},
        {"resolution_chosen = 1\nrender_height = 448\n", 0, 448}, {"resolution_chosen = 2\n", 1, 448},
    };
    Ui ui;
    for (unsigned i = 0; i < sizeof saved / sizeof saved[0]; ++i) {
        remove(path);
        FILE *file = saved[i].text ? fopen(path, "w") : NULL;
        if (file) assert(fputs(saved[i].text, file) >= 0 && !fclose(file));
        ui_init(&ui, path);
        assert(ui.choose_resolution == saved[i].ask && ui.render_height == saved[i].height);
    }
    for (int i = 0; i < RESOLUTION_CHOICES; ++i) {
        assert(!remove(path));
        ui_init(&ui, path);
        assert(resolution_choices[ui.choice] == RECOMMENDED_HEIGHT);
        ui.wait_release = 1;
        assert(ui_choose_resolution(&ui, CROSS, us) && ui_choose_resolution(&ui, 0, us));
        assert(ui_choose_resolution(&ui, CIRCLE | TOUCH | SQUARE, us) && ui.choose_resolution);
        for (int n = 0; n < i; ++n)
            assert(ui_choose_resolution(&ui, DOWN, ++us) && ui_choose_resolution(&ui, 0, ++us));
        const int height = resolution_choices[(1 + i) % RESOLUTION_CHOICES];
        assert(!ui_choose_resolution(&ui, CROSS, ++us) && ui.render_height == height && !ui.save_failed);
        ui_init(&ui, path);
        assert(!ui.choose_resolution && ui.render_height == height && ui.target_fps == 60 && ui.anonymous_logs);
    }
}

int main(int argc, char **argv)
{
    if (argc != 2) {
        fprintf(stderr, "Usage: ui_test <new temporary ini file>\n");
        return 2;
    }
    Ui ui;
    ui_init(&ui, NULL);
    assert(ui.widescreen && ui.anonymous_logs && !ui.anti_aliasing && !ui.sharpness);
    ui_init(&ui, argv[1]);
    assert(ui.widescreen && ui.anonymous_logs);
    FILE *file = fopen(argv[1], "wx");
    if (!file) {
        fprintf(stderr, "Use an unused path for test settings.\n");
        return 2;
    }
    /* Existing settings from before widescreen default to 16:9. */
    fputs("render_height=1440\nframe_cap=60\nanti_aliasing=1\nsharpness=2\nanonymous_logs=0\n", file);
    assert(!fclose(file));
    ui_init(&ui, argv[1]);
    assert(ui.widescreen && ui.render_height == 1440 && ui.target_fps == 60);
    assert(ui.anti_aliasing == 1 && ui.sharpness == 2 && !ui.anonymous_logs && ui.notifications);
    /* The separate screenshot preference from v1.0.1 has no effect either way. */
    for (int logs = 0; logs < 2; ++logs) {
        file = fopen(argv[1], "w");
        assert(file && fprintf(file, "anonymous_logs = %d\ngame_screenshots = %d\n", logs, !logs) > 0);
        assert(!fclose(file));
        ui_init(&ui, argv[1]);
        assert(ui.anonymous_logs == logs);
    }
    file = fopen(argv[1], "w");
    assert(file);
    fputs("anisotropy=3\ninterpolation=3\nvolume=101\ndead_zone=33\nsensitivity=151\n"
          "brightness=49\ncontrast=1000\nsaturation=-1\n"
          "widescreen=2\nwidescreen=-1\nwidescreen=0bad\n"
          "render_height=999\nframe_cap=121\nanti_aliasing=3\nsharpness=3\n"
          "anti_aliasing=-1\nsharpness=-2\nanti_aliasing=1bad\nsharpness=2.5\n"
          "game_screenshots=1\ngame_screenshots=2\nunknown_setting=1\n"
          "anonymous_logs=1bad\nanonymous_logs=-1\n"
          "notifications=2\nnotifications=-1\n"
          "anonymous_logs=100000\nfps_counter=5\ndebug_info=2\n", file);
    assert(!fclose(file));
    test_menu(&ui, argv[1]);
    ui_init(&ui,argv[1]);
    open_menu(&ui);
    tap(&ui,R1);
    for (int i=0;i<5;i++) tap(&ui,DOWN);
    tap(&ui,RIGHT);
    assert(ui.render_height==1440 && ui.target_fps==120 && ui.anisotropy==4);
    tap(&ui,RIGHT);
    ui_init(&ui,argv[1]);
    assert(ui.render_height==2160 && ui.target_fps==60 && ui.anti_aliasing==2 && ui.anisotropy==16);
    assert(!ui.anonymous_logs);
    assert(remove(argv[1]) == 0);
    test_choice(argv[1]);
    assert(remove(argv[1]) == 0);
    test_label_reuse();
    test_player_settings(argv[1]);
    test_draw();
    test_notice();
    test_updates();
    puts("Port settings, persistence and HUD tests passed.");
    return 0;
}
