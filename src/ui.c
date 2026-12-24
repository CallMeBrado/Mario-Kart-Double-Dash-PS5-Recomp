/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Port settings and HUD adapted for the MKDD CPU framebuffer from
 * https://github.com/CallMeBrado/Pokopia-PS5-Recomp, revision bd1a2b5,
 * gfx-bridge/{osk.c,port_settings.c,debug_overlay_pixels.h,osk_font.h}.
 * The original DejaVu Sans atlas includes its license in ui/osk_font.h.
 */
#include "ui.h"
#include "ui/hud_font.h"
#include "ui/osk_font.h"

#include <stdio.h>
#include <string.h>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

enum {
    PAD_UP = 0x10, PAD_RIGHT = 0x20, PAD_DOWN = 0x40, PAD_LEFT = 0x80,
    PAD_L1 = 0x400, PAD_R1 = 0x800, PAD_CIRCLE = 0x2000,
    PAD_CROSS = 0x4000, PAD_TOUCH = 0x100000
};
enum { CAP, RESOLUTION, WIDESCREEN, ANTI_ALIASING, SHARPNESS, TEXTURES, COUNTER, DEBUG_INFO, LOGS, UPLOAD, CLOSE_MENU };
static const int graphics_rows[] = {CAP, RESOLUTION, WIDESCREEN, ANTI_ALIASING, SHARPNESS, TEXTURES, CLOSE_MENU};
static const int system_rows[] = {COUNTER, DEBUG_INFO, LOGS, UPLOAD, CLOSE_MENU};
static const int *const rows[] = {graphics_rows, system_rows};
static const char *const levels[] = {"Off", "Low", "High"};
static const int rates[] = {30, 60, 120};
static const int heights[] = {448, 720, 900, 1080, 1296, 1440, 2160};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))

static int find_value(const int *values, int count, int n)
{
    for (int i = 0; i < count; ++i)
        if (values[i] == n) return i;
    return -1;
}

void ui_init(Ui *ui, const char *ini_path)
{
    *ui = (Ui){.ini_path = ini_path, .show_fps = 1, .target_fps = 60, .render_height = 448,
               .widescreen = 1, .anonymous_logs = 1, .hd_textures = 1};
    if (!ini_path) return;
    FILE *file = fopen(ini_path, "r");
    if (!file) return;
    char line[160];
    while (fgets(line, sizeof line, file)) {
        /* A malformed saved reporting preference must not enable uploads. */
        char field[40];
        if (sscanf(line, " %39[a-z_]", field)==1 && !strcmp(field,"anonymous_logs"))
            ui->anonymous_logs = 0;
        if (!strchr(line, '\n') && !feof(file)) {
            int ch;
            do { ch = fgetc(file); } while (ch != '\n' && ch != EOF);
            continue;
        }
        char key[40], digits[5], trailing;
        if (sscanf(line, " %39[a-z_] = %4[0-9] %c", key, digits, &trailing) != 2) continue;
        int n = 0;
        for (char *p = digits; *p; ++p) n = 10 * n + (*p - '0');
        if (!strcmp(key, "render_height") && find_value(heights, COUNT(heights), n) >= 0)
            ui->render_height = n;
        if (!strcmp(key, "frame_cap") && find_value(rates, COUNT(rates), n) >= 0)
            ui->target_fps = n;
        if (n < COUNT(levels)) {
            if (!strcmp(key, "anti_aliasing")) ui->anti_aliasing = n;
            if (!strcmp(key, "sharpness")) ui->sharpness = n;
        }
        if (n > 1) continue;
        if (!strcmp(key, "hd_textures")) ui->hd_textures = n;
        if (!strcmp(key, "widescreen")) ui->widescreen = n;
        if (!strcmp(key, "fps_counter")) ui->show_fps = n;
        if (!strcmp(key, "debug_info")) ui->show_debug = n;
        if (!strcmp(key, "anonymous_logs")) ui->anonymous_logs = n;
    }
    fclose(file);
}

static int save_settings(const Ui *ui)
{
    if (!ui->ini_path) return 1;
    char temp[512];
    int len = snprintf(temp, sizeof temp, "%s.tmp", ui->ini_path);
    if (len < 0 || len >= (int)sizeof temp) return 0;
    FILE *file = fopen(temp, "w");
    if (!file) return 0;
    int written = fprintf(file,
        "# MKDD PS5. Hold the touchpad for one second to change settings.\n"
        "frame_cap = %d\nrender_height = %d\nwidescreen = %d\n"
        "anti_aliasing = %d\nsharpness = %d\nfps_counter = %d\ndebug_info = %d\n"
        "# Set to 1 to send diagnostic reports over HTTP.\n"
        "anonymous_logs = %d\nhd_textures = %d\n",
        ui->target_fps, ui->render_height, ui->widescreen, ui->anti_aliasing, ui->sharpness,
        ui->show_fps, ui->show_debug, ui->anonymous_logs, ui->hd_textures);
    int ok = fclose(file) == 0 && written >= 0;
#if defined(_WIN32)
    if (ok) ok = MoveFileExA(temp, ui->ini_path, MOVEFILE_REPLACE_EXISTING) != 0;
#else
    if (ok) ok = rename(temp, ui->ini_path) == 0;
#endif
    if (!ok) remove(temp);
    return ok;
}

void ui_pack_installed(Ui *ui)
{
    ui->pack_installed = ui->pack_changed = ui->hd_textures = 1;
    ui->save_failed = !save_settings(ui);
}

static int cycle(int value, int step, const int *values, int count)
{
    int i = find_value(values, count, value);
    return values[(i + step + count) % count];
}

static void change(Ui *ui, int row, int step)
{
    switch (row) {
    case CAP: ui->target_fps = cycle(ui->target_fps, step, rates, COUNT(rates)); break;
    case RESOLUTION: ui->render_height = cycle(ui->render_height, step, heights, COUNT(heights)); break;
    case WIDESCREEN: ui->widescreen = !ui->widescreen; break;
    case ANTI_ALIASING: ui->anti_aliasing = (ui->anti_aliasing + step + COUNT(levels)) % COUNT(levels); break;
    case SHARPNESS: ui->sharpness = (ui->sharpness + step + COUNT(levels)) % COUNT(levels); break;
    case TEXTURES: ui->hd_textures = !ui->hd_textures; break;
    case COUNTER: ui->show_fps = !ui->show_fps; break;
    case DEBUG_INFO: ui->show_debug = !ui->show_debug; break;
    case LOGS: ui->anonymous_logs = !ui->anonymous_logs; break;
    default: return;
    }
    ui->save_failed = !save_settings(ui);
}

int ui_input(Ui *ui, uint32_t buttons, uint64_t now_us)
{
    uint32_t pressed = buttons & ~ui->previous;
    ui->previous = buttons;
    if (ui->wait_release) {
        if (buttons) return 1;
        ui->wait_release = 0;
    }
    if (!ui->open) {
        if (!(buttons & PAD_TOUCH)) return 0;
        if ((pressed & PAD_TOUCH) || now_us < ui->touch_start_us) ui->touch_start_us = now_us;
        if (now_us - ui->touch_start_us >= 1000000) {
            ui->open = 1;
            ui->tab = ui->row = 0;
            ui->wait_release = 1;
        }
        return 1;
    }
    int row = rows[ui->tab][ui->row];
    if ((pressed & (PAD_CIRCLE | PAD_TOUCH)) || (row == CLOSE_MENU && (pressed & PAD_CROSS))) {
        ui->open = 0;
        ui->wait_release = 1;
    } else if (pressed & (PAD_L1 | PAD_R1)) {
        ui->tab = 1 - ui->tab;
        ui->row = 0;
    } else if (buttons & (PAD_UP | PAD_DOWN)) {
        int fresh = (pressed & (PAD_UP | PAD_DOWN)) != 0;
        if (fresh || now_us >= ui->repeat_us) {
            int count = ui->tab == 0 ? COUNT(graphics_rows) : COUNT(system_rows);
            ui->row = (ui->row + count + ((buttons & PAD_UP) ? -1 : 1)) % count;
            ui->repeat_us = now_us + (fresh ? 380000 : 90000);
        }
    } else if (row == UPLOAD || (row == TEXTURES && !ui->pack_installed)) {
        if (pressed & PAD_CROSS) ui->upload_pack = 1;
    } else if (pressed & (PAD_LEFT | PAD_RIGHT | PAD_CROSS)) {
        /* A held direction can scroll through labels, but never flip a switch twice. */
        change(ui, row, (pressed & PAD_LEFT) ? -1 : 1);
    }
    return 1;
}

enum { WIDTH = 1920, HEIGHT = 1080 };
typedef struct {
    uint32_t *p;
    int stride;
} Canvas;

static void fill(Canvas c, int x, int y, int w, int h, uint32_t color)
{
    int right = x + w < WIDTH ? x + w : WIDTH;
    if (x < 0) x = 0;
    for (int j = y < 0 ? 0 : y; j < y + h && j < HEIGHT; ++j) {
        uint32_t *row = c.p + j * c.stride;
        for (int i = x; i < right; ++i) row[i] = color;
    }
}

static void blend(Canvas c, int x, int y, uint32_t color, unsigned a)
{
    if (!a || (unsigned)x >= WIDTH || (unsigned)y >= HEIGHT) return;
    uint32_t *p = &c.p[y * c.stride + x];
    if (a == 255) {
        *p = color;
        return;
    }
    uint32_t rgb = 0xff000000u;
    for (int shift = 0; shift <= 16; shift += 8) {
        unsigned f = (color >> shift) & 255u, b = (*p >> shift) & 255u;
        rgb |= ((a * f + (255 - a) * b + 127) / 255) << shift;
    }
    *p = rgb;
}

static void rounded(Canvas c, int x, int y, int w, int h, int r, uint32_t color)
{
    fill(c, x, y + r, w, h - 2 * r, color);
    fill(c, x + r, y, w - 2 * r, r, color);
    fill(c, x + r, y + h - r, w - 2 * r, r, color);
    for (int j = 0; j < r; ++j) {
        for (int i = 0; i < r; ++i) {
            int d = r * r + r - (r - i) * (r - i) - (r - j) * (r - j);
            if (d <= 0) continue;
            unsigned a = d >= 2 * r ? 255 : (unsigned)(255 * d / (2 * r));
            blend(c, x + i, y + j, color, a);
            blend(c, x + w - 1 - i, y + j, color, a);
            blend(c, x + i, y + h - 1 - j, color, a);
            blend(c, x + w - 1 - i, y + h - 1 - j, color, a);
        }
    }
}

void ui_text(uint32_t *pixels, int stride, int x, int y, int scale,
             uint32_t color, const char *text)
{
    _Static_assert(COUNT(alphabet) == COUNT(font) + 1, "HUD alphabet and font must match");
    Canvas c = {pixels, stride};
    for (; *text && x < WIDTH; ++text, x += 6 * scale) {
        int ch = *text;
        if (ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        const char *match = strchr(alphabet, ch);
        const uint8_t *glyph = font[(match ? match : strchr(alphabet, '?')) - alphabet];
        for (int j = 0; j < 7; ++j)
            for (int i = 0; i < 5; ++i)
                if (glyph[j] & (16 >> i))
                    fill(c, x + i * scale, y + j * scale, scale, scale, color);
    }
}

enum { FONT_SIZE = 60 };
int ui_label_width(int size, const char *text)
{
    int units = 0;
    for (; *text; ++text)
        if (*text >= 32 && *text < 127) units += osk_glyphs[*text - 32].advance;
    return units * size / FONT_SIZE;
}

static void label(Canvas c, int x, int y, int size, uint32_t color, const char *text)
{
    if (size <= 0) return;
    int advance = 0;
    int top = y - OSK_FONT_BASELINE * size / FONT_SIZE;
    for (; *text; ++text) {
        if (*text < 32 || *text >= 127) continue;
        int g = *text - 32;
        int left = x + (advance - osk_glyphs[g].origin) * size / FONT_SIZE;
        if (left >= WIDTH) break;
        advance += osk_glyphs[g].advance;
        int w = osk_glyphs[g].width * size / FONT_SIZE;
        int h = OSK_FONT_CELL * size / FONT_SIZE;
        /* Average four subpixel samples when shrinking the 60 px atlas. This
         * keeps thin strokes legible on a 1080p output. */
        const uint8_t *atlas = osk_font_atlas + osk_glyphs[g].x;
        for (int j = 0; j < h; ++j) {
            int top_row = ((j * FONT_SIZE + FONT_SIZE / 4) / size) * OSK_FONT_ATLAS_WIDTH;
            int low_row = ((j * FONT_SIZE + 3 * FONT_SIZE / 4) / size) * OSK_FONT_ATLAS_WIDTH;
            for (int i = 0; i < w; ++i) {
                int a = (i * FONT_SIZE + FONT_SIZE / 4) / size;
                int b = (i * FONT_SIZE + 3 * FONT_SIZE / 4) / size;
                unsigned alpha = atlas[top_row + a] + atlas[top_row + b]
                               + atlas[low_row + a] + atlas[low_row + b];
                blend(c, left + i, top + j, color, (alpha + 2) / 4);
            }
        }
    }
}

void ui_label(uint32_t *pixels, int stride, int x, int baseline, int size,
              uint32_t color, const char *text)
{
    label((Canvas){pixels, stride}, x, baseline, size, color, text);
}

static void center(Canvas c, int x, int y, int size, uint32_t color, const char *text)
{
    label(c, x - ui_label_width(size, text) / 2, y, size, color, text);
}

/* Same palette, tab strip and button legend as the Pokopia port. */
static const uint32_t white = 0xffffffff, band = 0xff263480, ink = 0xff343640,
                      action = 0xff3070e8, highlight = 0xff00a8ff,
                      value_bg = 0xffe4e7ee, key = 0xff3c3e48;

static void button(Canvas c, int x, int y, int cross)
{
    for (int j = -16; j <= 16; ++j) {
        for (int i = -16; i <= 16; ++i) {
            int d = i * i + j * j;
            if (d <= 256) blend(c, x + i, y + j, key, d < 226 ? 255 : 140);
            if (!cross && d >= 49 && d <= 90) blend(c, x + i, y + j, white, 255);
        }
    }
    if (cross) {
        for (int i = -7; i <= 7; ++i) {
            fill(c, x + i - 1, y + i, 3, 1, white);
            fill(c, x + i - 1, y - i, 3, 1, white);
        }
    }
}

static const char *value_text(const Ui *ui, int row, char *s, size_t len)
{
    switch (row) {
    case CAP: snprintf(s, len, "%d fps", ui->target_fps); return s;
    case RESOLUTION:
        if (ui->render_height==448) return "Native 448p";
        if (ui->render_height==2160 && ui->widescreen) return "2160p (4K)";
        snprintf(s, len, "%dp", ui->render_height); return s;
    case WIDESCREEN: return ui->widescreen ? "On (16:9)" : "Off (4:3)";
    case ANTI_ALIASING: return levels[ui->anti_aliasing];
    case SHARPNESS: return levels[ui->sharpness];
    case TEXTURES: return !ui->pack_installed ? "Install..." : ui->hd_textures ? "On" : "Off";
    case UPLOAD: return ui->pack_installed ? "Replace..." : "Install...";
    case COUNTER: return ui->show_fps ? "On" : "Off";
    case DEBUG_INFO: return ui->show_debug ? "On" : "Off";
    case LOGS: return ui->anonymous_logs ? "On" : "Off";
    default: return "";
    }
}

static UiRect menu(Canvas c, const Ui *ui, const UiStats *stats)
{
    enum { LEFT = 480, TOP = 200, W = 960, H = 680, X = LEFT + 36, ROW_W = W - 72 };
    static const char *const names[] = {
        "Frame rate cap", "Render resolution", "Widescreen", "Anti-aliasing", "Sharpness", "HD textures",
        "FPS counter", "Debug info", "Send anonymous logs", "Upload texture pack"
    };
    _Static_assert(COUNT(names) == CLOSE_MENU, "Missing settings label");
    int resolution = stats->active_height && stats->active_height != ui->render_height;
    int aspect = stats->active_widescreen != ui->widescreen;
    int textures = ui->pack_changed || (ui->pack_installed && ui->hd_textures != ui->pack_active);
    const char *hint = ui->save_failed ? "Settings could not be saved"
                     : textures ? "Restart the game to apply your changes"
                     : resolution && aspect ? "Restart to apply the new resolution and aspect ratio"
                     : resolution ? "Restart to apply the new render resolution"
                     : aspect ? "Restart to apply the widescreen setting"
                     : "PS5 port only - the game's own settings are unchanged";
    fill(c, LEFT, TOP, W, H, 0xff182050);
    fill(c, LEFT + 4, TOP + 4, W - 8, 90, band);
    fill(c, LEFT + 4, TOP + 94, W - 8, H - 98, 0xffd6d9e0);
    label(c, X, TOP + 60, 32, white, "Port settings");
    label(c, X + ROW_W - ui_label_width(17, hint), TOP + 59, 17,
          resolution || aspect || textures || ui->save_failed ? 0xffffd678 : 0xffbec8f0, hint);

    for (int i = 0; i < 2; ++i) {
        int kx = X + i * (ROW_W - 54);
        rounded(c, kx, TOP + 120, 54, 34, 7, key);
        center(c, kx + 27, TOP + 144, 20, white, i ? "R1" : "L1");
        int tx = X + 70 + i * 378;
        rounded(c, tx, TOP + 112, 370, 50, 8, ui->tab == i ? action : value_bg);
        center(c, tx + 185, TOP + 145, 22, ui->tab == i ? white : ink, i ? "System" : "Graphics");
    }
    int row_h = ui->tab ? 46 : 37;
    int inset = ui->tab ? 8 : 5;
    for (int i = 0; rows[ui->tab][i] != CLOSE_MENU; ++i) {
        int row = rows[ui->tab][i], y = TOP + 184 + (row_h + 9) * i;
        int mid = y + row_h / 2;
        if (ui->row == i) rounded(c, X - 5, y - 5, ROW_W + 10, row_h + 10, 15, highlight);
        rounded(c, X, y, ROW_W, row_h, 10, 0xfff7f8fa);
        label(c, X + 22, mid + 9, 25, ink, names[row]);
        int vx = X + ROW_W - 266;
        rounded(c, vx, y + inset, 252, row_h - 2 * inset, 8, value_bg);
        char value[24];
        center(c, vx + 126, mid + 8, 23, ink, value_text(ui, row, value, sizeof value));
        if (ui->row == i && row != UPLOAD && (row != TEXTURES || ui->pack_installed)) {
            center(c, vx + 20, mid + 8, 23, ink, "<");
            center(c, vx + 232, mid + 8, 23, ink, ">");
        }
    }

    char status[96];
    if (!ui->tab) {
        int selected = graphics_rows[ui->row];
        int limited = ui->target_fps > (int)stats->display_hz;
        snprintf(status, sizeof status, "Current render size    %dp  %s        Display    %u Hz%s",
                 stats->active_height, stats->active_widescreen ? "16:9" : "4:3",
                 stats->display_hz, limited ? "  (limits frame rate)" : "");
        center(c, WIDTH / 2, TOP + 481, 21, band, status);
        const char *help = selected == ANTI_ALIASING ? "Smooths jagged edges. Changes apply immediately."
                         : selected == SHARPNESS ? "Makes fine details stand out. Changes apply immediately."
                         : selected == TEXTURES && !ui->pack_installed ? "Press Cross to upload a Dolphin texture ZIP from your browser."
                         : selected == TEXTURES ? "Restart to apply. To replace the pack, open the System tab."
                         : selected == WIDESCREEN ? "16:9 shows more of the track on both sides. Restart to apply."
                         : selected == RESOLUTION ? "Restart the game to apply a new render resolution."
                         : selected == CLOSE_MENU ? "Return to the game."
                         : ui->target_fps == 120 && limited ? "Restart to request 120 Hz. Interpolation needs a compatible display."
                         : ui->target_fps == 120 ? "OpenGL interpolates race frames at 120 Hz. Game speed stays the same."
                         : "The frame rate cap changes display timing without changing game speed.";
        center(c, WIDTH / 2, TOP + 509, 19, ink, help);
    } else if (system_rows[ui->row] == UPLOAD) {
        center(c, WIDTH / 2, TOP + 426, 21, band, ui->pack_installed ? "Texture pack installed" : "No texture pack installed");
        center(c, WIDTH / 2, TOP + 460, 20, ink, "Press Cross to open the local upload page. Use one DDS or PNG ZIP.");
        center(c, WIDTH / 2, TOP + 490, 20, ink, "Restart after uploading. The HD textures switch is under Graphics.");
    } else {
        snprintf(status, sizeof status, "Anonymous logs    %.32s", stats->log_status ? stats->log_status : "Off");
        center(c, WIDTH / 2, TOP + 426, 21, band, status);
        center(c, WIDTH / 2, TOP + 460, 20, ink,
               "Shares boot status, FPS, render size and controller count.");
        center(c, WIDTH / 2, TOP + 490, 20, ink,
               "Screenshots and saves stay on your console.");
    }

    if (rows[ui->tab][ui->row] == CLOSE_MENU)
        rounded(c, WIDTH / 2 - 113, TOP + 525, 226, 70, 15, highlight);
    rounded(c, WIDTH / 2 - 108, TOP + 530, 216, 60, 10, action);
    center(c, WIDTH / 2, TOP + 569, 25, white, "Close");
    button(c, X + 16, TOP + 638, 1);
    label(c, X + 41, TOP + 645, 20, ink, "Change");
    button(c, X + 166, TOP + 638, 0);
    label(c, X + 191, TOP + 645, 20, ink, "Close");
    label(c, X + 284, TOP + 645, 20, ink, "Left/Right  Change    Up/Down  Select    L1/R1  Tabs");
    return (UiRect){LEFT, TOP, W, H};
}

static void hud_panel(Canvas c, UiRect r)
{
    fill(c, r.x, r.y, r.w, r.h, 0xff585858);
    fill(c, r.x + 1, r.y + 1, r.w - 2, r.h - 2, 0xff101010);
}

UiPanels ui_draw(const Ui *ui, uint32_t *pixels, int stride, const UiStats *stats)
{
    // The first split-screen player badges start around y=35. Keep both
    // counters above them and the race position and timer unobstructed.
    enum { EDGE = 12, TOP = 3, BAR = 30 };
    UiPanels panels = {0};
    Canvas c = {pixels, stride};
    if (ui->open) panels.rects[panels.count++] = menu(c, ui, stats);
    float rendered = ui_rendered_fps(stats);
    if (ui->show_fps && rendered>0.f) {
        char fps[11];
        snprintf(fps, sizeof fps, "FPS %.1f", rendered);
        UiRect r = {WIDTH - EDGE - 128, TOP, 128, BAR};
        panels.rects[panels.count++] = r;
        hud_panel(c, r);
        ui_text(pixels, stride, r.x + 8, r.y + 8, 2, 0xffe0e0e0, fps);
    }
    if (ui->show_debug) {
        char stage[34], timing[34], graphics[34], pads[34], logs[34], game[34];
        snprintf(stage, sizeof stage, "MKDD %.11s   PPC %08X", stats->stage ? stats->stage : "BOOT", (unsigned)stats->pc);
        snprintf(timing, sizeof timing, "OUT %.1f FPS   VI %.1f HZ", stats->fps, stats->sim_hz);
        snprintf(game, sizeof game, "FPS %.1f GAME %.1f INTERP %.1f", rendered, stats->gx_fps, stats->interpolated_fps);
        snprintf(graphics, sizeof graphics, "RENDER %dP   DISPLAY %u HZ", stats->active_height, stats->display_hz);
        snprintf(pads, sizeof pads, "AUDIO %u   PADS %c %c %c %c", stats->audio_peak,
                 stats->pad_mask & 1 ? '1' : '-', stats->pad_mask & 2 ? '2' : '-',
                 stats->pad_mask & 4 ? '3' : '-', stats->pad_mask & 8 ? '4' : '-');
        snprintf(logs, sizeof logs, "LOGS   %.26s", stats->log_status ? stats->log_status : "OFF");
        if (stats->layout == FRAME_WIDE_RESULTS) {
            // The standings leave a 240-pixel margin.
            const char *lines[] = {stage, game, timing, graphics, pads, logs};
            UiRect r = {EDGE, 24, 216, 10 + 10 * COUNT(lines)};
            panels.rects[panels.count++] = r;
            hud_panel(c, r);
            for (int i = 0; i < COUNT(lines); ++i)
                ui_text(pixels, stride, r.x + 8, r.y + 8 + 10 * i, 1, 0xffe0e0e0, lines[i]);
        } else {
            UiRect r = {EDGE, TOP, 756, BAR};
            panels.rects[panels.count++] = r;
            hud_panel(c, r);
            const char *top[] = {game, timing, graphics};
            const char *bottom[] = {stage, pads, logs};
            const int offset[] = {8, 294, 512};
            for (int i = 0; i < COUNT(offset); ++i) {
                int x = r.x + offset[i];
                if (i) fill(c, x - 9, r.y + 4, 1, r.h - 8, 0xff585858);
                label(c, x, r.y + 13, 14, white, top[i]);
                label(c, x, r.y + 26, 14, 0xffd0d0d0, bottom[i]);
            }
        }
    }
    return panels;
}
