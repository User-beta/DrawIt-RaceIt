// Tests for share codes: CRC-32, the LZ coder, base64url and the byte reader / writer.
#include "../engine/io/sharecode.h"
#include "../engine/math/random.h"
#include "test.h"

namespace {

void fill_random(Rng* rng, Array<u8>* a, u32 n) {
    a->resize(n);
    for (u32 i = 0; i < n; i++) (*a)[i] = (u8)rng->next_u32();
}

bool same_bytes(const Array<u8>& a, const u8* b, usize n) {
    return a.count == n && (n == 0 || memcmp(a.data, b, n) == 0);
}

bool lz_round_trip(const u8* data, usize n) {
    Array<u8> packed, back;
    lz_compress(data, n, &packed);
    if (!lz_decompress(packed.data, packed.count, n, &back)) return false;
    return same_bytes(back, data, n);
}

// Text that looks a bit like a saved track: repeated keys with changing numbers.
void make_track_like(Array<u8>* a) {
    a->clear();
    StrBuf s;
    for (int i = 0; i < 300; i++) s.appendf("{\"x\":%d,\"y\":%d,\"w\":12},", (i * 37) % 500, (i * 91) % 300);
    a->push_many((const u8*)s.c_str(), (u32)s.len());
}

}  // namespace

TEST(crc32_known_values) {
    CHECK(crc32("123456789", 9) == 0xCBF43926u);
    CHECK(crc32("", 0) == 0);
    CHECK(crc32("a", 1) == 0xE8B7BE43u);
}

TEST(base64url_known_vectors) {
    const char* raw[] = {"", "f", "fo", "foo", "foob", "fooba", "foobar"};
    const char* enc[] = {"", "Zg", "Zm8", "Zm9v", "Zm9vYg", "Zm9vYmE", "Zm9vYmFy"};
    for (u32 i = 0; i < ARRAY_COUNT(raw); i++) {
        StrBuf s;
        base64url_encode((const u8*)raw[i], strlen(raw[i]), &s);
        CHECK(str_eq(s.str(), enc[i]));
        Array<u8> back;
        CHECK(base64url_decode(enc[i], &back));
        CHECK(same_bytes(back, (const u8*)raw[i], strlen(raw[i])));
    }
    // The two url-safe characters.
    const u8 hi[] = {0xFB, 0xFF, 0xBF};
    StrBuf s;
    base64url_encode(hi, 3, &s);
    CHECK(str_eq(s.str(), "-_-_"));
}

TEST(base64url_decode_rules) {
    Array<u8> out;
    CHECK(base64url_decode(" Zm9v\r\nYm\tFy \n", &out));
    CHECK(same_bytes(out, (const u8*)"foobar", 6));
    CHECK(!base64url_decode("Zm9vYg==", &out));  // padding is not allowed
    CHECK(!base64url_decode("Zm9+", &out));      // standard alphabet, not url-safe
    CHECK(!base64url_decode("Zm9/", &out));
    CHECK(!base64url_decode("Zm9vY", &out));     // 5 characters: impossible length
    CHECK(!base64url_decode("Zh", &out));        // unused bits must be zero
    CHECK(base64url_decode("   ", &out) && out.count == 0);
}

TEST(lz_small_inputs) {
    CHECK(lz_round_trip(nullptr, 0));
    Array<u8> packed;
    lz_compress(nullptr, 0, &packed);
    CHECK(packed.count == 0);
    const u8 one = 0x5A;
    CHECK(lz_round_trip(&one, 1));
    CHECK(lz_round_trip((const u8*)"abc", 3));
    CHECK(lz_round_trip((const u8*)"aaaa", 4));
}

TEST(lz_repetitive_data_compresses) {
    Array<u8> zeros;
    zeros.resize(50000);
    Array<u8> packed;
    lz_compress(zeros.data, zeros.count, &packed);
    CHECK(packed.count < 50000 / 40);
    CHECK(lz_round_trip(zeros.data, zeros.count));

    Array<u8> track;
    make_track_like(&track);
    lz_compress(track.data, track.count, &packed);
    CHECK(packed.count < track.count / 2);
    CHECK(lz_round_trip(track.data, track.count));

    // A pattern with a period just below and just above the longest match.
    Array<u8> pat;
    for (u32 i = 0; i < 20000; i++) pat.push((u8)(i % 129));
    CHECK(lz_round_trip(pat.data, pat.count));
}

TEST(lz_random_round_trip) {
    Rng rng(1234);
    const u32 sizes[] = {2, 3, 7, 128, 129, 130, 131, 1000, 65535, 65536, 70000, 100000};
    for (u32 n : sizes) {
        Array<u8> a;
        fill_random(&rng, &a, n);
        CHECK(lz_round_trip(a.data, a.count));
    }
    // Random data with long repeats far apart (beyond the 65535 byte window too).
    for (int round = 0; round < 20; round++) {
        u32 n = (u32)rng.range_i(1, 100000);
        Array<u8> a;
        fill_random(&rng, &a, n);
        for (int k = 0; k < 30; k++) {
            u32 len = (u32)rng.range_i(1, 400);
            if (len >= n) continue;
            u32 from = (u32)rng.range_i(0, (i32)(n - len));
            u32 to = (u32)rng.range_i(0, (i32)(n - len));
            memmove(a.data + to, a.data + from, len);
        }
        // Small alphabets give many short matches.
        if (round % 2) for (u32 i = 0; i < n; i++) a[i] &= 3;
        CHECK(lz_round_trip(a.data, a.count));
    }
}

TEST(lz_is_deterministic) {
    Array<u8> track, p1, p2;
    make_track_like(&track);
    lz_compress(track.data, track.count, &p1);
    lz_compress(track.data, track.count, &p2);
    CHECK(p1.count == p2.count && memcmp(p1.data, p2.data, p1.count) == 0);
}

TEST(lz_decompress_rejects_bad_streams) {
    Array<u8> out;
    const u8 lit[] = {0x02, 'a', 'b', 'c'};
    CHECK(lz_decompress(lit, 4, 3, &out) && same_bytes(out, (const u8*)"abc", 3));
    CHECK(!lz_decompress(lit, 4, 2, &out));  // too long for raw_size
    CHECK(!lz_decompress(lit, 4, 4, &out));  // too short for raw_size
    CHECK(!lz_decompress(lit, 3, 3, &out));  // truncated literal run
    const u8 far[] = {0x00, 'a', 0x80, 0x02, 0x00};
    CHECK(!lz_decompress(far, 5, 4, &out));  // offset beyond the output so far
    const u8 zero_off[] = {0x00, 'a', 0x80, 0x00, 0x00};
    CHECK(!lz_decompress(zero_off, 5, 4, &out));
    const u8 run[] = {0x00, 'a', 0x80, 0x01, 0x00};
    CHECK(lz_decompress(run, 5, 4, &out) && same_bytes(out, (const u8*)"aaaa", 4));
    CHECK(!lz_decompress(run, 4, 4, &out));  // match cut short
    CHECK(!lz_decompress(nullptr, 0, 1, &out));
    CHECK(lz_decompress(nullptr, 0, 0, &out) && out.count == 0);
    CHECK(!lz_decompress(lit, 4, (usize)1 << 40, &out));  // absurd size is refused up front
}

TEST(lz_decompress_survives_garbage) {
    Rng rng(99);
    Array<u8> junk, out;
    int accepted = 0;
    for (int i = 0; i < 2000; i++) {
        u32 n = (u32)rng.range_i(0, 300);
        fill_random(&rng, &junk, n);
        usize raw = (usize)rng.range_i(0, 2000);
        if (lz_decompress(junk.data, junk.count, raw, &out)) {
            CHECK(out.count == raw);
            accepted++;
        } else {
            CHECK(out.count == 0);
        }
    }
    CHECK(accepted < 2000);
}

TEST(share_round_trip) {
    Array<u8> track;
    make_track_like(&track);
    StrBuf code;
    share_encode("DRT1", track.data, track.count, &code);
    CHECK(str_starts_with(code.str(), "DRT1-"));
    CHECK(code.len() < track.count);

    Array<u8> back;
    CHECK(share_decode(code.str(), "DRT1", &back));
    CHECK(same_bytes(back, track.data, track.count));

    // Re-encoding gives the very same code.
    StrBuf again;
    share_encode("DRT1", back.data, back.count, &again);
    CHECK(str_eq(code.str(), again.str()));

    // Lower-case prefix, surrounding whitespace and line breaks inside are fine.
    StrBuf messy("  \n");
    messy.append("drt1");
    Str body = str_sub(code.str(), 4);
    for (usize i = 0; i < body.len; i++) {
        messy.append_char(body[i]);
        if (i % 60 == 59) messy.append("\r\n");
    }
    messy.append(" \t\n");
    CHECK(share_decode(messy.str(), "DRT1", &back));
    CHECK(same_bytes(back, track.data, track.count));

    // Empty data works too.
    share_encode("DRT1", nullptr, 0, &code);
    CHECK(share_decode(code.str(), "DRT1", &back) && back.count == 0);
}

TEST(share_rejects_bad_codes) {
    Rng rng(7);
    Array<u8> data;
    fill_random(&rng, &data, 500);
    for (u32 i = 0; i < 200; i++) data[i] = (u8)(i % 5);
    StrBuf code;
    share_encode("DRT1", data.data, data.count, &code);
    Array<u8> out;
    CHECK(share_decode(code.str(), "DRT1", &out));

    CHECK(!share_decode(code.str(), "DRT2", &out));
    CHECK(!share_decode(code.str(), "DRT", &out));
    CHECK(!share_decode(str_sub(code.str(), 4), "DRT1", &out));  // missing prefix
    CHECK(!share_decode(code.str(), "DRT1", &out, 499));         // larger than allowed
    CHECK(out.count == 0);

    // Truncated anywhere.
    for (usize cut = 0; cut < code.len(); cut += 7) {
        CHECK(!share_decode(str_sub(code.str(), 0, cut), "DRT1", &out));
    }
    // Every single changed character after the prefix is caught.
    int missed = 0;
    for (usize i = 5; i < code.len(); i++) {
        StrBuf bad(code.str());
        char c = bad.buf[(u32)i];
        bad.buf[(u32)i] = (c == 'A') ? 'B' : 'A';
        if (share_decode(bad.str(), "DRT1", &out)) missed++;
    }
    CHECK(missed == 0);
    CHECK(!share_decode("DRT1-Zm9v=", "DRT1", &out));
    CHECK(!share_decode("DRT1-", "DRT1", &out));
    CHECK(!share_decode("", "DRT1", &out));
}

TEST(byte_writer_reader_round_trip) {
    Array<u8> buf;
    ByteWriter w(&buf);
    w.u8_(0xAB);
    w.u16_(0xBEEF);
    w.u32_(0xDEADBEEFu);
    const u32 uv[] = {0, 1, 127, 128, 300, 16383, 16384, 0x0FFFFFFFu, 0xFFFFFFFFu};
    for (u32 v : uv) w.varint(v);
    const i32 sv[] = {0, -1, 1, -64, 64, -65, 1000000, -1000000, 2147483647, -2147483647 - 1};
    for (i32 v : sv) w.svarint(v);
    w.str("hello");
    w.str("");
    w.bytes("xyz", 3);
    CHECK(buf[1] == 0xEF && buf[2] == 0xBE);  // little endian

    ByteReader r(buf.data, buf.count);
    CHECK(r.u8_() == 0xAB);
    CHECK(r.u16_() == 0xBEEF);
    CHECK(r.u32_() == 0xDEADBEEFu);
    for (u32 v : uv) CHECK(r.varint() == v);
    for (i32 v : sv) CHECK(r.svarint() == v);
    StrBuf s;
    CHECK(r.str(&s, 100) && str_eq(s.str(), "hello"));
    CHECK(r.str(&s, 100) && s.len() == 0);
    char tail[3];
    CHECK(r.bytes(tail, 3) && memcmp(tail, "xyz", 3) == 0);
    CHECK(r.ok && r.at_end());

    // Reading past the end.
    CHECK(r.u8_() == 0 && !r.ok);
    ByteReader r2(buf.data, 3);
    CHECK(r2.u32_() == 0 && !r2.ok);
    CHECK(r2.u8_() == 0);  // stays failed
}

TEST(byte_reader_rejects_bad_varints_and_strings) {
    const u8 too_long[] = {0x80, 0x80, 0x80, 0x80, 0x80, 0x01};
    ByteReader r1(too_long, sizeof(too_long));
    CHECK(r1.varint() == 0 && !r1.ok);
    const u8 overflow[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x1F};
    ByteReader r2(overflow, sizeof(overflow));
    CHECK(r2.varint() == 0 && !r2.ok);
    const u8 max_ok[] = {0xFF, 0xFF, 0xFF, 0xFF, 0x0F};
    ByteReader r3(max_ok, sizeof(max_ok));
    CHECK(r3.varint() == 0xFFFFFFFFu && r3.ok);
    const u8 cut[] = {0x80, 0x80};
    ByteReader r4(cut, sizeof(cut));
    CHECK(r4.varint() == 0 && !r4.ok);

    Array<u8> buf;
    ByteWriter w(&buf);
    w.str("toolong");
    StrBuf s;
    ByteReader r5(buf.data, buf.count);
    CHECK(!r5.str(&s, 3) && !r5.ok);
    ByteReader r6(buf.data, buf.count - 1);  // string runs past the end
    CHECK(!r6.str(&s, 100) && !r6.ok);
    u8 dst[4] = {1, 2, 3, 4};
    ByteReader r7(buf.data, 2);
    CHECK(!r7.bytes(dst, 4) && !r7.ok && dst[0] == 0);
}
