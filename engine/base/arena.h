// Bump allocator: many small allocations, freed all at once.
#pragma once

#include "str.h"

struct Arena {
    struct Block {
        Block* next;
        usize size;
        usize used;
    };
    Block* head = nullptr;
    usize block_size = 64 * 1024;

    Arena() = default;
    Arena(const Arena&) = delete;
    Arena& operator=(const Arena&) = delete;
    ~Arena() { release(); }

    void* alloc(usize size, usize align = 8);
    void* alloc_zero(usize size, usize align = 8);
    template <class T> T* make() { return new (alloc(sizeof(T), alignof(T))) T(); }
    template <class T> T* make_array(u32 n) {
        T* p = (T*)alloc(sizeof(T) * (usize)n, alignof(T));
        for (u32 i = 0; i < n; i++) new (&p[i]) T();
        return p;
    }
    Str copy_str(Str s);  // null-terminated copy
    void reset();         // keeps the first block
    void release();
};
