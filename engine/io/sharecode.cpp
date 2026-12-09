// Share codes: CRC-32, our own LZ77 coder, base64url text and little-endian byte streams.
//
// LZ token layout (one control byte, then its data):
//   0xxxxxxx                    literal run: (x + 1) bytes follow, 1..128
//   1xxxxxxx  lo hi             match: length x + 3 (3..130), offset = lo | hi << 8 (1..65535)
//                               copies `length` bytes starting `offset` bytes back in the output;
//                               the source may overlap the bytes being written (runs).
// The stream has no header or end marker: the caller stores the raw size and the decoder must end
// exactly there. The encoder is greedy with a hash chain over 3-byte prefixes, so it is fully
// deterministic.
//
// Every function here replaces the contents of its output (it never appends).
#include "sharecode.h"

namespace {

// ---------------------------------------------------------------------------------------------
// CRC-32

struct Crc32Table {
    u32 v[256];
    constexpr Crc32Table() : v() {
        for (u32 i = 0; i < 256; i++) {
            u32 c = i;
            for (int k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320u ^ (c >> 1)) : (c >> 1);
            v[i] = c;
        }
    }
};

constexpr Crc32Table kCrcTable;

// ---------------------------------------------------------------------------------------------
// LZ constants

constexpr u32 kMinMatch = 3;
constexpr u32 kMaxMatch = 130;    // 7 bits + kMinMatch
constexpr u32 kMaxLiteral = 128;  // 7 bits + 1
constexpr u32 kMaxOffset = 65535;
constexpr u32 kHashBits = 15;
constexpr u32 kHashSize = 1u << kHashBits;
constexpr u32 kNoPos = 0xFFFFFFFFu;
constexpr u32 kMaxChain = 48;     // how many earlier positions we try per byte
// A match token is 3 bytes and makes at most kMaxMatch bytes, so no stream can grow more than this.
constexpr usize kMaxExpansion = 44;

u32 hash3(const u8* p) {
    u32 v = (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16);
    return (v * 2654435761u) >> (32 - kHashBits);
}

// Hash chains: head[h] is the latest position with hash h, prev[pos] the one before it.
struct Matcher {
    const u8* data;
    u32 n;
    Array<u32> head;
    Array<u32> prev;

    Matcher(const u8* d, u32 count) : data(d), n(count) {
        head.resize(kHashSize);
        for (u32 i = 0; i < kHashSize; i++) head[i] = kNoPos;
        prev.resize(count);
    }

    void insert(u32 pos) {
        if (pos + kMinMatch > n) return;
        u32 h = hash3(data + pos);
        prev[pos] = head[h];
        head[h] = pos;
    }

    // Longest earlier match for the bytes at pos. Returns its length (0 if none) and offset.
    u32 find(u32 pos, u32* offset) const {
        if (pos + kMinMatch > n) return 0;
        u32 limit = Min(kMaxMatch, n - pos);
        u32 best = 0;
        u32 cand = head[hash3(data + pos)];
        for (u32 tries = 0; cand != kNoPos && tries < kMaxChain; tries++) {
            if (pos - cand > kMaxOffset) break;  // chains only get older
            u32 len = 0;
            while (len < limit && data[cand + len] == data[pos + len]) len++;
            if (len > best) {
                best = len;
                *offset = pos - cand;
                if (len == limit) break;
            }
            cand = prev[cand];
        }
        return best >= kMinMatch ? best : 0;
    }
};

void emit_literals(const u8* src, u32 count, Array<u8>* out) {
    while (count > 0) {
        u32 run = Min(count, kMaxLiteral);
        out->push((u8)(run - 1));
        out->push_many(src, run);
        src += run;
        count -= run;
    }
}

void emit_match(u32 len, u32 offset, Array<u8>* out) {
    out->push((u8)(0x80 | (len - kMinMatch)));
    out->push((u8)(offset & 0xFF));
    out->push((u8)(offset >> 8));
}

// ---------------------------------------------------------------------------------------------
// base64url

const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";

// 0..63 for alphabet characters, -1 for whitespace we skip, -2 for anything else.
int b64_value(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '-') return 62;
    if (c == '_') return 63;
    if (c == ' ' || c == '\t' || c == '\r' || c == '\n') return -1;
    return -2;
}

constexpr u8 kShareFormat = 1;

}  // namespace

// ---------------------------------------------------------------------------------------------
// CRC-32

u32 crc32(const void* data, usize n) {
    const u8* p = (const u8*)data;
    u32 c = 0xFFFFFFFFu;
    for (usize i = 0; i < n; i++) c = kCrcTable.v[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return c ^ 0xFFFFFFFFu;
}

// ---------------------------------------------------------------------------------------------
// LZ77

void lz_compress(const u8* data, usize n, Array<u8>* out) {
    out->clear();
    if (n == 0) return;
    ASSERT(n < 0xFFFFFFF0u);
    u32 count = (u32)n;
    out->reserve(count / 2 + 16);
    Matcher m(data, count);
    u32 pos = 0;
    u32 lit_start = 0;
    while (pos < count) {
        u32 offset = 0;
        u32 len = m.find(pos, &offset);
        if (len == 0) {
            m.insert(pos);
            pos++;
            continue;
        }
        emit_literals(data + lit_start, pos - lit_start, out);
        emit_match(len, offset, out);
        for (u32 i = 0; i < len; i++) m.insert(pos + i);
        pos += len;
        lit_start = pos;
    }
    emit_literals(data + lit_start, count - lit_start, out);
}

bool lz_decompress(const u8* data, usize n, usize raw_size, Array<u8>* out) {
    out->clear();
    // Cheap sanity check before allocating: real streams cannot expand more than this.
    if (raw_size > n * kMaxExpansion || raw_size >= 0xFFFFFFF0u) return false;
    out->resize((u32)raw_size);
    u8* dst = out->data;
    usize o = 0;
    usize i = 0;
    while (i < n) {
        u8 ctrl = data[i++];
        if (ctrl < 0x80) {
            usize run = (usize)ctrl + 1;
            if (run > n - i || run > raw_size - o) break;
            memcpy(dst + o, data + i, run);
            i += run;
            o += run;
        } else {
            if (n - i < 2) break;
            usize len = (usize)(ctrl & 0x7F) + kMinMatch;
            usize offset = (usize)data[i] | ((usize)data[i + 1] << 8);
            i += 2;
            if (offset == 0 || offset > o || len > raw_size - o) break;
            const u8* src = dst + o - offset;
            for (usize k = 0; k < len; k++) dst[o + k] = src[k];  // byte by byte: may overlap
            o += len;
        }
    }
    if (i != n || o != raw_size) {
        out->clear();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// base64url

void base64url_encode(const u8* data, usize n, StrBuf* out) {
    out->clear();
    usize i = 0;
    for (; i + 3 <= n; i += 3) {
        u32 v = ((u32)data[i] << 16) | ((u32)data[i + 1] << 8) | data[i + 2];
        char c[4] = {kB64[v >> 18], kB64[(v >> 12) & 63], kB64[(v >> 6) & 63], kB64[v & 63]};
        out->append(Str(c, 4));
    }
    usize rest = n - i;
    if (rest == 1) {
        u32 v = (u32)data[i] << 16;
        char c[2] = {kB64[v >> 18], kB64[(v >> 12) & 63]};
        out->append(Str(c, 2));
    } else if (rest == 2) {
        u32 v = ((u32)data[i] << 16) | ((u32)data[i + 1] << 8);
        char c[3] = {kB64[v >> 18], kB64[(v >> 12) & 63], kB64[(v >> 6) & 63]};
        out->append(Str(c, 3));
    }
}

bool base64url_decode(Str s, Array<u8>* out) {
    out->clear();
    out->reserve((u32)Min<usize>(s.len / 4 * 3 + 3, 0x7FFFFFFFu));
    u32 acc = 0;   // collected bits
    u32 bits = 0;  // how many of them are valid
    usize chars = 0;
    for (usize i = 0; i < s.len; i++) {
        int v = b64_value(s.ptr[i]);
        if (v == -1) continue;
        if (v < 0) {
            out->clear();
            return false;
        }
        acc = (acc << 6) | (u32)v;
        bits += 6;
        chars++;
        if (bits >= 8) {
            bits -= 8;
            out->push((u8)(acc >> bits));
            acc &= (1u << bits) - 1;
        }
    }
    // One leftover character cannot hold a byte, and the unused low bits must be zero so that
    // every byte string has exactly one spelling.
    if (chars % 4 == 1 || acc != 0) {
        out->clear();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// Share codes

void share_encode(Str prefix, const u8* data, usize n, StrBuf* out) {
    ASSERT(n <= 0xFFFFFFFFu);
    Array<u8> payload;
    ByteWriter w(&payload);
    w.u8_(kShareFormat);
    w.varint((u32)n);
    w.u32_(crc32(data, n));
    Array<u8> packed;
    lz_compress(data, n, &packed);
    w.bytes(packed.data, packed.count);

    StrBuf text;
    base64url_encode(payload.data, payload.count, &text);
    out->clear();
    out->append(prefix);
    out->append_char('-');
    out->append(text.str());
}

bool share_decode(Str code, Str prefix, Array<u8>* out, usize max_raw) {
    out->clear();
    Str s = str_trim(code);
    if (s.len < prefix.len + 1) return false;
    if (!str_eq_nocase(str_sub(s, 0, prefix.len), prefix)) return false;
    if (s.ptr[prefix.len] != '-') return false;

    Array<u8> payload;
    if (!base64url_decode(str_sub(s, prefix.len + 1), &payload)) return false;
    ByteReader r(payload.data, payload.count);
    u8 format = r.u8_();
    u32 raw_size = r.varint();
    u32 crc = r.u32_();
    if (!r.ok || format != kShareFormat || raw_size > max_raw) return false;

    if (!lz_decompress(r.p, (usize)(r.end - r.p), raw_size, out)) return false;
    if (crc32(out->data, out->count) != crc) {
        out->clear();
        return false;
    }
    return true;
}

// ---------------------------------------------------------------------------------------------
// ByteWriter

void ByteWriter::u8_(u8 v) { out->push(v); }

void ByteWriter::u16_(u16 v) {
    u8 b[2] = {(u8)(v & 0xFF), (u8)(v >> 8)};
    out->push_many(b, 2);
}

void ByteWriter::u32_(u32 v) {
    u8 b[4] = {(u8)(v & 0xFF), (u8)((v >> 8) & 0xFF), (u8)((v >> 16) & 0xFF), (u8)(v >> 24)};
    out->push_many(b, 4);
}

void ByteWriter::varint(u32 v) {
    while (v >= 0x80) {
        out->push((u8)(v | 0x80));
        v >>= 7;
    }
    out->push((u8)v);
}

void ByteWriter::svarint(i32 v) { varint(((u32)v << 1) ^ (u32)(v >> 31)); }

void ByteWriter::bytes(const void* p, usize n) {
    ASSERT(n <= 0xFFFFFFFFu);
    out->push_many((const u8*)p, (u32)n);
}

void ByteWriter::str(Str s) {
    varint((u32)s.len);
    bytes(s.ptr, s.len);
}

// ---------------------------------------------------------------------------------------------
// ByteReader. Once ok is false every read returns zero / false.

u8 ByteReader::u8_() {
    if (!ok || p >= end) {
        ok = false;
        return 0;
    }
    return *p++;
}

u16 ByteReader::u16_() {
    if (!ok || end - p < 2) {
        ok = false;
        return 0;
    }
    u16 v = (u16)(p[0] | (p[1] << 8));
    p += 2;
    return v;
}

u32 ByteReader::u32_() {
    if (!ok || end - p < 4) {
        ok = false;
        return 0;
    }
    u32 v = (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
    p += 4;
    return v;
}

u32 ByteReader::varint() {
    u32 v = 0;
    for (u32 i = 0; i < 5; i++) {
        u8 b = u8_();
        if (!ok) return 0;
        // The fifth byte holds only the top 4 bits and must be the last one.
        if (i == 4 && b > 0x0F) {
            ok = false;
            return 0;
        }
        v |= (u32)(b & 0x7F) << (7 * i);
        if (!(b & 0x80)) return v;
    }
    return 0;  // not reached: the fifth byte either ends the varint or fails above
}

i32 ByteReader::svarint() {
    u32 u = varint();
    return (i32)((u >> 1) ^ (0u - (u & 1)));
}

bool ByteReader::bytes(void* dst, usize n) {
    if (!ok || (usize)(end - p) < n) {
        ok = false;
        if (n) memset(dst, 0, n);
        return false;
    }
    if (n) memcpy(dst, p, n);
    p += n;
    return true;
}

bool ByteReader::str(StrBuf* out, u32 max_len) {
    out->clear();
    u32 len = varint();
    if (!ok) return false;
    if (len > max_len || (usize)(end - p) < len) {
        ok = false;
        return false;
    }
    out->set(Str((const char*)p, len));
    p += len;
    return true;
}
