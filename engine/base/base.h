// DrawIt-RaceIt - basic types, asserts and memory helpers shared by every module.
#pragma once

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <new>

typedef int8_t i8;
typedef int16_t i16;
typedef int32_t i32;
typedef int64_t i64;
typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef float f32;
typedef double f64;
typedef size_t usize;
typedef ptrdiff_t isize;

#define ARRAY_COUNT(a) ((u32)(sizeof(a) / sizeof((a)[0])))
#define UNUSED(x) ((void)(x))

#if defined(__GNUC__) || defined(__clang__)
#define PRINTF_FMT(fmt_index, args_index) __attribute__((format(printf, fmt_index, args_index)))
#else
#define PRINTF_FMT(fmt_index, args_index)
#endif

// Stops the program with a message. The platform layer installs a handler that shows it to the user.
[[noreturn]] void fatal_error(const char* fmt, ...) PRINTF_FMT(1, 2);
typedef void (*FatalHandler)(const char* message);
void set_fatal_handler(FatalHandler handler);

#define ASSERT(cond)                                                                  \
    do {                                                                              \
        if (!(cond)) fatal_error("Assertion failed: %s (%s:%d)", #cond, __FILE__, __LINE__); \
    } while (0)

#ifdef NDEBUG
#define DEBUG_ASSERT(cond) ((void)0)
#else
#define DEBUG_ASSERT(cond) ASSERT(cond)
#endif

template <class T> constexpr T Min(T a, T b) { return a < b ? a : b; }
template <class T> constexpr T Max(T a, T b) { return a > b ? a : b; }
template <class T> constexpr T Clamp(T v, T lo, T hi) { return v < lo ? lo : (v > hi ? hi : v); }
template <class T> inline void Swap(T& a, T& b) {
    T t = static_cast<T&&>(a);
    a = static_cast<T&&>(b);
    b = static_cast<T&&>(t);
}

// Heap memory. These never return null: running out of memory is a fatal error.
void* mem_alloc(usize size);
void* mem_alloc_zero(usize size);
void* mem_realloc(void* ptr, usize size);
void mem_free(void* ptr);

template <class T> T* mem_new_zero() { return new (mem_alloc_zero(sizeof(T))) T(); }
template <class T> void mem_delete(T* p) {
    if (!p) return;
    p->~T();
    mem_free(p);
}

// Runs a lambda when the scope ends: DEFER { cleanup(); };
template <class F> struct DeferGuard {
    F f;
    ~DeferGuard() { f(); }
};
struct DeferMaker {
    template <class F> DeferGuard<F> operator+(F f) { return DeferGuard<F>{f}; }
};
#define DEFER_CAT2(a, b) a##b
#define DEFER_CAT(a, b) DEFER_CAT2(a, b)
#define DEFER auto DEFER_CAT(defer_, __LINE__) = DeferMaker() + [&]()

// 64-bit FNV-1a hash.
u64 hash_bytes(const void* data, usize size, u64 seed = 0xcbf29ce484222325ull);
inline u64 hash_combine(u64 a, u64 b) { return (a ^ (b + 0x9e3779b97f4a7c15ull + (a << 6) + (a >> 2))); }
