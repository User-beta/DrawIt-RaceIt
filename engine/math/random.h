// Small, fast, deterministic random number generator (permuted congruential generator, 32-bit output).
#pragma once

#include "../base/base.h"

struct Rng {
    u64 state = 0x853c49e6748fea9bull;
    u64 inc = 0xda3e39cb94b95bdbull;

    Rng() = default;
    explicit Rng(u64 seed, u64 stream = 0x5851f42d4c957f2dull) { reseed(seed, stream); }

    void reseed(u64 seed, u64 stream = 0x5851f42d4c957f2dull) {
        state = 0;
        inc = (stream << 1u) | 1u;
        next_u32();
        state += seed;
        next_u32();
    }
    u32 next_u32() {
        u64 old = state;
        state = old * 6364136223846793005ull + inc;
        u32 xorshifted = (u32)(((old >> 18u) ^ old) >> 27u);
        u32 rot = (u32)(old >> 59u);
        return (xorshifted >> rot) | (xorshifted << ((0u - rot) & 31u));
    }
    // Uniform in [0, 1).
    f32 next_f32() { return (f32)(next_u32() >> 8) * (1.0f / 16777216.0f); }
    f32 range(f32 lo, f32 hi) { return lo + (hi - lo) * next_f32(); }
    // Uniform integer in [lo, hi].
    i32 range_i(i32 lo, i32 hi) {
        if (hi <= lo) return lo;
        u32 span = (u32)(hi - lo) + 1u;
        return lo + (i32)(next_u32() % span);
    }
    bool chance(f32 p) { return next_f32() < p; }
};
