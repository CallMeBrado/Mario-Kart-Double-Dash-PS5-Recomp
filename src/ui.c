/* SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Port settings and HUD adapted for the MKDD CPU framebuffer from
 * https://github.com/CallMeBrado/Pokopia-PS5-Recomp, revision bd1a2b5,
 * gfx-bridge/{osk.c,port_settings.c,debug_overlay_pixels.h,osk_font.h}.
 * The original DejaVu Sans atlas includes its license in ui/osk_font.h.
 */
#include "ui.h"
#include "reports/wire.h"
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
    PAD_CROSS = 0x4000, PAD_SQUARE = 0x8000, PAD_TOUCH = 0x100000
};
enum { CAP, RESOLUTION, WIDESCREEN, ANTI_ALIASING, SHARPNESS, TEXTURES, COUNTER, DEBUG_INFO, LOGS,
       NOTIFICATIONS, UPDATES, UPLOAD,
       ANISOTROPY, INTERPOLATION, BRIGHTNESS, CONTRAST, SATURATION, VOLUME, DEAD_ZONE, RESPONSE,
       PRESET, MUSIC, ENGINE, EFFECTS, FOV, DISTANCE, HUD_SCALE, HUD_X, HUD_Y, WIDE_MENUS,
       PLAYER, LAYOUT, ASSIGN, GLYPHS, VIBRATION, TEST_PAD, SWAP, RIGHT_DEAD, TRIGGER, RESTORE, MODS, CLOSE_MENU };
enum { GRAPHICS, PICTURE, GAMEPLAY, AUDIO, VIEW, CONTROLS, SYSTEM };
static const int graphics_rows[] = {CAP, RESOLUTION, WIDESCREEN, ANTI_ALIASING, SHARPNESS, TEXTURES, CLOSE_MENU};
static const int picture_rows[] = {ANISOTROPY, INTERPOLATION, BRIGHTNESS, CONTRAST, SATURATION, PRESET, CLOSE_MENU};
static const int gameplay_rows[] = {VOLUME, DEAD_ZONE, RESPONSE, CLOSE_MENU};
static const int system_rows[] = {COUNTER, DEBUG_INFO, LOGS, NOTIFICATIONS, UPLOAD, UPDATES, MODS, CLOSE_MENU};
static const int audio_rows[] = {VOLUME,MUSIC,ENGINE,EFFECTS,CLOSE_MENU};
static const int view_rows[] = {FOV,DISTANCE,HUD_SCALE,HUD_X,HUD_Y,WIDE_MENUS,CLOSE_MENU};
static const int control_rows[] = {PLAYER,LAYOUT,ASSIGN,GLYPHS,VIBRATION,TEST_PAD,SWAP,RIGHT_DEAD,TRIGGER,RESTORE,CLOSE_MENU};
static const int *const rows[] = {graphics_rows,picture_rows,gameplay_rows,audio_rows,view_rows,control_rows,system_rows};
static const char *const tabs[] = {"Graphics","Picture","Play","Audio","View","Controls","System"};
static const char *const actions[BIND_COUNT]={"Accelerate","Brake / Reverse","Use item","Alternate item","Switch drivers",
    "Left drift / Attack","Right drift / Attack","Pause","D-pad up","D-pad right","D-pad down","D-pad left"};
static const char *const layouts[]={"Classic","Modern","Custom"};
static const char *const styles[]={"PlayStation","Xbox","GameCube"};
static const char *const bindings[BIND_COUNT]={"bind_gas","bind_brake","bind_item","bind_alt_item","bind_switch",
    "bind_drift_left","bind_drift_right","bind_pause","bind_up","bind_right","bind_down","bind_left"};
static const int factors[] = {1,2,4,8,16};
static const char *const levels[] = {"Off", "Low", "High"};
static const int rates[] = {30, 60, 120};
static const int heights[] = {448, 720, 900, 1080, 1296, 1440, 2160};
#define COUNT(a) ((int)(sizeof(a) / sizeof((a)[0])))
static const int row_counts[] = {COUNT(graphics_rows),COUNT(picture_rows),COUNT(gameplay_rows),
    COUNT(audio_rows),COUNT(view_rows),COUNT(control_rows),COUNT(system_rows)};
_Static_assert(COUNT(rows)==COUNT(tabs) && COUNT(rows)==COUNT(row_counts),"Missing tab");

static int find_value(const int *values, int count, int n)
{
    for (int i = 0; i < count; ++i)
        if (values[i] == n) return i;
    return -1;
}

static int valid_map(const unsigned char *keys)
{
    unsigned used=0;
    for (int i=0;i<BIND_COUNT;i++) {
        if (!keys[i] || keys[i]>15 || (used&(1u<<keys[i]))) return 0;
        used|=1u<<keys[i];
    }
    return 1;
}

/* Separate pad records keep legacy bind_* settings readable on upgrade.
 * Decode into a temporary so a truncated record cannot strand a player. */
static void read_controller(Tuning *t, unsigned *loaded, const char *line)
{
    int slot;
    PadConfig p={0};
    unsigned char *k=p.custom;
    char extra,encoded[13];
    if (sscanf(line," controller_%1d = %4d %4d %4d %4d %4d %4d %12[123456789abcdef] %c",
               &slot,&p.layout,&p.swap_sticks,&p.right_dead,&p.trigger,&p.custom_trigger,&p.rumble,
               encoded,&extra)!=8 || strlen(encoded)!=BIND_COUNT) return;
    if (slot<1 || slot>4 || (unsigned)p.layout>LAYOUT_CUSTOM || (unsigned)p.swap_sticks>1 ||
        (unsigned)p.right_dead>32 || p.trigger<10 || p.trigger>255 ||
        p.custom_trigger<10 || p.custom_trigger>255 || (unsigned)p.rumble>100) return;
    const char *hex="0123456789abcdef";
    for (int i=0;i<BIND_COUNT;i++) k[i]=(unsigned char)(strchr(hex,encoded[i])-hex);
    if (!valid_map(k)) return;
    int trigger=p.trigger;
    pad_layout(&p,p.layout);
    p.trigger=trigger;
    t->pad[slot-1]=p;
    *loaded|=1u<<(slot-1);
}

void ui_init(Ui *ui, const char *ini_path)
{
    *ui = (Ui){.ini_path = ini_path, .show_fps = 1, .target_fps = 60, .render_height = 448,
               .widescreen = 1, .anonymous_logs = 1, .notifications = 1, .hd_textures = 1,
               .picture = {100,100,100}, .anisotropy = 1, .max_anisotropy = 1, .interpolation = 1,
               .volume = 100, .dead_zone = 15, .sensitivity = 100,
               .tune={.music=100,.engine=100,.effects=100,.wide_menus=1,
                      .fov=100,.distance=100,.hud_scale=100,.hud_x=50,.hud_y=50},
               .choose_resolution = 1, .choice = 1};
    Tuning *t=&ui->tune;
    PadConfig legacy;
    pad_defaults(&legacy);
    unsigned loaded=0;
    for (int i=0;i<PAD_COUNT;i++) t->pad[i]=legacy;
    if (!ini_path) return;
    FILE *file = fopen(ini_path, "r");
    if (!file) return;
    int chosen = 0;
    char line[160];
    while (fgets(line, sizeof line, file)) {
        /* A malformed saved reporting preference must not enable uploads. */
        char field[40];
        if (sscanf(line, " %39[a-z_]", field)==1 && !strcmp(field,"anonymous_logs"))
            ui->anonymous_logs=0;
        if (!strchr(line, '\n') && !feof(file)) {
            int ch;
            do { ch = fgetc(file); } while (ch != '\n' && ch != EOF);
            continue;
        }
        read_controller(t,&loaded,line);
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
        if (!strcmp(key,"anisotropy") && find_value(factors,COUNT(factors),n)>=0) ui->anisotropy=n;
        if (!strcmp(key,"dead_zone") && n<=32) ui->dead_zone=n;
        if (!strcmp(key,"volume") && n<=100) ui->volume=n;
        if (!strcmp(key,"music") && n<=100) t->music=n;
        if (!strcmp(key,"engine") && n<=100) t->engine=n;
        if (!strcmp(key,"effects") && n<=100) t->effects=n;
        if (!strcmp(key,"button_style") && n<=STYLE_GC) t->glyphs=n;
        if (!strcmp(key,"right_dead") && n<=32) legacy.right_dead=n;
        if (!strcmp(key,"trigger") && n>=10 && n<=255) legacy.trigger=n;
        if (!strcmp(key,"swap_sticks") && n<=1) legacy.swap_sticks=n;
        if (!strcmp(key,"camera_fov") && n>=80 && n<=125) t->fov=n;
        if (!strcmp(key,"camera_distance") && n>=75 && n<=135) t->distance=n;
        if (!strcmp(key,"hud_scale") && n>=70 && n<=110) t->hud_scale=n;
        if (!strcmp(key,"hud_x") && n<=100) t->hud_x=n;
        if (!strcmp(key,"hud_y") && n<=100) t->hud_y=n;
        if (n>=1 && n<=15) for (int i=0;i<BIND_COUNT;i++) if (!strcmp(key,bindings[i])) legacy.keys[i]=n;
        if (n>=50 && n<=150) {
            if (!strcmp(key,"brightness")) ui->picture.brightness=n;
            if (!strcmp(key,"contrast")) ui->picture.contrast=n;
            if (!strcmp(key,"saturation")) ui->picture.saturation=n;
            if (!strcmp(key,"sensitivity")) ui->sensitivity=n;
        }
        if (n > 1) continue;
        if (!strcmp(key,"interpolation")) ui->interpolation=n;
        if (!strcmp(key, "hd_textures")) ui->hd_textures = n;
        if (!strcmp(key, "widescreen")) ui->widescreen = n;
        if (!strcmp(key,"widescreen_menus")) t->wide_menus=n;
        if (!strcmp(key, "fps_counter")) ui->show_fps = n;
        if (!strcmp(key, "debug_info")) ui->show_debug = n;
        if (!strcmp(key, "anonymous_logs")) ui->anonymous_logs = n;
        if (!strcmp(key, "notifications")) ui->notifications = n;
        if (!strcmp(key, "resolution_chosen")) chosen = n;
    }
    fclose(file);
    /* Earlier versions started at 448p without asking. */
    ui->choose_resolution = !chosen && ui->render_height == 448;
    if (!valid_map(legacy.keys)) memcpy(legacy.keys,default_keys,BIND_COUNT);
    if (memcmp(legacy.keys,default_keys,BIND_COUNT)) legacy.layout=LAYOUT_CUSTOM;
    memcpy(legacy.custom,legacy.keys,BIND_COUNT);
    legacy.custom_trigger=legacy.trigger;
    for (int i=0;i<PAD_COUNT;i++) if (!(loaded&(1u<<i))) t->pad[i]=legacy;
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
        "anisotropy = %d\ninterpolation = %d\nbrightness = %d\ncontrast = %d\nsaturation = %d\n"
        "volume = %d\ndead_zone = %d\nsensitivity = %d\n"
        "# anonymous_logs: 1 sends anonymous performance data, screenshots and Live View, 0 sends nothing.\n"
        "anonymous_logs = %d\n"
        "# notifications: 1 shows messages from the maintainer and new versions outside online play.\n"
        "notifications = %d\nhd_textures = %d\nresolution_chosen = %d\n",
        ui->target_fps, ui->render_height, ui->widescreen, ui->anti_aliasing, ui->sharpness,
        ui->show_fps, ui->show_debug, ui->anisotropy, ui->interpolation,
        ui->picture.brightness, ui->picture.contrast, ui->picture.saturation,
        ui->volume, ui->dead_zone, ui->sensitivity, ui->anonymous_logs,
        ui->notifications, ui->hd_textures, !ui->choose_resolution);
    const Tuning *t=&ui->tune;
    if (fprintf(file,"music = %d\nengine = %d\neffects = %d\nright_dead = %d\ntrigger = %d\nswap_sticks = %d\n"
                     "camera_fov = %d\ncamera_distance = %d\nhud_scale = %d\nhud_x = %d\nhud_y = %d\n",
                     t->music,t->engine,t->effects,t->pad[0].right_dead,t->pad[0].trigger,t->pad[0].swap_sticks,
                     t->fov,t->distance,t->hud_scale,t->hud_x,t->hud_y)<0) written=-1;
    for (int i=0;i<BIND_COUNT;i++) if (fprintf(file,"%s = %u\n",bindings[i],t->pad[0].keys[i])<0) written=-1;
    if (fprintf(file,"button_style = %d\nwidescreen_menus = %d\n",t->glyphs,t->wide_menus)<0) written=-1;
    for (int i=0;i<PAD_COUNT;i++) {
        const PadConfig *p=&t->pad[i];
        char map[BIND_COUNT+1]={0};
        for (int j=0;j<BIND_COUNT;j++) map[j]="0123456789abcdef"[p->custom[j]];
        if (fprintf(file,"controller_%d = %d %d %d %d %d %d %s\n",i+1,p->layout,p->swap_sticks,
                    p->right_dead,p->trigger,p->custom_trigger,p->rumble,map)<0) written=-1;
    }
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

int ui_choose_resolution(Ui *ui, uint32_t buttons, uint64_t now_us)
{
    uint32_t pressed = buttons & ~ui->previous;
    ui->previous = buttons;
    if (ui->wait_release) {
        if (buttons) return 1;
        ui->wait_release = 0;
    }
    if (pressed & PAD_CROSS) {
        ui->render_height = resolution_choices[ui->choice];
        ui->choose_resolution = 0;
        ui->save_failed = !save_settings(ui);
        return 0;
    }
    if (buttons & (PAD_UP | PAD_DOWN)) {
        int fresh = (pressed & (PAD_UP | PAD_DOWN)) != 0;
        if (fresh || now_us >= ui->repeat_us) {
            ui->choice = (ui->choice + RESOLUTION_CHOICES + ((buttons & PAD_UP) ? -1 : 1)) % RESOLUTION_CHOICES;
            ui->repeat_us = now_us + (fresh ? 380000 : 90000);
        }
    }
    return 1;
}

static int cycle(int value, int step, const int *values, int count)
{
    int i = find_value(values, count, value);
    return values[(i + step + count) % count];
}

static int adjust(int value,int step,int low,int high,int standard)
{
    if (!step) return standard;
    int next=value+step;
    return next<low ? low : next>high ? high : next;
}

static int preset(const Ui *u)
{
    if (!u->interpolation || u->sharpness!=1) return 0;
    if (u->render_height==1440 && u->target_fps==120 && u->anti_aliasing==1 && u->anisotropy==4) return 1;
    if (u->render_height==2160 && u->target_fps==60 && u->anti_aliasing==2 && u->anisotropy==16) return 2;
    return 0;
}

static void change(Ui *ui, int row, int step)
{
    // Square restores just the highlighted adjustment. It never changes
    // reporting consent, texture uploads or the selected display mode.
    if (!step && (row<ANISOTROPY || (row>RESPONSE && row<MUSIC))) return;
    Tuning *t=&ui->tune;
    PadConfig *pad=&t->pad[ui->player];
    switch (row) {
    case PRESET: {
        int quality=preset(ui)==1 || (!preset(ui) && step<0);
        ui->render_height=quality ? 2160 : 1440;
        ui->target_fps=quality ? 60 : 120;
        ui->anti_aliasing=quality ? 2 : 1;
        ui->anisotropy=quality ? 16 : 4;
        ui->sharpness=ui->interpolation=1;
        break;
    }
    case MUSIC: t->music=adjust(t->music,5*step,0,100,100); break;
    case ENGINE: t->engine=adjust(t->engine,5*step,0,100,100); break;
    case EFFECTS: t->effects=adjust(t->effects,5*step,0,100,100); break;
    case FOV: t->fov=adjust(t->fov,5*step,80,125,100); break;
    case DISTANCE: t->distance=adjust(t->distance,5*step,75,135,100); break;
    case HUD_SCALE: t->hud_scale=adjust(t->hud_scale,5*step,70,110,100); break;
    case HUD_X: t->hud_x=adjust(t->hud_x,2*step,0,100,50); break;
    case HUD_Y: t->hud_y=adjust(t->hud_y,2*step,0,100,50); break;
    case WIDE_MENUS: t->wide_menus=step ? !t->wide_menus : 1; break;
    case PLAYER: ui->player=(ui->player+PAD_COUNT+step)%PAD_COUNT; return;
    case LAYOUT: pad_layout(pad,step ? (pad->layout+3+step)%3 : LAYOUT_CLASSIC); break;
    case GLYPHS: t->glyphs=step ? (t->glyphs+3+step)%3 : STYLE_PS; break;
    case VIBRATION: pad->rumble=adjust(pad->rumble,5*step,0,100,DEFAULT_RUMBLE); break;
    case SWAP: pad->swap_sticks=step ? !pad->swap_sticks : 0; break;
    case RIGHT_DEAD: pad->right_dead=adjust(pad->right_dead,step,0,32,15); break;
    case TRIGGER:
        pad->trigger=adjust(pad->trigger,5*step,10,255,pad->layout==LAYOUT_MODERN ? MODERN_TRIGGER : CLASSIC_TRIGGER);
        if (pad->layout==LAYOUT_CUSTOM) pad->custom_trigger=pad->trigger;
        break;
    case CAP: ui->target_fps = cycle(ui->target_fps, step, rates, COUNT(rates)); break;
    case RESOLUTION: ui->render_height = cycle(ui->render_height, step, heights, COUNT(heights)); break;
    case WIDESCREEN: ui->widescreen = !ui->widescreen; break;
    case ANTI_ALIASING: ui->anti_aliasing = (ui->anti_aliasing + step + COUNT(levels)) % COUNT(levels); break;
    case SHARPNESS: ui->sharpness = (ui->sharpness + step + COUNT(levels)) % COUNT(levels); break;
    case TEXTURES: ui->hd_textures = !ui->hd_textures; break;
    case COUNTER: ui->show_fps = !ui->show_fps; break;
    case DEBUG_INFO: ui->show_debug = !ui->show_debug; break;
    case LOGS: ui->anonymous_logs = !ui->anonymous_logs; break;
    case NOTIFICATIONS: ui->notifications = !ui->notifications; break;
    case ANISOTROPY: {
        int limit=ui->max_anisotropy;
        if (limit<2) return;
        int last=find_value(factors,COUNT(factors),limit);
        if (last<1) return;
        int factor=ui->anisotropy>limit ? limit : ui->anisotropy;
        ui->anisotropy=step ? cycle(factor,step,factors,last+1) : 1;
        break;
    }
    case INTERPOLATION:
        if (!ui->gpu) return;
        ui->interpolation=step ? !ui->interpolation : 1;
        break;
    case BRIGHTNESS: ui->picture.brightness=adjust(ui->picture.brightness,5*step,50,150,100); break;
    case CONTRAST: ui->picture.contrast=adjust(ui->picture.contrast,5*step,50,150,100); break;
    case SATURATION: ui->picture.saturation=adjust(ui->picture.saturation,5*step,50,150,100); break;
    case VOLUME: ui->volume=adjust(ui->volume,5*step,0,100,100); break;
    case DEAD_ZONE: ui->dead_zone=adjust(ui->dead_zone,step,0,32,15); break;
    case RESPONSE: ui->sensitivity=adjust(ui->sensitivity,5*step,50,150,100); break;
    default: return;
    }
    ui->save_failed = !save_settings(ui);
}

enum { LEFT = 480, TOP = 200, W = 960, H = 680, X = LEFT + 36, ROW_W = W - 72 };
enum { FONT_SIZE = 60, NOTE_SIZE = 20, NOTE_ROOM = ROW_W - 60, NOTE_ROWS = 10, NOTE_LINES = 160 };
static int span_width(int size, const char *text, int length)
{
    int units = 0;
    for (; length > 0; --length, ++text)
        if (*text >= 32 && *text < 127) units += osk_glyphs[*text - 32].advance;
    return units * size / FONT_SIZE;
}

/* Release notes wrapped at spaces. Drawing and scrolling use the same lines.
 * Later lines of a list item are indented past its "- ". */
typedef struct { const char *text; int length, indent; } NoteLine;
static int wrap_notes(const char *s, NoteLine *lines)
{
    const int hang = span_width(NOTE_SIZE, "- ", 2);
    int count = 0;
    while (*s && count < NOTE_LINES) {
        const char *end = s + strcspn(s, "\n");
        const int item = s[0] == '-' && s[1] == ' ';
        if (s == end) lines[count++] = (NoteLine){s, 0, 0};
        for (int first = 1; s < end && count < NOTE_LINES; first = 0) {
            const int indent = item && !first ? hang : 0;
            int fit = 1, word = 0, left = (int)(end - s);
            while (fit < left && span_width(NOTE_SIZE, s, fit + 1) <= NOTE_ROOM - indent) {
                if (s[fit] == ' ') word = fit;
                ++fit;
            }
            if (fit < left && s[fit] != ' ' && word) fit = word;
            lines[count++] = (NoteLine){s, fit, indent};
            s += fit;
            while (s < end && *s == ' ') ++s;
        }
        s = *end ? end + 1 : end;
    }
    return count;
}

static int update_state(const Ui *ui)
{
    return ui->update ? ui->update->state : UPDATE_OFF;
}

static int last_scroll(const Ui *ui)
{
    NoteLine lines[NOTE_LINES];
    if (update_state(ui) != UPDATE_AVAILABLE) return 0;
    int count = wrap_notes(ui->update->notes, lines);
    return count > NOTE_ROWS ? count - NOTE_ROWS : 0;
}

static int mod_space(const Ui *ui)
{
    for (int i=0;i<MOD_SLOTS;i++) if (!ui->mods[i].name[0]) return 1;
    return 0;
}

static void mod_input(Ui *ui,uint32_t pressed)
{
    if (!pressed) return;
    ui->mod_failed=0;
    if (ui->mod_confirm) {
        if (pressed&PAD_SQUARE) ui->mod_command=2;
        ui->mod_confirm=0;
    } else if (pressed&(PAD_CIRCLE|PAD_TOUCH)) ui->mods_page=0;
    else if (pressed&(PAD_UP|PAD_DOWN)) {
        do {
            ui->mod_row=(ui->mod_row+((pressed&PAD_UP) ? MOD_SLOTS : 1))%(MOD_SLOTS+1);
        } while (ui->mod_row && !ui->mods[ui->mod_row-1].name[0]);
    } else if (!ui->mod_online) {
        if (ui->mod_row) {
            if (pressed&PAD_SQUARE) ui->mod_confirm=1;
            else if ((pressed&PAD_CROSS) && ui->mods[ui->mod_row-1].files) ui->mod_command=1;
        } else if ((pressed&PAD_CROSS) && mod_space(ui)) ui->upload_pack=2;
    }
}

int ui_input(Ui *ui, uint32_t buttons, uint64_t now_us)
{
    uint32_t pressed = buttons & ~ui->previous;
    ui->previous = buttons;
    if (ui->test_until && (now_us>=ui->test_until || pressed)) ui->test_until=0;
    if (ui->wait_release) {
        if (buttons) return 1;
        ui->wait_release = 0;
    }
    if (ui->listen) {
        if (pressed&PAD_TOUCH) ui->listen=0;
        else for (int key=1;key<=15;key++) if (pressed&(1u<<key)) {
            pad_rebind(&ui->tune.pad[ui->player],ui->binding,key);
            ui->listen=0;
            ui->wait_release=1;
            ui->save_failed=!save_settings(ui);
            break;
        }
        return 1;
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
    if (ui->mods_page) {
        mod_input(ui,pressed);
        return 1;
    }
    if (ui->updates_page) {
        if (pressed & (PAD_CIRCLE | PAD_TOUCH)) ui->updates_page = 0;
        else if (pressed & PAD_CROSS) {
            ui->check_update = 1;
            ui->scroll = 0;
        } else if (buttons & (PAD_UP | PAD_DOWN)) {
            int fresh = (pressed & (PAD_UP | PAD_DOWN)) != 0;
            if (fresh || now_us >= ui->repeat_us) {
                int last = last_scroll(ui);
                ui->scroll += (buttons & PAD_UP) ? -1 : 1;
                ui->scroll = ui->scroll < 0 ? 0 : ui->scroll > last ? last : ui->scroll;
                ui->repeat_us = now_us + (fresh ? 380000 : 90000);
            }
        }
        return 1;
    }
    if (ui->editing) {
        if (pressed&(PAD_TOUCH|PAD_CIRCLE)) ui->editing=0;
        else if (pressed&PAD_CROSS) ui->listen=ui->wait_release=1;
        else if (pressed&PAD_SQUARE) {
            pad_rebind(&ui->tune.pad[ui->player],ui->binding,default_keys[ui->binding]);
            ui->save_failed=!save_settings(ui);
        } else if (buttons&(PAD_UP|PAD_DOWN)) {
            int fresh=(pressed&(PAD_UP|PAD_DOWN))!=0;
            if (fresh || now_us>=ui->repeat_us) {
                ui->binding=(ui->binding+BIND_COUNT+(buttons&PAD_UP ? -1 : 1))%BIND_COUNT;
                ui->repeat_us=now_us+(fresh ? 380000 : 90000);
            }
        }
        return 1;
    }
    int row = rows[ui->tab][ui->row];
    if ((pressed & (PAD_CIRCLE | PAD_TOUCH)) || (row == CLOSE_MENU && (pressed & PAD_CROSS))) {
        ui->open = 0;
        ui->wait_release = 1;
    } else if (pressed & (PAD_L1 | PAD_R1)) {
        ui->tab = (ui->tab + COUNT(rows) + ((pressed & PAD_L1) ? -1 : 1)) % COUNT(rows);
        ui->row = 0;
    } else if (buttons & (PAD_UP | PAD_DOWN)) {
        int fresh = (pressed & (PAD_UP | PAD_DOWN)) != 0;
        if (fresh || now_us >= ui->repeat_us) {
            int count = row_counts[ui->tab];
            ui->row = (ui->row + count + ((buttons & PAD_UP) ? -1 : 1)) % count;
            ui->repeat_us = now_us + (fresh ? 380000 : 90000);
        }
    } else if (row==ASSIGN && (pressed&PAD_CROSS)) {
        ui->editing=1;
        ui->binding=0;
    } else if (row==TEST_PAD && (pressed&PAD_CROSS)) {
        if (ui->tune.pad[ui->player].rumble) ui->test_until=now_us+350000;
    } else if (row==MODS && (pressed&PAD_CROSS)) {
        ui->mods_page=1;
        ui->mod_row=ui->mod_confirm=ui->mod_failed=0;
    } else if (row==UPDATES && (pressed&PAD_CROSS)) {
        ui->updates_page=ui->check_update=1;
        ui->scroll=0;
    } else if (row==RESTORE && (pressed&PAD_CROSS)) {
        pad_defaults(&ui->tune.pad[ui->player]);
        ui->save_failed=!save_settings(ui);
    } else if (pressed & PAD_SQUARE) {
        change(ui,row,0);
    } else if (row == UPLOAD || (row == TEXTURES && !ui->pack_installed)) {
        if (pressed & PAD_CROSS) ui->upload_pack = 1;
    } else if (pressed & (PAD_LEFT | PAD_RIGHT | PAD_CROSS)) {
        /* A held direction can scroll through labels, but never flip a switch twice. */
        change(ui, row, (pressed & PAD_LEFT) ? -1 : 1);
    }
    return 1;
}

int ui_pad_input(Ui *ui,const AppPad pads[4],uint32_t buttons,uint64_t now_us)
{
    // P1 navigates. A connected guest pad can also supply its own assignment.
    if (ui->listen && ui->player && pads[ui->player].connected)
        buttons|=pads[ui->player].buttons;
    return ui_input(ui,buttons,now_us);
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

int ui_label_width(int size, const char *text)
{
    return span_width(size, text, (int)strlen(text));
}

// The standings and lap overlays draw the same glyphs at several sizes.
// Retain just the coverage, so colors, alignment and shadow passes still
// blend against the current background. Collisions only cause a redraw.
enum { MASK_ROWS=104, MASK_WIDTH=64, MASK_COUNT=192 };
typedef struct {
    int size, glyph;
    uint8_t first[MASK_ROWS], last[MASK_ROWS];
    uint8_t alpha[MASK_ROWS][MASK_WIDTH];
} GlyphMask;

static void glyph(Canvas c, int x, int y, int size, uint32_t color, int g)
{
    const int w = osk_glyphs[g].width * size / FONT_SIZE;
    const int h = OSK_FONT_CELL * size / FONT_SIZE;
    const uint8_t *atlas = osk_font_atlas + osk_glyphs[g].x;
    static _Thread_local GlyphMask masks[MASK_COUNT];
    GlyphMask *m = w<=MASK_WIDTH && h<=MASK_ROWS ? &masks[(101u*size+g)%MASK_COUNT] : NULL;
    if (!m || m->glyph!=g || m->size!=size) {
        // Average four subpixel samples to preserve thin strokes.
        for (int j = 0; j < h; ++j) {
            int top = ((j * FONT_SIZE + FONT_SIZE / 4) / size) * OSK_FONT_ATLAS_WIDTH;
            int low = ((j * FONT_SIZE + 3 * FONT_SIZE / 4) / size) * OSK_FONT_ATLAS_WIDTH;
            int first=w, last=0;
            for (int i = 0; i < w; ++i) {
                int a = (i * FONT_SIZE + FONT_SIZE / 4) / size;
                int b = (i * FONT_SIZE + 3 * FONT_SIZE / 4) / size;
                unsigned alpha = (atlas[top+a]+atlas[top+b]+atlas[low+a]+atlas[low+b]+2)/4;
                if (!m) blend(c,x+i,y+j,color,alpha);
                else {
                    m->alpha[j][i]=(uint8_t)alpha;
                    if (alpha) {
                        if (first==w) first=i;
                        last=i+1;
                    }
                }
            }
            if (m) { m->first[j]=first; m->last[j]=last; }
        }
        if (!m) return;
        m->size=size;
        m->glyph=g;
    }
    for (int j=0;j<h;++j)
        for (int i=m->first[j];i<m->last[j];++i)
            blend(c,x+i,y+j,color,m->alpha[j][i]);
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
        glyph(c,left,top,size,color,g);
    }
}

void ui_label(uint32_t *pixels, int stride, int x, int baseline, int size,
              uint32_t color, const char *text)
{
    label((Canvas){pixels, stride}, x, baseline, size, color, text);
}

/* The largest size up to the given one at which the text fits. */
static int fit(int size, int room, const char *text)
{
    while (size > 8 && ui_label_width(size, text) > room) --size;
    return size;
}

static void center(Canvas c, int x, int y, int size, uint32_t color, const char *text)
{
    label(c, x - ui_label_width(size, text) / 2, y, size, color, text);
}

/* Same palette, tab strip and button legend as the Pokopia port. */
static const uint32_t white = 0xffffffff, band = 0xff263480, ink = 0xff343640,
                      action = 0xff3070e8, highlight = 0xff00a8ff,
                      value_bg = 0xffe4e7ee, key = 0xff3c3e48;

static void button(Canvas c, int x, int y, int shape, int style)
{
    for (int j = -16; j <= 16; ++j) {
        for (int i = -16; i <= 16; ++i) {
            int d = i * i + j * j;
            if (d <= 256) blend(c, x + i, y + j, key, d < 226 ? 255 : 140);
            if (!style && !shape && d >= 49 && d <= 90) blend(c, x + i, y + j, white, 255);
        }
    }
    if (style) {
        const int keys[]={13,14,15,12};
        center(c,x,y+7,20,pad_color(style,keys[shape]),pad_label(style,keys[shape]));
    } else if (shape==3) {
        for (int i=0;i<16;i++) {
            fill(c,x-i/2-1,y+i-8,3,1,white);
            fill(c,x+i/2-1,y+i-8,3,1,white);
        }
        fill(c,x-8,y+6,17,2,white);
    } else if (shape==2) {
        fill(c,x-8,y-8,17,17,white);
        fill(c,x-6,y-6,13,13,key);
    } else if (shape) {
        for (int i = -7; i <= 7; ++i) {
            fill(c, x + i - 1, y + i, 3, 1, white);
            fill(c, x + i - 1, y - i, 3, 1, white);
        }
    }
}

static const char *value_text(const Ui *ui, int row, char *s, size_t len)
{
    const Tuning *t=&ui->tune;
    const PadConfig *p=&t->pad[ui->player];
    switch (row) {
    case PRESET: return preset(ui)==1 ? "Performance" : preset(ui)==2 ? "Quality" : "Custom";
    case MUSIC: case ENGINE: case EFFECTS:
        snprintf(s,len,"%d%%",row==MUSIC ? t->music : row==ENGINE ? t->engine : t->effects); return s;
    case FOV: case DISTANCE: case HUD_SCALE:
        snprintf(s,len,"%d%%",row==FOV ? t->fov : row==DISTANCE ? t->distance : t->hud_scale); return s;
    case HUD_X: case HUD_Y:
        snprintf(s,len,"%+d",(row==HUD_X ? t->hud_x : t->hud_y)-50); return s;
    case PLAYER:snprintf(s,len,"Player %d",ui->player+1);return s;
    case LAYOUT:return layouts[p->layout];
    case GLYPHS:return styles[t->glyphs];
    case VIBRATION:snprintf(s,len,"%d%%",p->rumble);return p->rumble ? s : "Off";
    case TEST_PAD:return ui->test_until ? "Testing..." : "Test";
    case ASSIGN:return "Edit";
    case SWAP:return p->swap_sticks ? "On" : "Off";
    case RIGHT_DEAD:snprintf(s,len,"%d / 127",p->right_dead);return s;
    case TRIGGER:snprintf(s,len,"%d / 255",p->trigger);return s;
    case RESTORE:return "Reset";
    case ANISOTROPY:
        if (ui->max_anisotropy<2) return "Unavailable";
        if (ui->anisotropy==1) return "Off";
        snprintf(s,len,"%dx",ui->anisotropy>ui->max_anisotropy ? ui->max_anisotropy : ui->anisotropy);
        return s;
    case INTERPOLATION:
        if (!ui->gpu) return "Unavailable";
        return ui->interpolation ? "On" : "Off";
    case BRIGHTNESS: snprintf(s,len,"%d%%",ui->picture.brightness); return s;
    case CONTRAST: snprintf(s,len,"%d%%",ui->picture.contrast); return s;
    case SATURATION: snprintf(s,len,"%d%%",ui->picture.saturation); return s;
    case VOLUME: snprintf(s,len,"%d%%",ui->volume); return ui->volume ? s : "Muted";
    case DEAD_ZONE: snprintf(s,len,"%d / 127",ui->dead_zone); return s;
    case RESPONSE: snprintf(s,len,"%d%%",ui->sensitivity); return s;
    case CAP: snprintf(s, len, "%d fps", ui->target_fps); return s;
    case RESOLUTION:
        if (ui->render_height==448) return "Native 448p";
        if (ui->render_height==2160 && ui->widescreen) return "2160p (4K)";
        snprintf(s, len, "%dp", ui->render_height); return s;
    case WIDESCREEN: return ui->widescreen ? "On (16:9)" : "Off (4:3)";
    case WIDE_MENUS: return t->wide_menus ? "On (16:9)" : "Off (4:3)";
    case ANTI_ALIASING: return levels[ui->anti_aliasing];
    case SHARPNESS: return levels[ui->sharpness];
    case TEXTURES: return !ui->pack_installed ? "Install..." : ui->hd_textures ? "On" : "Off";
    case UPLOAD: return ui->pack_installed ? "Replace..." : "Install...";
    case MODS: return ui->mod_online ? "Off online" : "Manage...";
    case COUNTER: return ui->show_fps ? "On" : "Off";
    case DEBUG_INFO: return ui->show_debug ? "On" : "Off";
    case LOGS: return ui->anonymous_logs ? "On" : "Off";
    case NOTIFICATIONS: return ui->notifications ? "On" : "Off";
    case UPDATES:
        switch (update_state(ui)) {
        case UPDATE_OFFLINE: return "Unavailable";
        case UPDATE_CHECKING: return "Checking...";
        case UPDATE_CURRENT: return "Up to date";
        case UPDATE_AVAILABLE: snprintf(s,len,"%.12s available",ui->update->latest); return s;
        case UPDATE_UNLISTED: return "No release yet";
        case UPDATE_FAILED: return "Couldn't check";
        default: return "Off";
        }
    default: return "";
    }
}

static void stick_meter(Canvas c,const Ui *ui,int x,int y)
{
    // Raw displacement is visible even inside the highlighted dead zone.
    const int dx=ui->stick_x,dy=ui->stick_y,dead=ui->dead_zone;
    label(c,x,y+14,20,ink,"Left stick");
    for (int i=0;i<2;i++) {
        int cx=x+348+350*i, pos=i ? -dy : dx;
        char reading[20];
        snprintf(reading,sizeof reading,"%c %+d",i ? 'Y' : 'X',pos);
        label(c,cx-202,y+14,18,ink,reading);
        rounded(c,cx-112,y-1,224,18,6,0xffb6bed0);
        int span=(dead*110+63)/127;
        fill(c,cx-span,y-1,span*2+1,18,band);
        fill(c,cx+pos*110/128-3,y-5,7,26,pos>dead || pos< -dead ? action : highlight);
    }
}

static void window(Canvas c, const char *title, const char *hint, uint32_t color)
{
    fill(c, LEFT, TOP, W, H, 0xff182050);
    fill(c, LEFT + 4, TOP + 4, W - 8, 90, band);
    fill(c, LEFT + 4, TOP + 94, W - 8, H - 98, 0xffd6d9e0);
    label(c, X, TOP + 60, 32, white, title);
    label(c, X + ROW_W - ui_label_width(17, hint), TOP + 59, 17, color, hint);
}

static void check_mark(Canvas c, int x, int y)
{
    for (int j = -46; j <= 46; ++j)
        for (int i = -46; i <= 46; ++i) {
            int d = i * i + j * j;
            if (d <= 46 * 46) blend(c, x + i, y + j, 0xff26a65b, d < 45 * 45 ? 255 : 128);
        }
    for (int i = 0; i <= 16; ++i) fill(c, x - 24 + i, y - 4 + i, 8, 8, white);
    for (int i = 0; i <= 30; ++i) fill(c, x - 8 + i, y + 12 - i, 8, 8, white);
}

static UiRect updates(Canvas c, const Ui *ui)
{
    static const uint32_t muted = 0xff6e727e;
    const int state = update_state(ui);
    char line[96];
    window(c, "Updates", "You have version " REPORT_VERSION, 0xffbec8f0);
    if (state == UPDATE_AVAILABLE) {
        snprintf(line, sizeof line, "Version %s is available", ui->update->latest);
        label(c, X, TOP + 146, 30, band, line);
        label(c, X, TOP + 180, 19, ink, "Install the new version of this game to update. Your saves and settings stay.");
        rounded(c, X, TOP + 202, ROW_W, 392, 12, 0xfff7f8fa);
        label(c, X + 30, TOP + 240, 22, action, "What's new");
        NoteLine lines[NOTE_LINES];
        const int count = wrap_notes(ui->update->notes, lines);
        const int last = count > NOTE_ROWS ? count - NOTE_ROWS : 0;
        const int first = ui->scroll < last ? ui->scroll : last;
        for (int i = first; i < count && i < first + NOTE_ROWS; ++i) {
            char text[256];
            snprintf(text, sizeof text, "%.*s", lines[i].length, lines[i].text);
            label(c, X + 30 + lines[i].indent, TOP + 276 + 33 * (i - first), NOTE_SIZE, ink, text);
        }
        if (!count) label(c, X + 30, TOP + 276, NOTE_SIZE, muted, "No notes for this version.");
        const char *more = first && first < last ? "More above and below" : first ? "More above" :
                           last ? "More below" : "";
        label(c, X + ROW_W - 30 - ui_label_width(17, more), TOP + 239, 17, muted, more);
    } else {
        const char *title = "Update checks are off", *detail = "Turn on Send anonymous logs to check for updates.";
        switch (state) {
        case UPDATE_OFFLINE:
            title = "Update checks are unavailable";
            detail = "This build has no network connection.";
            break;
        case UPDATE_CHECKING:
            title = "Checking for updates...";
            detail = "This takes a few seconds.";
            break;
        case UPDATE_CURRENT:
            check_mark(c, WIDTH / 2, TOP + 270);
            title = "You're up to date";
            detail = "The game checks again every 30 minutes.";
            break;
        case UPDATE_UNLISTED:
            title = "No release yet";
            detail = "The update server has no release of this game.";
            break;
        case UPDATE_FAILED:
            title = "Couldn't check for updates";
            detail = "Check the network connection. The game tries again in two minutes.";
            break;
        }
        center(c, WIDTH / 2, TOP + 370, 30, ink, title);
        center(c, WIDTH / 2, TOP + 406, 20, muted, detail);
    }
    button(c, X + 16, TOP + 638,1,ui->tune.glyphs);
    label(c, X + 41, TOP + 645, 20, ink, "Check again");
    button(c, X + 216, TOP + 638,0,ui->tune.glyphs);
    label(c, X + 241, TOP + 645, 20, ink, "Back");
    if (last_scroll(ui)) label(c, X + 334, TOP + 645, 20, ink, "Up/Down  Scroll");
    return (UiRect){LEFT, TOP, W, H};
}

#include "ui/controls.h"

static UiRect mod_library(Canvas c,const Ui *ui)
{
    const char *hint=ui->mod_online ? "Online Play always uses original files" :
        ui->mod_failed ? "Could not save changes. Check storage." :
        ui->mod_changed ? "Restart the game to apply changes" :
        ui->mod_count<0 ? "Pack error or size limit. Started without mods." :
        ui->mod_count ? "Local play only. Higher slot numbers take priority." :
        "No mods loaded this session";
    window(c,"Mods",hint,ui->mod_changed || ui->mod_failed || ui->mod_count<0 ? 0xffffd678 : 0xffbec8f0);
    int any=0;
    for (int i=0;i<=MOD_SLOTS;i++) {
        int y=TOP+115+49*i;
        const ModSlot *slot=i ? ui->mods+i-1 : NULL;
        if (ui->mod_row==i) rounded(c,X-4,y-4,ROW_W+8,49,13,highlight);
        rounded(c,X,y,ROW_W,41,10,slot && !slot->name[0] ? value_bg : 0xfff7f8fa);
        if (!slot) {
            label(c,X+18,y+29,24,band,"Import mod ZIP");
            label(c,X+ROW_W-186,y+28,20,action,mod_space(ui) ? "From browser" : "Library full");
            continue;
        }
        char line[64];
        snprintf(line,sizeof line,"%d",i);
        center(c,X+27,y+28,21,band,line);
        if (!slot->name[0]) continue;
        any=1;
        label(c,X+60,y+28,fit(22,535,slot->name),ink,slot->name);
        snprintf(line,sizeof line,"%d file%s",slot->files,slot->files==1 ? "" : "s");
        label(c,X+612,y+28,19,ink,line);
        label(c,X+ROW_W-135,y+28,21,slot->enabled ? action : ink,
              slot->enabled ? "Enabled" : "Off");
    }
    const char *info=ui->mod_confirm ? "Remove this pack? Press Square again to confirm." :
        ui->mod_online ? "Leave Online Play to change your local mods." :
        !ui->mod_row && !mod_space(ui) ? "Remove a pack to free a slot." :
        !any ? "Install a trusted ZIP with replacement game files. Your disc stays intact." :
        "Hold L1 at launch to skip all mods. Online play may require a restart.";
    char mapped[128];
    center(c,WIDTH/2,TOP+595,21,band,pad_hint(mapped,sizeof mapped,ui->tune.glyphs,info));
    if (!ui->mod_online && !ui->mod_confirm && (ui->mod_row || mod_space(ui))) {
        button(c,X+23,TOP+638,1,ui->tune.glyphs);
        label(c,X+53,TOP+645,20,ink,ui->mod_row ? "Toggle" : "Import");
    }
    if (ui->mod_row && !ui->mod_online) {
        button(c,X+253,TOP+638,2,ui->tune.glyphs);
        label(c,X+283,TOP+645,20,ink,ui->mod_confirm ? "Confirm removal" : "Remove");
    }
    button(c,X+ROW_W-130,TOP+638,0,ui->tune.glyphs);
    label(c,X+ROW_W-100,TOP+645,20,ink,ui->mod_confirm ? "Cancel" : "Back");
    return (UiRect){LEFT,TOP,W,H};
}

static UiRect menu(Canvas c, const Ui *ui, const UiStats *stats)
{
    if (ui->mods_page) return mod_library(c,ui);
    static const char *const names[] = {
        "Frame rate cap", "Render resolution", "Widescreen", "Anti-aliasing", "Sharpness", "HD textures",
        "FPS counter", "Debug info", "Send anonymous logs",
        "Notifications", "Updates", "Upload texture pack",
        "Anisotropic filtering", "Frame interpolation", "Brightness", "Contrast", "Saturation",
        "Master volume", "Left stick dead zone", "Steering sensitivity",
        "Graphics preset", "Music", "Engines", "Sound effects",
        "Field of view", "Camera distance", "Race HUD scale", "HUD horizontal offset", "HUD vertical offset", "Widescreen menus",
        "Player", "Layout", "Button mapping", "Button style", "Vibration", "Test rumble", "Swap sticks",
        "Right stick dead zone", "Trigger threshold", "Default layout", "Mods"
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
    window(c, "Port settings", hint,
           resolution || aspect || textures || ui->save_failed ? 0xffffd678 : 0xffbec8f0);

    for (int i = 0; i < 2; ++i) {
        int kx = X + i * (ROW_W - 54);
        rounded(c, kx, TOP + 120, 54, 34, 7, key);
        center(c, kx + 27, TOP + 144, 20, white, pad_label(ui->tune.glyphs,i ? 11 : 10));
    }
    for (int i=0;i<COUNT(tabs);++i) {
        int tx=X+67+i*109;
        rounded(c,tx,TOP+112,101,50,8,ui->tab==i ? action : value_bg);
        center(c,tx+50,TOP+145,19,ui->tab==i ? white : ink,tabs[i]);
    }
    if (ui->tab==CONTROLS) {
        controls_panel(c,ui,stats);
        return (UiRect){LEFT,TOP,W,H};
    }
    char mapped[180];
    int dense=row_counts[ui->tab]>6;
    int row_h=ui->tab==SYSTEM ? 31 : dense ? 37 : 46;
    int inset=dense ? 5 : 8;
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
        if (ui->row == i && row != UPLOAD && row!=MODS && row!=UPDATES && row!=ASSIGN && row!=RESTORE && (row != TEXTURES || ui->pack_installed) &&
            (row!=ANISOTROPY || ui->max_anisotropy>1) && (row!=INTERPOLATION || ui->gpu)) {
            center(c, vx + 20, mid + 8, 23, ink, "<");
            center(c, vx + 232, mid + 8, 23, ink, ">");
        }
    }

    char status[96];
    int selected=rows[ui->tab][ui->row];
    if (ui->tab==GRAPHICS) {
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
                         : ui->target_fps == 120 ? "Use Picture to turn frame interpolation on or off at 120 Hz."
                         : "The frame rate cap changes display timing without changing game speed.";
        center(c, WIDTH / 2, TOP + 509, 19, ink, pad_hint(mapped,sizeof mapped,ui->tune.glyphs,help));
    } else if (ui->tab==PICTURE) {
        const char *help=selected==PRESET ? "Performance targets 1440p at 120 Hz. Quality targets 4K at 60 Hz. Restart to apply."
            : selected==ANISOTROPY && ui->max_anisotropy<2 ? "This renderer does not support anisotropic filtering."
            : selected==ANISOTROPY ? "Keeps the road clear into the distance. Higher levels use more GPU time."
            : selected==INTERPOLATION && !ui->gpu ? "Frame interpolation requires OpenGL."
            : selected==INTERPOLATION && stats->display_hz<120 ? "Set the frame rate cap to 120 fps and restart with a 120 Hz display."
            : selected==INTERPOLATION && ui->target_fps!=120 ? "Set the frame rate cap to 120 fps to use this option."
            : selected==INTERPOLATION ? "Adds intermediate race frames without changing the game clock."
            : selected==BRIGHTNESS ? "Lightens or darkens midtones while preserving black and white."
            : selected==CONTRAST ? "Adjusts the difference between light and dark areas."
            : selected==SATURATION ? "Adjusts color intensity. 100% keeps the original colors." : "Return to the game.";
        center(c,WIDTH/2,TOP+487,20,ink,help);
    } else if (ui->tab==AUDIO || ui->tab==VIEW) {
        const char *help=ui->tab==AUDIO ? "Music, engines and effects are mixed before the master volume." :
            selected==WIDE_MENUS ? (stats->active_widescreen ? "Extends menu backgrounds and spacing. Movies keep their original framing." :
                                   "Enable Widescreen in Graphics and restart to use 16:9 menus.") :
            selected==FOV || selected==DISTANCE ? "100% uses the original driving camera." :
            "Adjust the in-race display. Large offsets may move graphics off screen.";
        center(c,WIDTH/2,TOP+486,19,ink,pad_hint(mapped,sizeof mapped,ui->tune.glyphs,help));
    } else if (ui->tab==GAMEPLAY) {
        const char *help=selected==DEAD_ZONE ? "Raise this if your stick drifts at rest. The dark bands show the dead zone."
            : selected==RESPONSE ? "Higher values steer more quickly near the center. Full lock stays the same."
            : selected==VOLUME ? "Adjusts all game audio. Set to 0% to mute." : "Return to the game.";
        stick_meter(c,ui,X+28,TOP+385);
        center(c,WIDTH/2,TOP+459,20,ink,help);
        center(c,WIDTH/2,TOP+492,18,band,"Controller adjustments apply to all players on this console.");
    } else {
        snprintf(status,sizeof status,"Anonymous logs    %.32s",stats->log_status ? stats->log_status : "Off");
        const char *help=selected==UPLOAD ? "Press Cross to upload a texture ZIP. Restart to apply."
            : selected==MODS ? "Import or manage local mods. All mods are disabled online."
            : selected==COUNTER ? "Shows the number of game and interpolated frames drawn per second."
            : selected==DEBUG_INFO ? "Displays frame rates, render size, audio level and connected controllers."
            : selected==NOTIFICATIONS && !ui->anonymous_logs ? "Messages arrive with reports. Turn on Send anonymous logs to get them."
            : selected==NOTIFICATIONS ? "Shows new versions and messages from the maintainer outside online play."
            : selected==UPDATES ? "Press Cross to check for a new version and read what changed."
            : selected==CLOSE_MENU ? "Return to the game."
            : !ui->anonymous_logs ? "Reporting is off. No performance data or pictures are sent."
            : "Shares performance data, screenshots and live game pictures. Off stops all.";
        center(c,WIDTH/2,TOP+481,21,band,status);
        center(c,WIDTH/2,TOP+509,19,ink,pad_hint(mapped,sizeof mapped,ui->tune.glyphs,help));
    }

    if (rows[ui->tab][ui->row] == CLOSE_MENU)
        rounded(c, WIDTH / 2 - 113, TOP + 525, 226, 70, 15, highlight);
    rounded(c, WIDTH / 2 - 108, TOP + 530, 216, 60, 10, action);
    center(c, WIDTH / 2, TOP + 569, 25, white, "Close");
    button(c, X + 16, TOP + 638,1,ui->tune.glyphs);
    label(c, X + 41, TOP + 645, 20, ink, "Change");
    button(c, X + 166, TOP + 638,0,ui->tune.glyphs);
    label(c, X + 191, TOP + 645, 20, ink, "Close");
    if (ui->tab!=GRAPHICS && ui->tab!=SYSTEM) {
        button(c,X+303,TOP+638,2,ui->tune.glyphs);
        label(c,X+328,TOP+645,20,ink,pad_hint(mapped,sizeof mapped,ui->tune.glyphs,"Reset value      D-pad  Adjust      L1/R1  Tabs"));
    } else label(c, X + 284, TOP + 645, 20, ink,pad_hint(mapped,sizeof mapped,ui->tune.glyphs,"Left/Right  Change    Up/Down  Select    L1/R1  Tabs"));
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
    const PadConfig *paused=&ui->tune.pad[ui->pause_guide>=1 && ui->pause_guide<=4 ? ui->pause_guide-1 : 0];
    if (ui->open) panels.rects[panels.count++] = ui->updates_page ? updates(c, ui) : menu(c, ui, stats);
    else if (ui->pause_guide && (ui->pause_guide>1 || memcmp(paused->keys,default_keys,BIND_COUNT) ||
                                 paused->swap_sticks || ui->tune.glyphs)) {
        char line[120];
        snprintf(line,sizeof line,"P%d      Select   %s      /      Back   %s      /      Navigate   D-pad",
                 ui->pause_guide,pad_label(ui->tune.glyphs,14),pad_label(ui->tune.glyphs,13));
        int width=ui_label_width(22,line)+48;
        UiRect r={(WIDTH-width)/2,1033,width,39};
        panels.rects[panels.count++]=r;
        fill(c,r.x,r.y,r.w,r.h,0xff06173f);
        center(c,WIDTH/2,r.y+27,22,white,line);
    }
    if (ui->notice[0]) {
        UiRect r={360,48,1200,84};
        panels.rects[panels.count++]=r;
        fill(c,r.x,r.y,r.w,r.h,0xff182050);
        fill(c,r.x+3,r.y+3,r.w-6,r.h-6,band);
        fill(c,r.x+3,r.y+3,9,r.h-6,highlight);
        label(c,r.x+32,r.y+30,17,0xffbec8f0,"Mario Kart: Double Dash!!");
        label(c,r.x+32,r.y+64,fit(28,r.w-64,ui->notice),white,ui->notice);
    }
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
