/* Host-only game boundary for the browser integration test. */
#include "guest.h"
#include "netplay.h"
#include "setup.h"
#include "online.h"
#include "mods.h"
#include <string.h>
#include "texpack.h"
#include <assert.h>
#include <stdio.h>

unsigned test_syncs;
int __real_fsync(int fd);
int __wrap_fsync(int fd) { ++test_syncs; return __real_fsync(fd); }
static unsigned starts;
static unsigned presented=1;
unsigned net_driver_mask(void) { return 0x1fffe; }
unsigned net_kart_mask(void) { return 0xff; }
static uint32_t screen[1920*1080];
unsigned guest_texture_pack(const char *dir, int enabled) {
    char path[512];
    snprintf(path,sizeof path,"%s/textures.zip",dir);
    TexPack *p=texpack_open(path);
    unsigned count=texpack_count(p);
    texpack_close(p);
    assert(enabled && count == 1);
    return count;
}
int guest_boot(const char *image, const char *dir, int height, int widescreen, int32_t user) {
    assert(user==1);
    (void)dir;
    assert(setup_valid_disc(image) && height==1440 && widescreen);
    starts++;
    return 0;
}
void guest_shutdown(void) {}
void guest_tuning(const Tuning *settings) { (void)settings; }
int guest_pause_guide(void) { return 0; }
const unsigned char *guest_controller_art(void) { return NULL; }
unsigned guest_motor_mask(void) { return 0; }
unsigned guest_context(char *stage,size_t size) {
    if (size) stage[0]=0;
    return 0;
}
int guest_options(int volume,int dead,int response,int interp,int filter) {
    assert(volume==100 && dead==15 && response==100 && interp && filter==1);
    return 0;
}
unsigned guest_retraces(void) { return 1; }
unsigned guest_presented(void) { return presented; }
const NetTag *net_display_tags(unsigned seed) { (void)seed; return NULL; }
unsigned guest_interpolated(void) { return 0; }
unsigned guest_peak(void) { return 0; }
FrameLayout guest_update(const AppPad pads[4], uint32_t *pixels, int stride, int aa, int sharpness) {
    (void)pads; (void)stride;
    assert(!aa && !sharpness);
    pixels[0]=0xffabcdef;
    return FRAME_STANDARD;
}

static void step(uint32_t buttons) {
    AppPad pads[4]={0};
    pads[0]=(AppPad){buttons,128,128,128,128,0,0,1};
    static uint64_t now;
    now+=510000;
    app_frame(screen,1920,now,pads);
}
static void tap(uint32_t buttons) {
    step(buttons);
    step(0);
}
void test_launch_handoff(void) {
    assert(!app_launch_ready());
    presented=0;
    step(0);
    assert(!app_launch_ready());
    presented=1;
    step(0);
    assert(app_launch_ready());
}
void test_launch_failure(void) {
    assert(!app_launch_ready());
    app_save_user(-1);
    step(0);
    assert(app_launch_ready());
}
void open_pack_menu(void) {
    // Hold touchpad, select System, then Upload texture pack.
    step(0x100000);
    step(0x100000);
    tap(0x100000);
    tap(0x400);
    for (unsigned i=0;i<4;++i) tap(0x40);
    tap(0x4000);
    assert(screen[0]==0xff101e3b);
}
void close_pack_menu(void) {
    step(0);
    tap(0x2000);
    tap(0x2000);
    assert(screen[0]==0xffabcdef);
}
void open_mod_menu(void) {
    step(0x100000);
    step(0x100000);
    tap(0x100000);
    tap(0x400);
    for (unsigned i=0;i<6;i++) tap(0x40);
    tap(0x4000);
    tap(0x4000);
    assert(screen[0]==0xff101e3b);
}
void close_mod_menu(void) {
    step(0);
    tap(0x2000);
    tap(0x2000);
    tap(0x2000);
    assert(screen[0]==0xffabcdef);
}
void test_dirty_online(void) {
    net_menu(1);
    step(0);
    assert(online_view()->phase==NET_HINT);
    tap(0x1000);
    assert(online_view()->phase==NET_ERROR && strstr(online_view()->error,"Restart"));
    assert(!mods_online_safe());
    tap(0x2000);
    net_menu(0);
    step(0);
}
/* The first start asks for a resolution. A button still held from setup
 * does not answer. */
int choose_resolution(void) {
    step(0x4000);
    step(0x4000);
    assert(app_launch_ready() && !starts && screen[0]==0xff101e3b);
    step(0);
    FILE *out=fopen("build/preview/resolution.bgra","wb");
    if (out) {
        fwrite(screen,1,sizeof screen,out);
        fclose(out);
    }
    tap(0x40);
    tap(0x10);
    assert(!starts);
    tap(0x4000);
    return (int)starts;
}
int boot_tick(void) {
    step(0);
    assert(app_launch_ready());
    if (!starts) {
        assert(screen[0]==0xff101e3b);
        FILE *out=fopen("build/preview/setup.bgra","wb");
        if (out) {
            fwrite(screen,1,sizeof screen,out);
            fclose(out);
        }
    } else assert(screen[0]==0xffabcdef);
    return (int)starts;
}
