// Open-addressing hash map from 64-bit keys to plain values (linear probing, backward-shift delete).
#pragma once

#include "array.h"

template <class V> struct HashMap64 {
    struct Slot {
        u64 key;
        V value;
        bool used;
    };
    Array<Slot> slots;
    u32 count = 0;

    static u64 mix(u64 k) {
        k ^= k >> 33;
        k *= 0xff51afd7ed558ccdull;
        k ^= k >> 33;
        k *= 0xc4ceb9fe1a85ec53ull;
        k ^= k >> 33;
        return k;
    }

    void clear() {
        for (Slot& s : slots) s.used = false;
        count = 0;
    }

    V* find(u64 key) {
        if (!slots.count) return nullptr;
        u32 mask = slots.count - 1;
        u32 i = (u32)mix(key) & mask;
        for (;;) {
            Slot& s = slots[i];
            if (!s.used) return nullptr;
            if (s.key == key) return &s.value;
            i = (i + 1) & mask;
        }
    }

    // Returns the value for key, inserting a default-constructed one when missing.
    V* insert(u64 key, bool* was_new = nullptr) {
        if ((count + 1) * 4 > slots.count * 3) grow();
        u32 mask = slots.count - 1;
        u32 i = (u32)mix(key) & mask;
        for (;;) {
            Slot& s = slots[i];
            if (!s.used) {
                s.used = true;
                s.key = key;
                s.value = V();
                count++;
                if (was_new) *was_new = true;
                return &s.value;
            }
            if (s.key == key) {
                if (was_new) *was_new = false;
                return &s.value;
            }
            i = (i + 1) & mask;
        }
    }

    bool remove(u64 key) {
        if (!slots.count) return false;
        u32 mask = slots.count - 1;
        u32 i = (u32)mix(key) & mask;
        for (;;) {
            if (!slots[i].used) return false;
            if (slots[i].key == key) break;
            i = (i + 1) & mask;
        }
        // Backward-shift: move later entries of the same probe run into the gap.
        u32 gap = i;
        u32 j = i;
        for (;;) {
            j = (j + 1) & mask;
            if (!slots[j].used) break;
            u32 ideal = (u32)mix(slots[j].key) & mask;
            // Can slots[j] move to gap? Only when its ideal slot is not inside (gap, j].
            bool between = gap <= j ? (ideal > gap && ideal <= j) : (ideal > gap || ideal <= j);
            if (!between) {
                slots[gap] = slots[j];
                gap = j;
            }
        }
        slots[gap].used = false;
        count--;
        return true;
    }

    template <class F> void for_each(F f) {
        for (Slot& s : slots)
            if (s.used) f(s.key, s.value);
    }

  private:
    void grow() {
        u32 new_cap = slots.count ? slots.count * 2 : 64;
        Array<Slot> old = static_cast<Array<Slot>&&>(slots);
        slots.resize(new_cap);
        for (Slot& s : slots) s.used = false;
        count = 0;
        for (Slot& s : old)
            if (s.used) *insert(s.key) = s.value;
    }
};
