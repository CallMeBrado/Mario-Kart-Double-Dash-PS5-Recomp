#pragma once
#include "app.h"
#include "tuning.h"
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif
/* Boot starts the game's own threads and the NTSC clock once per process. */
enum { GUEST_SAVE_FAILED = -2 };
int guest_boot(const char *image, const char *data_dir, int height, int widescreen, int32_t user);
unsigned guest_texture_pack(const char *data_dir, int enabled);
unsigned guest_retraces(void);
unsigned guest_submitted(void);
unsigned guest_presented(void);
/* For the anonymous reports, on the display thread. Writes the course while a
 * race is loaded, else nothing. Returns the frame rate the game should have
 * now, or 0 outside of a race and while it is paused. */
unsigned guest_context(char *stage, size_t size);
unsigned guest_interpolated(void);
/* Last drawn batch on the display thread, for local timing traces. */
typedef struct {
    unsigned commands, triangles, wide, results, compact;
    unsigned queue_us, render_us, present_us;
    unsigned matched, moved, eligible;
    unsigned hd_bytes;
    unsigned hd_us, hd_warm, hd_reuse, hd_binds, hd_failed;
    unsigned gl_draws, gl_culled, gl_pairs, gl_shadows;
} GuestWork;
/* Supply a monotonic clock during a local trace. NULL disables measurements. */
void guest_measure_frames(uint64_t (*clock_us)(void));
GuestWork guest_work(void);
unsigned guest_peak(void);
/* Direct samples go through the runtime's synchronized SI channel API. */
void guest_set_pads(const AppPad pads[4]);
/* Zero means software, otherwise the highest OpenGL anisotropy factor. */
int guest_options(int volume,int dead_zone,int sensitivity,int interpolate,int anisotropy);
void guest_tuning(const Tuning *settings);
int guest_pause_guide(void);
const unsigned char *guest_controller_art(void);
unsigned guest_motor_mask(void);
#ifdef __PROSPERO__
/* Called on the UI thread only after a successful boot. */
int ps5_capture_pad(int captured);
#endif
/* NULL pads means that a platform poller is the sole input writer.
   Returns the layout of the frame displayed, including repeat frames. */
FrameLayout guest_update(const AppPad pads[4], uint32_t *pixels, int stride, int aa, int sharpness);
void guest_shutdown(void);
#ifdef __cplusplus
}
#endif
