// Share codes: short text that carries a track (later also cars) without a server.
//   code    = PREFIX "-" base64url(payload)            (no padding, alphabet A-Z a-z 0-9 - _)
//   payload = u8 format (1) | varint raw_size | u32 crc32(raw), little endian | lz(raw)
// The LZ coder is our own byte-oriented LZ77 (see sharecode.cpp for the token layout). Encoding is
// deterministic: the same bytes always give the same code.
#pragma once

#include "../base/array.h"
#include "../base/str.h"

u32 crc32(const void* data, usize n);  // IEEE 802.3 polynomial (0xEDB88320, reflected)

void lz_compress(const u8* data, usize n, Array<u8>* out);
// Fails (returns false) on any malformed input or when the output would not be exactly raw_size bytes.
bool lz_decompress(const u8* data, usize n, usize raw_size, Array<u8>* out);

void base64url_encode(const u8* data, usize n, StrBuf* out);
// Ignores spaces, tabs and line breaks; rejects any other character outside the alphabet.
bool base64url_decode(Str s, Array<u8>* out);

void share_encode(Str prefix, const u8* data, usize n, StrBuf* out);
// Accepts surrounding whitespace and line breaks inside the code; the prefix is compared without
// regard to case. Fails on a wrong prefix, bad characters, a wrong checksum or raw_size > max_raw.
bool share_decode(Str code, Str prefix, Array<u8>* out, usize max_raw = 1u << 20);

// Little-endian binary writing / reading with LEB128 varints and zigzag signed varints.
struct ByteWriter {
    Array<u8>* out;
    explicit ByteWriter(Array<u8>* o) : out(o) {}
    void u8_(u8 v);
    void u16_(u16 v);
    void u32_(u32 v);
    void varint(u32 v);
    void svarint(i32 v);          // zigzag
    void bytes(const void* p, usize n);
    void str(Str s);              // varint length + bytes
};

struct ByteReader {
    const u8* p;
    const u8* end;
    bool ok = true;               // becomes false on any read past the end or malformed varint
    ByteReader(const u8* data, usize n) : p(data), end(data + n) {}
    u8 u8_();
    u16 u16_();
    u32 u32_();
    u32 varint();
    i32 svarint();
    bool bytes(void* dst, usize n);
    bool str(StrBuf* out, u32 max_len);
    bool at_end() const { return p == end; }
};
