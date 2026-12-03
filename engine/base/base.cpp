#include "base.h"
#include "arena.h"
#include "log.h"
#include "str.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

// ---------------------------------------------------------------------------------------------
// Fatal errors

static FatalHandler g_fatal_handler = nullptr;

void set_fatal_handler(FatalHandler handler) { g_fatal_handler = handler; }

void fatal_error(const char* fmt, ...) {
    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    log_msg(LogLevel::Error, "FATAL: %s", msg);
    if (g_fatal_handler) g_fatal_handler(msg);
    fprintf(stderr, "FATAL: %s\n", msg);
    fflush(stderr);
    abort();
}

// ---------------------------------------------------------------------------------------------
// Memory

void* mem_alloc(usize size) {
    void* p = malloc(size ? size : 1);
    if (!p) fatal_error("Out of memory (%llu bytes)", (unsigned long long)size);
    return p;
}

void* mem_alloc_zero(usize size) {
    void* p = calloc(1, size ? size : 1);
    if (!p) fatal_error("Out of memory (%llu bytes)", (unsigned long long)size);
    return p;
}

void* mem_realloc(void* ptr, usize size) {
    void* p = realloc(ptr, size ? size : 1);
    if (!p) fatal_error("Out of memory (%llu bytes)", (unsigned long long)size);
    return p;
}

void mem_free(void* ptr) { free(ptr); }

u64 hash_bytes(const void* data, usize size, u64 seed) {
    const u8* p = (const u8*)data;
    u64 h = seed;
    for (usize i = 0; i < size; i++) {
        h ^= p[i];
        h *= 0x100000001b3ull;
    }
    return h;
}

// ---------------------------------------------------------------------------------------------
// Log

static LogSink g_log_sink = nullptr;

void log_set_sink(LogSink sink) { g_log_sink = sink; }

void log_msg(LogLevel level, const char* fmt, ...) {
    char msg[2048];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    if (g_log_sink) {
        g_log_sink(level, msg);
    } else {
        const char* tag = level == LogLevel::Error ? "error" : level == LogLevel::Warn ? "warn" : "info";
        fprintf(stderr, "[%s] %s\n", tag, msg);
    }
}

// ---------------------------------------------------------------------------------------------
// Str

bool str_eq(Str a, Str b) { return a.len == b.len && (a.len == 0 || memcmp(a.ptr, b.ptr, a.len) == 0); }

static char lower_ascii(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

bool str_eq_nocase(Str a, Str b) {
    if (a.len != b.len) return false;
    for (usize i = 0; i < a.len; i++)
        if (lower_ascii(a.ptr[i]) != lower_ascii(b.ptr[i])) return false;
    return true;
}

bool str_starts_with(Str s, Str prefix) {
    return s.len >= prefix.len && memcmp(s.ptr, prefix.ptr, prefix.len) == 0;
}

bool str_ends_with(Str s, Str suffix) {
    return s.len >= suffix.len && memcmp(s.ptr + s.len - suffix.len, suffix.ptr, suffix.len) == 0;
}

Str str_sub(Str s, usize from, usize n) {
    if (from > s.len) from = s.len;
    if (n > s.len - from) n = s.len - from;
    return Str(s.ptr + from, n);
}

Str str_trim(Str s) {
    usize a = 0, b = s.len;
    while (a < b && (s.ptr[a] == ' ' || s.ptr[a] == '\t' || s.ptr[a] == '\r' || s.ptr[a] == '\n')) a++;
    while (b > a && (s.ptr[b - 1] == ' ' || s.ptr[b - 1] == '\t' || s.ptr[b - 1] == '\r' || s.ptr[b - 1] == '\n')) b--;
    return Str(s.ptr + a, b - a);
}

isize str_find(Str s, char c, usize from) {
    for (usize i = from; i < s.len; i++)
        if (s.ptr[i] == c) return (isize)i;
    return -1;
}

isize str_find(Str s, Str needle, usize from) {
    if (needle.len == 0) return (isize)Min(from, s.len);
    if (needle.len > s.len) return -1;
    for (usize i = from; i + needle.len <= s.len; i++)
        if (memcmp(s.ptr + i, needle.ptr, needle.len) == 0) return (isize)i;
    return -1;
}

u64 str_hash(Str s) { return hash_bytes(s.ptr, s.len); }

u32 utf8_next(Str s, usize* i) {
    const u8* p = (const u8*)s.ptr;
    usize n = s.len;
    usize k = *i;
    if (k >= n) return 0;
    u8 c = p[k];
    if (c < 0x80) {
        *i = k + 1;
        return c;
    }
    u32 cp;
    u32 extra;
    if ((c & 0xE0) == 0xC0) {
        cp = c & 0x1F;
        extra = 1;
    } else if ((c & 0xF0) == 0xE0) {
        cp = c & 0x0F;
        extra = 2;
    } else if ((c & 0xF8) == 0xF0) {
        cp = c & 0x07;
        extra = 3;
    } else {
        *i = k + 1;
        return 0xFFFD;
    }
    if (k + extra >= n) {
        *i = n;
        return 0xFFFD;
    }
    for (u32 j = 1; j <= extra; j++) {
        u8 cc = p[k + j];
        if ((cc & 0xC0) != 0x80) {
            *i = k + j;
            return 0xFFFD;
        }
        cp = (cp << 6) | (cc & 0x3F);
    }
    *i = k + 1 + extra;
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return 0xFFFD;
    return cp;
}

u32 utf8_encode(u32 cp, char* out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp >= 0xD800 && cp <= 0xDFFF) cp = 0xFFFD;
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    if (cp > 0x10FFFF) return utf8_encode(0xFFFD, out);
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

usize utf8_length(Str s) {
    usize i = 0, n = 0;
    while (i < s.len) {
        utf8_next(s, &i);
        n++;
    }
    return n;
}

usize utf8_prev(Str s, usize i) {
    if (i == 0) return 0;
    if (i > s.len) i = s.len;
    i--;
    while (i > 0 && (((u8)s.ptr[i]) & 0xC0) == 0x80) i--;
    return i;
}

// ---------------------------------------------------------------------------------------------
// StrBuf

void StrBuf::clear() { buf.clear(); }

void StrBuf::set(Str s) {
    buf.clear();
    append(s);
}

void StrBuf::append(Str s) {
    if (s.len == 0) {
        if (buf.count == 0) buf.push('\0');
        return;
    }
    usize old = len();
    // s may point into our own buffer, so copy through a reservation first.
    u32 need = (u32)(old + s.len + 1);
    if (need > buf.capacity) {
        bool inside = buf.data && s.ptr >= buf.data && s.ptr < buf.data + buf.capacity;
        usize offset = inside ? (usize)(s.ptr - buf.data) : 0;
        buf.reserve(need);
        if (inside) s.ptr = buf.data + offset;
    }
    memmove(buf.data + old, s.ptr, s.len);
    buf.count = need;
    buf.data[need - 1] = '\0';
}

void StrBuf::append_char(char c) { append(Str(&c, 1)); }

void StrBuf::append_codepoint(u32 cp) {
    char tmp[4];
    u32 n = utf8_encode(cp, tmp);
    append(Str(tmp, n));
}

void StrBuf::appendf(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    if (n > 0) {
        usize old = len();
        buf.reserve((u32)(old + (usize)n + 1));
        vsnprintf(buf.data + old, (usize)n + 1, fmt, args);
        buf.count = (u32)(old + (usize)n + 1);
    } else if (buf.count == 0) {
        buf.push('\0');
    }
    va_end(args);
}

void StrBuf::truncate(usize n) {
    if (n >= len()) return;
    buf.count = (u32)(n + 1);
    buf.data[n] = '\0';
}

void StrBuf::erase(usize from, usize n) {
    usize l = len();
    if (from >= l) return;
    if (n > l - from) n = l - from;
    memmove(buf.data + from, buf.data + from + n, l - from - n + 1);
    buf.count -= (u32)n;
}

void StrBuf::insert(usize at, Str s) {
    usize l = len();
    if (at > l) at = l;
    StrBuf tail = str_copy(Str(c_str() + at, l - at));
    truncate(at);
    if (buf.count == 0) buf.push('\0');
    append(s);
    append(tail.str());
}

StrBuf str_format(const char* fmt, ...) {
    StrBuf out;
    va_list args;
    va_start(args, fmt);
    va_list copy;
    va_copy(copy, args);
    int n = vsnprintf(nullptr, 0, fmt, copy);
    va_end(copy);
    if (n < 0) n = 0;
    out.buf.resize((u32)n + 1);
    vsnprintf(out.buf.data, (usize)n + 1, fmt, args);
    va_end(args);
    return out;
}

StrBuf str_copy(Str s) {
    StrBuf out;
    out.set(s);
    return out;
}

// ---------------------------------------------------------------------------------------------
// Arena

void* Arena::alloc(usize size, usize align) {
    if (align < 1) align = 1;
    if (head) {
        uintptr_t base = (uintptr_t)(head + 1);
        uintptr_t p = (base + head->used + (align - 1)) & ~(uintptr_t)(align - 1);
        usize start = (usize)(p - base);
        if (start + size <= head->size) {
            head->used = start + size;
            return (void*)p;
        }
    }
    usize bsize = Max(block_size, size + align);
    Block* b = (Block*)mem_alloc(sizeof(Block) + bsize);
    b->next = head;
    b->size = bsize;
    b->used = 0;
    head = b;
    uintptr_t base = (uintptr_t)(b + 1);
    uintptr_t p = (base + (align - 1)) & ~(uintptr_t)(align - 1);
    b->used = (usize)(p - base) + size;
    return (void*)p;
}

void* Arena::alloc_zero(usize size, usize align) {
    void* p = alloc(size, align);
    memset(p, 0, size);
    return p;
}

Str Arena::copy_str(Str s) {
    char* p = (char*)alloc(s.len + 1, 1);
    if (s.len) memcpy(p, s.ptr, s.len);
    p[s.len] = '\0';
    return Str(p, s.len);
}

void Arena::reset() {
    if (!head) return;
    Block* b = head;
    while (b->next) {
        Block* next = b->next;
        mem_free(b);
        b = next;
    }
    head = b;
    head->used = 0;
}

void Arena::release() {
    Block* b = head;
    while (b) {
        Block* next = b->next;
        mem_free(b);
        b = next;
    }
    head = nullptr;
}
