#pragma once
#include "app.h"

#ifdef __cplusplus
extern "C" {
#endif
/* Boot starts the game's own threads and the NTSC clock once per process. */
int guest_boot(const char *image, const char *data_dir, int height);
unsigned guest_retraces(void);
unsigned guest_presented(void);
unsigned guest_peak(void);
void guest_update(const AppPad pads[4], uint32_t *pixels, int stride);
void guest_shutdown(void);
#ifdef __cplusplus
}
#endif
