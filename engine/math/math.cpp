#include "math.h"

Quat quat_nlerp(Quat a, Quat b, f32 t) {
    f32 d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    f32 s = d < 0.0f ? -1.0f : 1.0f;
    Quat r(a.x + (b.x * s - a.x) * t, a.y + (b.y * s - a.y) * t, a.z + (b.z * s - a.z) * t,
           a.w + (b.w * s - a.w) * t);
    return quat_normalize(r);
}

Quat quat_slerp(Quat a, Quat b, f32 t) {
    f32 d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    if (d < 0.0f) {
        b = Quat(-b.x, -b.y, -b.z, -b.w);
        d = -d;
    }
    if (d > 0.9995f) return quat_nlerp(a, b, t);
    f32 theta = acosf(Clamp(d, -1.0f, 1.0f));
    f32 st = sinf(theta);
    f32 wa = sinf((1.0f - t) * theta) / st;
    f32 wb = sinf(t * theta) / st;
    return Quat(a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb);
}

Quat quat_from_basis(Vec3 xa, Vec3 ya, Vec3 za) {
    // Rotation matrix with columns xa, ya, za converted to a quaternion (largest-component method).
    f32 m00 = xa.x, m10 = xa.y, m20 = xa.z;
    f32 m01 = ya.x, m11 = ya.y, m21 = ya.z;
    f32 m02 = za.x, m12 = za.y, m22 = za.z;
    f32 tr = m00 + m11 + m22;
    Quat q;
    if (tr > 0.0f) {
        f32 s = sqrtf(tr + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (m21 - m12) / s;
        q.y = (m02 - m20) / s;
        q.z = (m10 - m01) / s;
    } else if (m00 > m11 && m00 > m22) {
        f32 s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q.w = (m21 - m12) / s;
        q.x = 0.25f * s;
        q.y = (m01 + m10) / s;
        q.z = (m02 + m20) / s;
    } else if (m11 > m22) {
        f32 s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q.w = (m02 - m20) / s;
        q.x = (m01 + m10) / s;
        q.y = 0.25f * s;
        q.z = (m12 + m21) / s;
    } else {
        f32 s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q.w = (m10 - m01) / s;
        q.x = (m02 + m20) / s;
        q.y = (m12 + m21) / s;
        q.z = 0.25f * s;
    }
    return quat_normalize(q);
}

Mat4 operator*(const Mat4& a, const Mat4& b) {
    Mat4 r;
    for (int c = 0; c < 4; c++) {
        for (int row = 0; row < 4; row++) {
            f32 s = 0.0f;
            for (int k = 0; k < 4; k++) s += a.m[k * 4 + row] * b.m[c * 4 + k];
            r.m[c * 4 + row] = s;
        }
    }
    return r;
}

Vec4 operator*(const Mat4& a, Vec4 v) {
    return {a.m[0] * v.x + a.m[4] * v.y + a.m[8] * v.z + a.m[12] * v.w,
            a.m[1] * v.x + a.m[5] * v.y + a.m[9] * v.z + a.m[13] * v.w,
            a.m[2] * v.x + a.m[6] * v.y + a.m[10] * v.z + a.m[14] * v.w,
            a.m[3] * v.x + a.m[7] * v.y + a.m[11] * v.z + a.m[15] * v.w};
}

Mat4 mat4_translate(Vec3 t) {
    Mat4 r = Mat4::identity();
    r.m[12] = t.x;
    r.m[13] = t.y;
    r.m[14] = t.z;
    return r;
}

Mat4 mat4_scale(Vec3 s) {
    Mat4 r = Mat4::identity();
    r.m[0] = s.x;
    r.m[5] = s.y;
    r.m[10] = s.z;
    return r;
}

Mat4 mat4_rotate_x(f32 a) {
    Mat4 r = Mat4::identity();
    f32 c = cosf(a), s = sinf(a);
    r.at(1, 1) = c;
    r.at(1, 2) = -s;
    r.at(2, 1) = s;
    r.at(2, 2) = c;
    return r;
}

Mat4 mat4_rotate_y(f32 a) {
    Mat4 r = Mat4::identity();
    f32 c = cosf(a), s = sinf(a);
    r.at(0, 0) = c;
    r.at(0, 2) = s;
    r.at(2, 0) = -s;
    r.at(2, 2) = c;
    return r;
}

Mat4 mat4_rotate_z(f32 a) {
    Mat4 r = Mat4::identity();
    f32 c = cosf(a), s = sinf(a);
    r.at(0, 0) = c;
    r.at(0, 1) = -s;
    r.at(1, 0) = s;
    r.at(1, 1) = c;
    return r;
}

Mat4 mat4_from_quat(Quat q) {
    Vec3 x = quat_rotate(q, Vec3(1, 0, 0));
    Vec3 y = quat_rotate(q, Vec3(0, 1, 0));
    Vec3 z = quat_rotate(q, Vec3(0, 0, 1));
    Mat4 r = Mat4::identity();
    r.m[0] = x.x; r.m[1] = x.y; r.m[2] = x.z;
    r.m[4] = y.x; r.m[5] = y.y; r.m[6] = y.z;
    r.m[8] = z.x; r.m[9] = z.y; r.m[10] = z.z;
    return r;
}

Mat4 mat4_trs(Vec3 t, Quat q, Vec3 s) {
    Mat4 r = mat4_from_quat(q);
    for (int i = 0; i < 3; i++) {
        r.m[0 + i] *= s.x;
        r.m[4 + i] *= s.y;
        r.m[8 + i] *= s.z;
    }
    r.m[12] = t.x;
    r.m[13] = t.y;
    r.m[14] = t.z;
    return r;
}

Mat4 mat4_transpose(const Mat4& a) {
    Mat4 r;
    for (int row = 0; row < 4; row++)
        for (int c = 0; c < 4; c++) r.at(row, c) = a.at(c, row);
    return r;
}

bool mat4_inverse(const Mat4& a, Mat4* out) {
    // Gauss-Jordan elimination with partial pivoting on [A | I], done in double precision.
    f64 w[4][8];
    for (int row = 0; row < 4; row++) {
        for (int c = 0; c < 4; c++) {
            w[row][c] = a.at(row, c);
            w[row][c + 4] = row == c ? 1.0 : 0.0;
        }
    }
    for (int c = 0; c < 4; c++) {
        int pivot = c;
        for (int row = c + 1; row < 4; row++)
            if (fabs(w[row][c]) > fabs(w[pivot][c])) pivot = row;
        if (fabs(w[pivot][c]) < 1e-12) {
            *out = Mat4::identity();
            return false;
        }
        if (pivot != c)
            for (int k = 0; k < 8; k++) Swap(w[c][k], w[pivot][k]);
        f64 inv = 1.0 / w[c][c];
        for (int k = 0; k < 8; k++) w[c][k] *= inv;
        for (int row = 0; row < 4; row++) {
            if (row == c) continue;
            f64 f = w[row][c];
            if (f == 0.0) continue;
            for (int k = 0; k < 8; k++) w[row][k] -= f * w[c][k];
        }
    }
    for (int row = 0; row < 4; row++)
        for (int c = 0; c < 4; c++) out->at(row, c) = (f32)w[row][c + 4];
    return true;
}

Mat4 mat4_look_at(Vec3 eye, Vec3 target, Vec3 up) {
    Vec3 f = normalize(target - eye);
    Vec3 s = normalize(cross(f, up));
    Vec3 u = cross(s, f);
    Mat4 r = Mat4::identity();
    r.m[0] = s.x; r.m[4] = s.y; r.m[8] = s.z;  r.m[12] = -dot(s, eye);
    r.m[1] = u.x; r.m[5] = u.y; r.m[9] = u.z;  r.m[13] = -dot(u, eye);
    r.m[2] = -f.x; r.m[6] = -f.y; r.m[10] = -f.z; r.m[14] = dot(f, eye);
    return r;
}

Mat4 mat4_perspective(f32 fovy, f32 aspect, f32 zn, f32 zf) {
    f32 f = 1.0f / tanf(fovy * 0.5f);
    Mat4 r = {};
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = zf / (zn - zf);
    r.m[11] = -1.0f;
    r.m[14] = zn * zf / (zn - zf);
    return r;
}

Mat4 mat4_perspective_reversed_infinite(f32 fovy, f32 aspect, f32 zn) {
    f32 f = 1.0f / tanf(fovy * 0.5f);
    Mat4 r = {};
    r.m[0] = f / aspect;
    r.m[5] = f;
    r.m[10] = 0.0f;
    r.m[11] = -1.0f;
    r.m[14] = zn;
    return r;
}

Mat4 mat4_ortho(f32 l, f32 rr, f32 b, f32 t, f32 zn, f32 zf) {
    Mat4 r = Mat4::identity();
    r.m[0] = 2.0f / (rr - l);
    r.m[5] = 2.0f / (t - b);
    r.m[10] = 1.0f / (zn - zf);
    r.m[12] = -(rr + l) / (rr - l);
    r.m[13] = -(t + b) / (t - b);
    r.m[14] = zn / (zn - zf);
    return r;
}

Rect rect_intersect(Rect a, Rect b) {
    f32 x0 = Max(a.x, b.x), y0 = Max(a.y, b.y);
    f32 x1 = Min(a.right(), b.right()), y1 = Min(a.bottom(), b.bottom());
    return Rect(x0, y0, Max(0.0f, x1 - x0), Max(0.0f, y1 - y0));
}
