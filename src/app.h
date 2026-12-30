#pragma once
#include <stdint.h>

typedef struct {
    uint32_t buttons;
    uint8_t lx, ly, rx, ry, l2, r2, connected;
} AppPad;

typedef enum { FRAME_STANDARD, FRAME_WIDE, FRAME_WIDE_RESULTS } FrameLayout;

#ifdef __cplusplus
extern "C" {
#endif
void app_init(const char *game_dir, const char *data_dir, unsigned display_hz);
/* Set the launch profile before the first frame, including browser setup. */
void app_save_user(int32_t user);
void app_frame(uint32_t *pixels, int stride, uint64_t now_us, const AppPad pads[4]);
void app_rumble(uint64_t now_us,uint8_t levels[4]);
void app_shutdown(void);
int app_target_fps(void);
/* Check after submitting a frame, before dismissing the system splash. */
int app_launch_ready(void);
#ifdef MKDD_OPENGL
void app_test_height(int height);
#endif
#ifdef __cplusplus
}
#endif
