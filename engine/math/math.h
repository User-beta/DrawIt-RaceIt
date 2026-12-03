// Vector, quaternion and matrix math.
// World space is right-handed with +Y up. Matrices are column-major and multiply column vectors
// (M * v). Projection matrices map depth to 0..1 (Direct3D / Metal / Vulkan convention).
#pragma once

#include "../base/base.h"

#include <math.h>

constexpr f32 PI = 3.14159265358979323846f;
constexpr f32 TAU = 6.28318530717958647692f;
constexpr f32 DEG_TO_RAD = PI / 180.0f;
constexpr f32 RAD_TO_DEG = 180.0f / PI;

inline f32 lerpf(f32 a, f32 b, f32 t) { return a + (b - a) * t; }
inline f32 saturate(f32 x) { return Clamp(x, 0.0f, 1.0f); }
inline f32 smoothstep(f32 e0, f32 e1, f32 x) {
    f32 t = saturate((x - e0) / (e1 - e0));
    return t * t * (3.0f - 2.0f * t);
}
inline f32 sign_of(f32 x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
inline f32 square(f32 x) { return x * x; }
inline f32 wrap_angle(f32 a) {
    a = fmodf(a + PI, TAU);
    if (a < 0.0f) a += TAU;
    return a - PI;
}
// Frame-rate independent smoothing: moves current toward target with the given rate (1/s).
inline f32 approach_exp(f32 current, f32 target, f32 rate, f32 dt) {
    return target + (current - target) * expf(-rate * dt);
}
inline f32 move_toward(f32 current, f32 target, f32 max_step) {
    if (current < target) return Min(current + max_step, target);
    return Max(current - max_step, target);
}

// ---------------------------------------------------------------------------------------------

struct Vec2 {
    f32 x = 0, y = 0;
    constexpr Vec2() = default;
    constexpr Vec2(f32 x_, f32 y_) : x(x_), y(y_) {}
};
inline Vec2 operator+(Vec2 a, Vec2 b) { return {a.x + b.x, a.y + b.y}; }
inline Vec2 operator-(Vec2 a, Vec2 b) { return {a.x - b.x, a.y - b.y}; }
inline Vec2 operator-(Vec2 a) { return {-a.x, -a.y}; }
inline Vec2 operator*(Vec2 a, f32 s) { return {a.x * s, a.y * s}; }
inline Vec2 operator*(f32 s, Vec2 a) { return {a.x * s, a.y * s}; }
inline Vec2 operator*(Vec2 a, Vec2 b) { return {a.x * b.x, a.y * b.y}; }
inline Vec2 operator/(Vec2 a, f32 s) { return {a.x / s, a.y / s}; }
inline Vec2& operator+=(Vec2& a, Vec2 b) { a.x += b.x; a.y += b.y; return a; }
inline Vec2& operator-=(Vec2& a, Vec2 b) { a.x -= b.x; a.y -= b.y; return a; }
inline Vec2& operator*=(Vec2& a, f32 s) { a.x *= s; a.y *= s; return a; }
inline bool operator==(Vec2 a, Vec2 b) { return a.x == b.x && a.y == b.y; }
inline f32 dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }
inline f32 cross(Vec2 a, Vec2 b) { return a.x * b.y - a.y * b.x; }
inline f32 length_sq(Vec2 a) { return dot(a, a); }
inline f32 length(Vec2 a) { return sqrtf(dot(a, a)); }
inline f32 distance(Vec2 a, Vec2 b) { return length(a - b); }
inline Vec2 normalize(Vec2 a) {
    f32 l = length(a);
    return l > 1e-12f ? a / l : Vec2(0, 0);
}
inline Vec2 perp(Vec2 a) { return {-a.y, a.x}; }  // rotated +90 degrees
inline Vec2 lerp(Vec2 a, Vec2 b, f32 t) { return a + (b - a) * t; }
inline Vec2 rotate(Vec2 a, f32 angle) {
    f32 c = cosf(angle), s = sinf(angle);
    return {a.x * c - a.y * s, a.x * s + a.y * c};
}

// ---------------------------------------------------------------------------------------------

struct Vec3 {
    f32 x = 0, y = 0, z = 0;
    constexpr Vec3() = default;
    constexpr Vec3(f32 x_, f32 y_, f32 z_) : x(x_), y(y_), z(z_) {}
    f32& operator[](int i) { return (&x)[i]; }
    f32 operator[](int i) const { return (&x)[i]; }
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator-(Vec3 a) { return {-a.x, -a.y, -a.z}; }
inline Vec3 operator*(Vec3 a, f32 s) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(f32 s, Vec3 a) { return {a.x * s, a.y * s, a.z * s}; }
inline Vec3 operator*(Vec3 a, Vec3 b) { return {a.x * b.x, a.y * b.y, a.z * b.z}; }
inline Vec3 operator/(Vec3 a, f32 s) { return {a.x / s, a.y / s, a.z / s}; }
inline Vec3& operator+=(Vec3& a, Vec3 b) { a.x += b.x; a.y += b.y; a.z += b.z; return a; }
inline Vec3& operator-=(Vec3& a, Vec3 b) { a.x -= b.x; a.y -= b.y; a.z -= b.z; return a; }
inline Vec3& operator*=(Vec3& a, f32 s) { a.x *= s; a.y *= s; a.z *= s; return a; }
inline bool operator==(Vec3 a, Vec3 b) { return a.x == b.x && a.y == b.y && a.z == b.z; }
inline f32 dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline f32 length_sq(Vec3 a) { return dot(a, a); }
inline f32 length(Vec3 a) { return sqrtf(dot(a, a)); }
inline f32 distance(Vec3 a, Vec3 b) { return length(a - b); }
inline Vec3 normalize(Vec3 a) {
    f32 l = length(a);
    return l > 1e-12f ? a / l : Vec3(0, 0, 0);
}
inline Vec3 lerp(Vec3 a, Vec3 b, f32 t) { return a + (b - a) * t; }
inline Vec3 vmin(Vec3 a, Vec3 b) { return {Min(a.x, b.x), Min(a.y, b.y), Min(a.z, b.z)}; }
inline Vec3 vmax(Vec3 a, Vec3 b) { return {Max(a.x, b.x), Max(a.y, b.y), Max(a.z, b.z)}; }

// ---------------------------------------------------------------------------------------------

struct Vec4 {
    f32 x = 0, y = 0, z = 0, w = 0;
    constexpr Vec4() = default;
    constexpr Vec4(f32 x_, f32 y_, f32 z_, f32 w_) : x(x_), y(y_), z(z_), w(w_) {}
    constexpr Vec4(Vec3 v, f32 w_) : x(v.x), y(v.y), z(v.z), w(w_) {}
    Vec3 xyz() const { return {x, y, z}; }
    f32& operator[](int i) { return (&x)[i]; }
    f32 operator[](int i) const { return (&x)[i]; }
};
inline Vec4 operator+(Vec4 a, Vec4 b) { return {a.x + b.x, a.y + b.y, a.z + b.z, a.w + b.w}; }
inline Vec4 operator-(Vec4 a, Vec4 b) { return {a.x - b.x, a.y - b.y, a.z - b.z, a.w - b.w}; }
inline Vec4 operator*(Vec4 a, f32 s) { return {a.x * s, a.y * s, a.z * s, a.w * s}; }
inline f32 dot(Vec4 a, Vec4 b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline Vec4 lerp(Vec4 a, Vec4 b, f32 t) { return a + (b - a) * t; }

// ---------------------------------------------------------------------------------------------

struct Quat {
    f32 x = 0, y = 0, z = 0, w = 1;
    constexpr Quat() = default;
    constexpr Quat(f32 x_, f32 y_, f32 z_, f32 w_) : x(x_), y(y_), z(z_), w(w_) {}
};
inline Quat operator*(Quat a, Quat b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}
inline Quat quat_conj(Quat q) { return {-q.x, -q.y, -q.z, q.w}; }
inline Quat quat_normalize(Quat q) {
    f32 l = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
    if (l < 1e-12f) return Quat();
    f32 s = 1.0f / l;
    return {q.x * s, q.y * s, q.z * s, q.w * s};
}
inline Quat quat_axis_angle(Vec3 axis, f32 angle) {
    Vec3 a = normalize(axis);
    f32 s = sinf(angle * 0.5f);
    return {a.x * s, a.y * s, a.z * s, cosf(angle * 0.5f)};
}
inline Vec3 quat_rotate(Quat q, Vec3 v) {
    Vec3 u(q.x, q.y, q.z);
    Vec3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
Quat quat_nlerp(Quat a, Quat b, f32 t);
Quat quat_slerp(Quat a, Quat b, f32 t);
// Rotation whose local axes are the given orthonormal right (x), up (y) and back (z) vectors.
Quat quat_from_basis(Vec3 x_axis, Vec3 y_axis, Vec3 z_axis);

// ---------------------------------------------------------------------------------------------

struct Mat4 {
    f32 m[16];  // m[col * 4 + row]

    f32& at(int row, int col) { return m[col * 4 + row]; }
    f32 at(int row, int col) const { return m[col * 4 + row]; }
    Vec4 col(int c) const { return {m[c * 4 + 0], m[c * 4 + 1], m[c * 4 + 2], m[c * 4 + 3]}; }
    static Mat4 identity() {
        Mat4 r = {};
        r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
        return r;
    }
};
Mat4 operator*(const Mat4& a, const Mat4& b);
Vec4 operator*(const Mat4& a, Vec4 v);
inline Vec3 transform_point(const Mat4& a, Vec3 p) { return (a * Vec4(p, 1.0f)).xyz(); }
inline Vec3 transform_dir(const Mat4& a, Vec3 d) { return (a * Vec4(d, 0.0f)).xyz(); }

Mat4 mat4_translate(Vec3 t);
Mat4 mat4_scale(Vec3 s);
Mat4 mat4_rotate_x(f32 angle);
Mat4 mat4_rotate_y(f32 angle);
Mat4 mat4_rotate_z(f32 angle);
Mat4 mat4_from_quat(Quat q);
Mat4 mat4_trs(Vec3 t, Quat r, Vec3 s);
Mat4 mat4_transpose(const Mat4& a);
// Returns false (and identity) when the matrix cannot be inverted.
bool mat4_inverse(const Mat4& a, Mat4* out);
Mat4 mat4_look_at(Vec3 eye, Vec3 target, Vec3 up);
Mat4 mat4_perspective(f32 fovy, f32 aspect, f32 znear, f32 zfar);
// Reversed depth (near = 1, far = 0) with an infinite far plane: best precision for big scenes.
Mat4 mat4_perspective_reversed_infinite(f32 fovy, f32 aspect, f32 znear);
Mat4 mat4_ortho(f32 left, f32 right, f32 bottom, f32 top, f32 znear, f32 zfar);

// ---------------------------------------------------------------------------------------------

struct Rect {
    f32 x = 0, y = 0, w = 0, h = 0;
    constexpr Rect() = default;
    constexpr Rect(f32 x_, f32 y_, f32 w_, f32 h_) : x(x_), y(y_), w(w_), h(h_) {}
    f32 right() const { return x + w; }
    f32 bottom() const { return y + h; }
    Vec2 center() const { return {x + w * 0.5f, y + h * 0.5f}; }
    bool contains(Vec2 p) const { return p.x >= x && p.y >= y && p.x < x + w && p.y < y + h; }
};
Rect rect_intersect(Rect a, Rect b);
inline Rect rect_inset(Rect r, f32 d) { return {r.x + d, r.y + d, Max(0.0f, r.w - 2 * d), Max(0.0f, r.h - 2 * d)}; }
inline Rect rect_inset(Rect r, f32 dx, f32 dy) {
    return {r.x + dx, r.y + dy, Max(0.0f, r.w - 2 * dx), Max(0.0f, r.h - 2 * dy)};
}
inline Rect rect_centered(Rect outer, f32 w, f32 h) {
    return {outer.x + (outer.w - w) * 0.5f, outer.y + (outer.h - h) * 0.5f, w, h};
}
// "Rect cut" layout helpers: take a slice off one side of r and return it.
inline Rect cut_top(Rect* r, f32 h) {
    h = Min(h, r->h);
    Rect out(r->x, r->y, r->w, h);
    r->y += h;
    r->h -= h;
    return out;
}
inline Rect cut_bottom(Rect* r, f32 h) {
    h = Min(h, r->h);
    r->h -= h;
    return Rect(r->x, r->y + r->h, r->w, h);
}
inline Rect cut_left(Rect* r, f32 w) {
    w = Min(w, r->w);
    Rect out(r->x, r->y, w, r->h);
    r->x += w;
    r->w -= w;
    return out;
}
inline Rect cut_right(Rect* r, f32 w) {
    w = Min(w, r->w);
    r->w -= w;
    return Rect(r->x + r->w, r->y, w, r->h);
}
