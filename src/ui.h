/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef MKDD_UI_H
#define MKDD_UI_H

#include <stdint.h>
#include "app.h"
#include "picture.h"
#include "reports.h"
#include "tuning.h"
#include "mods.h"

typedef struct {
    int open, render_height, widescreen, target_fps, show_fps, show_debug, anonymous_logs;
    int anti_aliasing, sharpness; /* Live filters. 0 off, 1 low, 2 high. */
    int tab, row, save_failed, wait_release;
    uint32_t previous;
    uint64_t touch_start_us, repeat_us;
    const char *ini_path;
    int hd_textures, pack_installed, pack_active, pack_changed, upload_pack;
    ModSlot mods[MOD_SLOTS];
    int mods_page,mod_row,mod_confirm,mod_command,mod_changed,mod_failed,mod_online,mod_count;
    Picture picture;
    int anisotropy, interpolation, volume, dead_zone, sensitivity;
    int max_anisotropy, stick_x, stick_y, gpu;
    Tuning tune;
    int player, binding, editing, listen, pause_guide;
    uint64_t test_until;
    const unsigned char *controller_art;
    int notifications;
    char notice[128];          /* shown while not empty */
    const ReportUpdate *update; /* NULL until the app has one */
    int updates_page, scroll, check_update;
    int choose_resolution, choice; /* asked once, before the game starts */
} Ui;

typedef struct {
    float fps, sim_hz; /* Output updates (including repeats) and guest retraces. */
    unsigned pad_mask, display_hz;
    const char *stage;
    uint32_t pc;
    int active_height;
    const char *log_status;
    float gx_fps, interpolated_fps;
    unsigned audio_peak;
    int active_widescreen;
    FrameLayout layout;
} UiStats;

static inline float ui_rendered_fps(const UiStats *stats)
{
    return stats->gx_fps + stats->interpolated_fps;
}

/* The caller owns ini_path for the lifetime of ui. NULL keeps changes in memory. */
void ui_init(Ui *ui, const char *ini_path);
void ui_pack_installed(Ui *ui);
/* Render heights offered before the first start. The second is preselected. */
static const int resolution_choices[] = {2160, 1440, 1080, 448};
enum { RESOLUTION_CHOICES = 4, RECOMMENDED_HEIGHT = 1440 };
/* Returns 0 once a resolution is chosen and saved. */
int ui_choose_resolution(Ui *ui, uint32_t buttons, uint64_t now_us);
/* Poll with raw DualSense bits. A nonzero return consumes the pad for this tick. */
int ui_input(Ui *ui, uint32_t buttons, uint64_t now_us);
int ui_pad_input(Ui *ui, const AppPad pads[4], uint32_t buttons, uint64_t now_us);

/* The GL path uploads exactly the opaque panels drawn into the BGRA canvas. */
typedef struct { int x, y, w, h; } UiRect;
typedef struct { UiRect rects[5]; int count; } UiPanels;
/* Draw into 1920x1080 BGRA. Stride in pixels. Colors are 0xffRRGGBB. */
UiPanels ui_draw(const Ui *ui, uint32_t *pixels, int stride, const UiStats *stats);
/* Proportional ASCII, size in pixels, y at the baseline. */
void ui_label(uint32_t *pixels, int stride, int x, int baseline, int size,
              uint32_t color, const char *text);
int ui_label_width(int size, const char *text);
/* HUD font, 5x7 uppercase, 6*scale pixels per character, top left at (x, y). */
void ui_text(uint32_t *pixels, int stride, int x, int y, int scale,
             uint32_t color, const char *text);

#endif
