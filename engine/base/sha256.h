// SHA-256 (FIPS 180-4), used to check downloaded updates. Our own implementation, so it works the
// same on every platform.
#pragma once

#include "base.h"

struct Sha256 {
    u32 state[8];
    u64 total = 0;      // bytes hashed so far
    u8 block[64];
    u32 used = 0;       // bytes waiting in block

    Sha256();
    void update(const void* data, usize size);
    void finish(u8 out[32]);
};

void sha256(const void* data, usize size, u8 out[32]);
// Lower-case hex of a 32-byte digest into out (65 bytes with the terminating zero).
void sha256_hex(const u8 digest[32], char out[65]);
