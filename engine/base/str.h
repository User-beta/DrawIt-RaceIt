// UTF-8 string view (Str) and growable string buffer (StrBuf).
#pragma once

#include "array.h"

struct Str {
    const char* ptr = "";
    usize len = 0;

    constexpr Str() = default;
    constexpr Str(const char* p, usize n) : ptr(p), len(n) {}
    Str(const char* cstr) : ptr(cstr ? cstr : ""), len(cstr ? strlen(cstr) : 0) {}

    char operator[](usize i) const { return ptr[i]; }
    bool empty() const { return len == 0; }
};

bool str_eq(Str a, Str b);
bool str_eq_nocase(Str a, Str b);
bool str_starts_with(Str s, Str prefix);
bool str_ends_with(Str s, Str suffix);
Str str_sub(Str s, usize from, usize n = (usize)-1);
Str str_trim(Str s);
isize str_find(Str s, char c, usize from = 0);
isize str_find(Str s, Str needle, usize from = 0);
u64 str_hash(Str s);

// Decodes one code point at s[*i] and advances *i. Invalid bytes give U+FFFD.
u32 utf8_next(Str s, usize* i);
// Writes the UTF-8 form of cp into out (at least 4 bytes) and returns the byte count.
u32 utf8_encode(u32 cp, char* out);
// Number of code points.
usize utf8_length(Str s);
// Byte offset of the code point before byte offset i.
usize utf8_prev(Str s, usize i);

struct StrBuf {
    Array<char> buf;  // always null-terminated when not empty

    StrBuf() = default;
    StrBuf(Str s) { set(s); }
    StrBuf(StrBuf&&) noexcept = default;
    StrBuf& operator=(StrBuf&&) noexcept = default;

    const char* c_str() const { return buf.count ? buf.data : ""; }
    usize len() const { return buf.count ? buf.count - 1 : 0; }
    Str str() const { return Str(c_str(), len()); }
    operator Str() const { return str(); }

    void clear();
    void set(Str s);
    void append(Str s);
    void append_char(char c);
    void append_codepoint(u32 cp);
    void appendf(const char* fmt, ...) PRINTF_FMT(2, 3);
    void truncate(usize n);
    void erase(usize from, usize n);
    void insert(usize at, Str s);
};

StrBuf str_format(const char* fmt, ...) PRINTF_FMT(1, 2);
StrBuf str_copy(Str s);
