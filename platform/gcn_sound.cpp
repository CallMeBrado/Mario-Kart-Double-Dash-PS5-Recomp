/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Device backend for gcn-recomp/runtime/audio.cpp. PS5 AudioOut ABI and
 * parameters follow Pokopia's horizon/ps4-pcm-native.cpp and AudioOut.h. */
#include "sound.h"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <pthread.h>
#include <time.h>

void audio_render(int16_t *out, int frames);

#ifdef __PROSPERO__
extern "C" {
int32_t sceAudioOutInit(void);
int32_t sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t length,
                        uint32_t rate, uint32_t format);
int32_t sceAudioOutOutput(int32_t port, const void *samples);
int32_t sceAudioOutClose(int32_t port);
int sceKernelUsleep(unsigned int us);
}
#endif

namespace {
constexpr unsigned rate = 48000;
constexpr unsigned frames = AudioGain::frames;
std::atomic<bool> running{false};
std::atomic<unsigned> peak{0};
std::atomic<int> volume{100};
pthread_t mixer;

#ifdef __PROSPERO__
int32_t output;

int32_t open_device()
{
    constexpr uint32_t already_initialized = 0x8026000e;
    constexpr int32_t user_system = 0xff, main_port = 0, s16_stereo = 1;
    int32_t init = sceAudioOutInit();
    if (init < 0 && static_cast<uint32_t>(init) != already_initialized) return -1;
    return sceAudioOutOpen(user_system, main_port, 0, frames, rate, s16_stereo);
}
#endif

uint64_t now_us()
{
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1000000 + t.tv_nsec / 1000;
}

void *mix(void *)
{
    alignas(64) int16_t blocks[2][frames * 2];
    AudioGain gain;
    unsigned next = 0;
    uint64_t deadline = now_us();
    while (running.load(std::memory_order_relaxed)) {
        auto &block = blocks[next];
        next ^= 1;
        audio_render(block, frames);
        gain.apply(block);
        unsigned max = 0;
        for (int sample : block) {
            unsigned level = static_cast<unsigned>(sample < 0 ? -sample : sample);
            if (level > max) max = level;
        }
        unsigned previous = peak.load(std::memory_order_relaxed);
        while (previous < max &&
               !peak.compare_exchange_weak(previous, max, std::memory_order_relaxed)) {}
#ifdef __PROSPERO__
        // AudioOut paces submission. Alternate buffers until the next output.
        if (output > 0) {
            if (sceAudioOutOutput(output, block) >= 0) continue;
            sceAudioOutClose(output);
            output = -1;
        }
#endif
        // On the host, or if AudioOut fails, keep the guest's stream moving.
        // The sink runs independently of video refresh and the frame cap.
        const uint64_t now = now_us();
        deadline += frames * 1000000u / rate;
        if (deadline < now) deadline = now;
        unsigned delay = static_cast<unsigned>(deadline - now);
#ifdef __PROSPERO__
        sceKernelUsleep(delay);
#else
        timespec t{0, static_cast<long>(delay) * 1000};
        nanosleep(&t, nullptr);
#endif
    }
#ifdef __PROSPERO__
    if (output > 0) {
        sceAudioOutOutput(output, nullptr);
        sceAudioOutClose(output);
    }
#endif
    return nullptr;
}
} // namespace

void audio_set_volume(unsigned percent)
{
    volume.store(percent>100 ? 100 : int(percent),std::memory_order_relaxed);
}

AudioGain::AudioGain() : current(volume.load(std::memory_order_relaxed)) {}

void AudioGain::apply(int16_t (&stereo)[frames * 2])
{
    const int target=volume.load(std::memory_order_relaxed);
    if (current==100 && target==100) return;
    if (!current && !target) {
        std::memset(stereo,0,sizeof stereo);
        return;
    }
    // Span one 5.33 ms block, from the last gain to the exact new level.
    // Multiplication stays within signed 32-bit range even for -32768.
    constexpr int steps=frames-1;
    int gain=current*steps;
    for (unsigned i=0;i<frames*2;i+=2) {
        stereo[i]=int16_t(stereo[i]*gain/(100*steps));
        stereo[i+1]=int16_t(stereo[i+1]*gain/(100*steps));
        gain+=target-current;
    }
    current=target;
}

bool audio_open()
{
    if (running.load()) return true;
    peak.store(0);
#ifdef __PROSPERO__
    output = open_device();
    const bool opened = output > 0;
#else
    const bool opened = true;
#endif
    running.store(true);
    if (pthread_create(&mixer, nullptr, mix, nullptr) == 0) return opened;
    running.store(false);
#ifdef __PROSPERO__
    if (output > 0) sceAudioOutClose(output);
#endif
    return false;
}

void audio_close()
{
    if (running.exchange(false)) pthread_join(mixer, nullptr);
}

unsigned audio_peak()
{
    return peak.exchange(0, std::memory_order_relaxed);
}
