// Growable array. Elements are moved around with realloc, so T must not keep pointers to itself.
#pragma once

#include "base.h"

template <class T> struct Array {
    T* data = nullptr;
    u32 count = 0;
    u32 capacity = 0;

    Array() = default;
    Array(const Array&) = delete;
    Array& operator=(const Array&) = delete;
    Array(Array&& o) noexcept : data(o.data), count(o.count), capacity(o.capacity) {
        o.data = nullptr;
        o.count = o.capacity = 0;
    }
    Array& operator=(Array&& o) noexcept {
        if (this != &o) {
            release();
            data = o.data;
            count = o.count;
            capacity = o.capacity;
            o.data = nullptr;
            o.count = o.capacity = 0;
        }
        return *this;
    }
    ~Array() { release(); }

    void release() {
        clear();
        mem_free(data);
        data = nullptr;
        capacity = 0;
    }
    void clear() {
        if constexpr (!__is_trivially_destructible(T)) {
            for (u32 i = 0; i < count; i++) data[i].~T();
        }
        count = 0;
    }
    void reserve(u32 n) {
        if (n <= capacity) return;
        u32 c = capacity ? capacity : 8;
        while (c < n) c *= 2;
        data = (T*)mem_realloc(data, sizeof(T) * (usize)c);
        capacity = c;
    }
    void resize(u32 n) {
        reserve(n);
        for (u32 i = count; i < n; i++) new (&data[i]) T();
        if constexpr (!__is_trivially_destructible(T)) {
            for (u32 i = n; i < count; i++) data[i].~T();
        }
        count = n;
    }
    T& push(const T& v) {
        if (count == capacity) {
            T tmp(v);  // v may point into our own storage
            reserve(count + 1);
            new (&data[count]) T(static_cast<T&&>(tmp));
        } else {
            new (&data[count]) T(v);
        }
        return data[count++];
    }
    T& push_move(T&& v) {
        reserve(count + 1);
        new (&data[count]) T(static_cast<T&&>(v));
        return data[count++];
    }
    T& push() {
        reserve(count + 1);
        new (&data[count]) T();
        return data[count++];
    }
    void push_many(const T* items, u32 n) {
        static_assert(__is_trivially_copyable(T), "push_many needs a plain type");
        if (!n) return;
        reserve(count + n);
        memcpy(data + count, items, sizeof(T) * (usize)n);
        count += n;
    }
    void pop() {
        DEBUG_ASSERT(count > 0);
        count--;
        if constexpr (!__is_trivially_destructible(T)) data[count].~T();
    }
    void remove_swap(u32 i) {
        DEBUG_ASSERT(i < count);
        if (i != count - 1) Swap(data[i], data[count - 1]);
        pop();
    }
    void remove_ordered(u32 i) {
        static_assert(__is_trivially_copyable(T), "remove_ordered needs a plain type");
        DEBUG_ASSERT(i < count);
        memmove(data + i, data + i + 1, sizeof(T) * (usize)(count - i - 1));
        count--;
    }
    void insert(u32 i, const T& v) {
        static_assert(__is_trivially_copyable(T), "insert needs a plain type");
        DEBUG_ASSERT(i <= count);
        T tmp = v;
        reserve(count + 1);
        memmove(data + i + 1, data + i, sizeof(T) * (usize)(count - i));
        data[i] = tmp;
        count++;
    }
    void copy_from(const Array& o) {
        static_assert(__is_trivially_copyable(T), "copy_from needs a plain type");
        clear();
        push_many(o.data, o.count);
    }

    T& operator[](u32 i) {
        DEBUG_ASSERT(i < count);
        return data[i];
    }
    const T& operator[](u32 i) const {
        DEBUG_ASSERT(i < count);
        return data[i];
    }
    T& last() {
        DEBUG_ASSERT(count > 0);
        return data[count - 1];
    }
    bool empty() const { return count == 0; }
    T* begin() { return data; }
    T* end() { return data + count; }
    const T* begin() const { return data; }
    const T* end() const { return data + count; }
    usize bytes() const { return sizeof(T) * (usize)count; }
};
