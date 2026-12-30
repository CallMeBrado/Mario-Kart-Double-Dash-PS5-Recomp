// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atomic>
#include <cstdint>

namespace tuning {
inline std::atomic<uint64_t> bindings[4]{};
inline std::atomic<unsigned> guide_player{},local_players{},glyphs{};
// Low byte holds the current motor state. The high byte latches starts
// shorter than a display interval (e.g. two guest ticks per 30 Hz frame).
inline std::atomic<unsigned> motors{};
inline void motor(unsigned port,unsigned command) {
    if (port>=8) return;
    if (command==1) motors.fetch_or(0x101u<<port,std::memory_order_relaxed);
    else motors.fetch_and(~(1u<<port),std::memory_order_relaxed);
}
inline unsigned read_motors() {
    unsigned state=motors.fetch_and(255u,std::memory_order_relaxed);
    return (state|(state>>8))&255u;
}
inline std::atomic<unsigned> sound{0x646464},camera{0x6464},hud{0x323264};
inline std::atomic<bool> driving{};
inline std::atomic<bool> pause_guide{},native_pause{};
inline bool in_pause_menu() {
    return pause_guide.load(std::memory_order_relaxed) || native_pause.load(std::memory_order_relaxed);
}
inline uint64_t current_bindings(unsigned port=0,bool racing=driving.load(std::memory_order_relaxed),
                                 bool paused=in_pause_menu()) {
    return racing && !paused ? bindings[port].load(std::memory_order_relaxed) : 0;
}

inline unsigned channel(unsigned format,unsigned base,bool loop) {
    // US GM4E01: the streamed stereo ring and bgm_0.aw instrument bank
    // precede se00_0.aw. Its engine loops form one contiguous group.
    if (format==16 || (base>=0x09bee0 && base<0x328580)) return 0;
    if (loop && base>=0x4b8100 && base<0x5b5340) return 1;
    return 2;
}

inline void mix(int16_t *samples,unsigned count,unsigned format,unsigned base,bool loop) {
    unsigned gains=sound.load(std::memory_order_relaxed);
    if (gains==0x646464) return;
    unsigned gain=(gains>>(8*channel(format,base,loop)))&255;
    if (gain!=100) for (unsigned i=0;i<count;i++) samples[i]=int16_t(int(samples[i])*int(gain)/100);
}

inline float fov(float original) {
    if (!driving.load(std::memory_order_relaxed)) return original;
    unsigned scale=camera.load(std::memory_order_relaxed)&255;
    if (scale==100 || !(original>1 && original<120)) return original;
    float value=original*float(scale)*0.01f;
    return value>120.f ? 120.f : value;
}
}
