// Tests for the portable core: containers, strings, math, random numbers and JSON.
#include "../engine/base/arena.h"
#include "../engine/base/hashmap.h"
#include "../engine/io/json.h"
#include "../engine/math/math.h"
#include "../engine/math/random.h"
#include "test.h"

TEST(array_push_and_grow) {
    Array<int> a;
    for (int i = 0; i < 1000; i++) a.push(i);
    CHECK(a.count == 1000);
    CHECK(a[999] == 999);
    a.remove_ordered(0);
    CHECK(a[0] == 1 && a.count == 999);
    a.insert(0, 42);
    CHECK(a[0] == 42 && a[1] == 1);
    a.remove_swap(0);
    CHECK(a[0] == 999 && a.count == 999);
    Array<int> b = static_cast<Array<int>&&>(a);
    CHECK(a.count == 0 && b.count == 999);
}

TEST(array_push_self_reference) {
    Array<int> a;
    a.push(7);
    for (int i = 0; i < 100; i++) a.push(a[0]);  // the argument lives inside the array
    CHECK(a.count == 101 && a[100] == 7);
}

TEST(strbuf_basics) {
    StrBuf s("Hello");
    s.append(", world");
    CHECK(str_eq(s.str(), "Hello, world"));
    s.appendf(" %d", 42);
    CHECK(str_eq(s.str(), "Hello, world 42"));
    s.insert(5, "!!");
    CHECK(str_eq(s.str(), "Hello!!, world 42"));
    s.erase(5, 2);
    CHECK(str_eq(s.str(), "Hello, world 42"));
    s.append(s.str());  // appending itself
    CHECK(str_eq(s.str(), "Hello, world 42Hello, world 42"));
    s.truncate(5);
    CHECK(str_eq(s.str(), "Hello") && s.len() == 5);
    CHECK(str_find(Str("abcabc"), Str("ca")) == 2);
    CHECK(str_eq(str_trim("  x y \n"), "x y"));
}

TEST(utf8_roundtrip) {
    const u32 cps[] = {0x41, 0xE9, 0x151, 0x20AC, 0x1F3C1};
    StrBuf s;
    for (u32 cp : cps) s.append_codepoint(cp);
    usize i = 0;
    for (u32 cp : cps) CHECK(utf8_next(s.str(), &i) == cp);
    CHECK(i == s.len());
    CHECK(utf8_length(s.str()) == 5);
    CHECK(utf8_prev(s.str(), s.len()) == s.len() - 4);
    usize j = 0;
    CHECK(utf8_next(Str("\xC3", 1), &j) == 0xFFFD);  // truncated sequence
}

TEST(arena_alignment) {
    Arena a;
    a.block_size = 256;
    for (int i = 0; i < 200; i++) {
        void* p = a.alloc((usize)(i % 13) + 1, 16);
        CHECK(((uintptr_t)p & 15) == 0);
    }
    Str s = a.copy_str("abc");
    CHECK(str_eq(s, "abc") && s.ptr[3] == '\0');
}

TEST(hashmap_insert_remove) {
    HashMap64<int> m;
    for (u64 k = 0; k < 5000; k++) *m.insert(k * 7919) = (int)k;
    CHECK(m.count == 5000);
    for (u64 k = 0; k < 5000; k += 2) CHECK(m.remove(k * 7919));
    CHECK(m.count == 2500);
    for (u64 k = 0; k < 5000; k++) {
        int* v = m.find(k * 7919);
        if (k % 2) CHECK(v && *v == (int)k);
        else CHECK(v == nullptr);
    }
}

TEST(math_vectors) {
    Vec3 a(1, 0, 0), b(0, 1, 0);
    CHECK(cross(a, b) == Vec3(0, 0, 1));
    CHECK_NEAR(length(Vec3(3, 4, 12)), 13.0, 1e-5);
    CHECK_NEAR(wrap_angle(2.5f * PI), 0.5f * PI, 1e-5);
    CHECK_NEAR(fabs(wrap_angle(3.0f * PI)), PI, 1e-5);  // -PI and PI are the same angle
    CHECK_NEAR(wrap_angle(-0.5f), -0.5, 1e-6);
}

TEST(math_matrix_inverse) {
    Mat4 m = mat4_trs(Vec3(3, -2, 5), quat_axis_angle(Vec3(1, 2, 3), 0.7f), Vec3(2, 1.5f, 0.5f));
    Mat4 inv;
    CHECK(mat4_inverse(m, &inv));
    Mat4 id = m * inv;
    for (int r = 0; r < 4; r++)
        for (int c = 0; c < 4; c++) CHECK_NEAR(id.at(r, c), r == c ? 1.0 : 0.0, 1e-5);
    Mat4 singular = mat4_scale(Vec3(1, 0, 1));
    CHECK(!mat4_inverse(singular, &inv));
}

TEST(math_quaternions) {
    Quat q = quat_axis_angle(Vec3(0, 1, 0), PI * 0.5f);
    Vec3 v = quat_rotate(q, Vec3(1, 0, 0));
    CHECK_NEAR(v.x, 0, 1e-5);
    CHECK_NEAR(v.z, -1, 1e-5);
    Mat4 m = mat4_from_quat(q);
    Vec3 w = transform_dir(m, Vec3(1, 0, 0));
    CHECK_NEAR(w.z, -1, 1e-5);
    Quat back = quat_from_basis(transform_dir(m, Vec3(1, 0, 0)), transform_dir(m, Vec3(0, 1, 0)), transform_dir(m, Vec3(0, 0, 1)));
    CHECK_NEAR(fabs(back.x * q.x + back.y * q.y + back.z * q.z + back.w * q.w), 1.0, 1e-5);
}

TEST(math_projection_depth_range) {
    Mat4 p = mat4_perspective(1.0f, 1.5f, 0.1f, 1000.0f);
    Vec4 n = p * Vec4(0, 0, -0.1f, 1);
    Vec4 f = p * Vec4(0, 0, -1000.0f, 1);
    CHECK_NEAR(n.z / n.w, 0.0, 1e-5);
    CHECK_NEAR(f.z / f.w, 1.0, 1e-4);
    Mat4 r = mat4_perspective_reversed_infinite(1.0f, 1.5f, 0.1f);
    Vec4 rn = r * Vec4(0, 0, -0.1f, 1);
    CHECK_NEAR(rn.z / rn.w, 1.0, 1e-5);
    Mat4 v = mat4_look_at(Vec3(0, 0, 5), Vec3(0, 0, 0), Vec3(0, 1, 0));
    CHECK_NEAR(transform_point(v, Vec3(0, 0, 0)).z, -5.0, 1e-5);
}

TEST(random_is_deterministic) {
    Rng a(12345), b(12345), c(54321);
    bool all_same = true, any_diff = false;
    for (int i = 0; i < 100; i++) {
        u32 x = a.next_u32(), y = b.next_u32(), z = c.next_u32();
        if (x != y) all_same = false;
        if (x != z) any_diff = true;
    }
    CHECK(all_same && any_diff);
    Rng r(1);
    f64 sum = 0;
    for (int i = 0; i < 10000; i++) {
        f32 v = r.next_f32();
        CHECK(v >= 0.0f && v < 1.0f);
        sum += v;
        i32 k = r.range_i(-3, 3);
        CHECK(k >= -3 && k <= 3);
    }
    CHECK_NEAR(sum / 10000.0, 0.5, 0.02);
}

TEST(json_parse_values) {
    json::Doc doc;
    const char* text = "{\"name\": \"Sunday \\u00e9 Loop\", \"length\": 2345.5, \"laps\": 3, \"rain\": true,"
                       " \"points\": [1, -2.5e2, 3], \"meta\": {\"a\": null}, \"emoji\": \"\\ud83c\\udfc1\"}";
    CHECK(json::parse(&doc, text));
    const json::Value* r = doc.root;
    CHECK(str_eq(json::get_str(r, "name", ""), "Sunday \xC3\xA9 Loop"));
    CHECK_NEAR(json::get_num(r, "length", 0), 2345.5, 1e-9);
    CHECK(json::get_int(r, "laps", 0) == 3);
    CHECK(json::get_bool(r, "rain", false));
    const json::Value* pts = json::get_array(r, "points");
    CHECK(pts && pts->count == 3);
    CHECK_NEAR(json::at(pts, 1)->number, -250.0, 1e-9);
    CHECK(json::find(json::get_object(r, "meta"), "a")->is_null());
    CHECK(str_eq(json::get_str(r, "emoji", ""), "\xF0\x9F\x8F\x81"));
    CHECK(json::get_int(r, "missing", 9) == 9);
}

TEST(json_errors_have_positions) {
    json::Doc doc;
    CHECK(!json::parse(&doc, "{\"a\": [1, 2,, 3]}"));
    CHECK(str_find(doc.error.str(), Str("line 1")) >= 0);
    CHECK(!json::parse(&doc, "{\"a\": 1} x"));
    CHECK(!json::parse(&doc, "\"unterminated"));
    CHECK(!json::parse(&doc, "[01]"));
}

TEST(json_write_then_read) {
    StrBuf out;
    json::Writer w(&out);
    w.begin_object();
    w.field("title", "Quote \" and \\ and \n newline");
    w.field("pi", 3.14159265358979);
    w.field("third", 1.0 / 3.0);
    w.field("big", 1e20);
    w.field("int", 42);
    w.key("list");
    w.begin_array();
    for (int i = 0; i < 3; i++) w.number(i * 0.1);
    w.end_array();
    w.key("empty");
    w.begin_object();
    w.end_object();
    w.end_object();
    json::Doc doc;
    CHECK(json::parse(&doc, out.str()));
    CHECK(str_eq(json::get_str(doc.root, "title", ""), "Quote \" and \\ and \n newline"));
    CHECK(json::get_num(doc.root, "pi", 0) == 3.14159265358979);
    CHECK(json::get_num(doc.root, "third", 0) == 1.0 / 3.0);
    CHECK(json::get_num(doc.root, "big", 0) == 1e20);
    CHECK(json::get_int(doc.root, "int", 0) == 42);
    CHECK(json::at(json::get_array(doc.root, "list"), 1)->number == 0.1);
    CHECK(json::get_object(doc.root, "empty")->count == 0);
}

TEST(rect_cut_layout) {
    Rect r(0, 0, 100, 50);
    Rect top = cut_top(&r, 10);
    CHECK(top.h == 10 && r.y == 10 && r.h == 40);
    Rect right = cut_right(&r, 30);
    CHECK(right.x == 70 && r.w == 70);
    Rect big = cut_left(&r, 1000);  // clamps
    CHECK(big.w == 70 && r.w == 0);
}

#include "../engine/base/sha256.h"
#include "../engine/base/version.h"

static bool sha_is(Str text, const char* hex) {
    u8 d[32];
    char h[65];
    sha256(text.ptr, text.len, d);
    sha256_hex(d, h);
    return str_eq(h, hex);
}

TEST(sha256_known_answers) {
    CHECK(sha_is("", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK(sha_is("abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK(sha_is("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
                 "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"));
    // One million 'a', fed in uneven pieces.
    Sha256 h;
    char chunk[997];
    for (char& c : chunk) c = 'a';
    usize left = 1000000;
    while (left) {
        usize n = Min(left, sizeof(chunk));
        h.update(chunk, n);
        left -= n;
    }
    u8 d[32];
    char hex[65];
    h.finish(d);
    sha256_hex(d, hex);
    CHECK(str_eq(hex, "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
}

TEST(version_order) {
    Version a, b;
    CHECK(version_parse("0.0.2", &a) && version_parse("0.0.10", &b));
    CHECK(version_compare(a, b) < 0 && version_compare(b, a) > 0 && version_compare(a, a) == 0);
    CHECK(version_parse("1.0.0", &b) && version_compare(a, b) < 0);
    CHECK(!version_parse("1.0", &a) && !version_parse("1.0.0.0", &a) && !version_parse("1..0", &a) && !version_parse("v1.0.0", &a));
}
