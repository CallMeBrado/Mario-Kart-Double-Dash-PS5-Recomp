/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Live View pictures must decode to the pixels that went in. */
#include "reports/jpeg.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "third_party/stb_image.h"

static void check(int width, int height, int kind, double most)
{
    const size_t size = (size_t)width * (size_t)height * 3;
    unsigned char *rgb = malloc(size), *jpeg = malloc(size / 2 + 4096);
    assert(rgb && jpeg);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x) {
            unsigned char *p = rgb + ((size_t)y * width + x) * 3;
            p[0] = kind ? (x / 64 & 1) * 255 : x * 255 / width;
            p[1] = kind ? (y / 48 & 1) * 255 : y * 255 / height;
            p[2] = kind ? 40 : 128;
        }
    const size_t n = report_jpeg(rgb, width, height, 55, jpeg, size / 2 + 4096);
    assert(n > 600 && n < size / 6);
    /* A buffer that is too small must be reported, not overrun. */
    unsigned char *tight = malloc(n);
    assert(tight);
    tight[n - 1] = 0x5b;
    assert(!report_jpeg(rgb, width, height, 55, tight, n - 1) && tight[n - 1] == 0x5b);
    free(tight);
    int w, h, channels;
    unsigned char *out = stbi_load_from_memory(jpeg, (int)n, &w, &h, &channels, 3);
    assert(out && w == width && h == height && channels == 3);
    double sum = 0;
    for (size_t i = 0; i < size; ++i) sum += abs(out[i] - rgb[i]);
    assert(sum / (double)size < most);
    stbi_image_free(out);
    free(jpeg);
    free(rgb);
}

int main(void)
{
    check(1280, 720, 0, 2);
    check(1280, 720, 1, 4);
    check(480, 270, 0, 3);
    puts("Live View pictures decode correctly");
}
