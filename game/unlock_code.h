// Hidden settings: a short digit code typed quickly reveals them (7 7 5 5 4 4 shows the "Car
// handling" chooser with Formula handling (beta)). Number row and numpad both type digits, so the
// detector reads the typed text. Each digit must follow the previous one within
// UNLOCK_CODE_GAP_S seconds; anything else (another character, a pause) starts over, but a digit
// that can begin the code again keeps counting (7 7 7 5 5 4 4 still works).
#pragma once

#include "../engine/base/base.h"

constexpr const char* HANDLING_UNLOCK_CODE = "775544";
constexpr f32 UNLOCK_CODE_GAP_S = 1.0f;

struct UnlockCode {
    const char* code = HANDLING_UNLOCK_CODE;
    u32 matched = 0;   // digits of the code typed so far
    f32 last_t = 0;    // time of the last digit
};

// Feeds one typed character at time t (seconds). True when it completes the code (then it starts
// over).
inline bool unlock_code_feed(UnlockCode* u, u32 ch, f32 t) {
    u32 n = 0;
    while (u->code[n]) n++;
    if (u->matched > 0 && (t - u->last_t > UNLOCK_CODE_GAP_S || t < u->last_t)) u->matched = 0;
    u->last_t = t;
    if (n == 0 || ch > 127) {
        u->matched = 0;
        return false;
    }
    // The longest end of (matched digits + ch) that is a start of the code.
    char buf[16];
    u32 len = Min(u->matched, 14u);
    for (u32 i = 0; i < len; i++) buf[i] = u->code[i];
    buf[len++] = (char)ch;
    u32 best = 0;
    for (u32 k = Min(len, n); k > 0; k--) {
        bool ok = true;
        for (u32 i = 0; i < k && ok; i++) ok = buf[len - k + i] == u->code[i];
        if (ok) {
            best = k;
            break;
        }
    }
    u->matched = best;
    if (best == n) {
        u->matched = 0;
        return true;
    }
    return false;
}

// Feeds every character of a frame's typed text (UTF-8; anything not ASCII breaks the code).
inline bool unlock_code_feed_text(UnlockCode* u, const char* text, usize len, f32 t) {
    bool done = false;
    for (usize i = 0; i < len; i++) done |= unlock_code_feed(u, (u8)text[i], t);
    return done;
}
