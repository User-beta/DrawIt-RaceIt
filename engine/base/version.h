// Game versions "major.minor.patch": parsing and ordering (used by the updater).
#pragma once

#include "str.h"

struct Version {
    u32 major = 0, minor = 0, patch = 0;
};

// False unless s is exactly three dot-separated numbers.
inline bool version_parse(Str s, Version* out) {
    u32 parts[3] = {0, 0, 0};
    u32 part = 0;
    bool digit = false;
    for (usize i = 0; i < s.len; i++) {
        char c = s.ptr[i];
        if (c >= '0' && c <= '9') {
            if (parts[part] > 100000000u) return false;
            parts[part] = parts[part] * 10 + (u32)(c - '0');
            digit = true;
        } else if (c == '.' && digit && part < 2) {
            part++;
            digit = false;
        } else {
            return false;
        }
    }
    if (part != 2 || !digit) return false;
    out->major = parts[0];
    out->minor = parts[1];
    out->patch = parts[2];
    return true;
}

// <0 when a is older than b, 0 when equal, >0 when newer.
inline int version_compare(const Version& a, const Version& b) {
    if (a.major != b.major) return a.major < b.major ? -1 : 1;
    if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
    if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
    return 0;
}
