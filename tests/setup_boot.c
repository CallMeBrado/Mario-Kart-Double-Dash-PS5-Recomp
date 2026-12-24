/* Host-only game boundary for the browser integration test. */
#include "guest.h"
#include "setup.h"
#include <assert.h>
#include <stdio.h>

static unsigned starts;
static uint32_t screen[1920*1080];
int guest_boot(const char *image, const char *dir, int height, int widescreen) {
    (void)dir;
    assert(setup_valid_disc(image) && height==448 && widescreen);
    starts++;
    return 0;
}
void guest_shutdown(void) {}
unsigned guest_retraces(void) { return 1; }
unsigned guest_presented(void) { return 1; }
unsigned guest_interpolated(void) { return 0; }
unsigned guest_peak(void) { return 0; }
FrameLayout guest_update(const AppPad pads[4], uint32_t *pixels, int stride, int aa, int sharpness) {
    (void)pads; (void)stride;
    assert(!aa && !sharpness);
    pixels[0]=0xffabcdef;
    return FRAME_STANDARD;
}

int boot_tick(void) {
    AppPad pads[4]={0};
    static uint64_t now;
    now+=510000;
    app_frame(screen,1920,now,pads);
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
