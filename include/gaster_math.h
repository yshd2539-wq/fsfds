#pragma once
#include <cmath>
#include <algorithm>

struct Vec2 {
    float x, y;
    Vec2() : x(0), y(0) {}
    Vec2(float x, float y) : x(x), y(y) {}
    Vec2 operator+(const Vec2& o) const { return {x+o.x, y+o.y}; }
    Vec2 operator-(const Vec2& o) const { return {x-o.x, y-o.y}; }
    Vec2 operator*(float s) const { return {x*s, y*s}; }
    float length() const { return sqrtf(x*x + y*y); }
};

struct Vec3 {
    float x, y, z;
    Vec3() : x(0), y(0), z(0) {}
    Vec3(float x, float y, float z) : x(x), y(y), z(z) {}
    Vec3 operator+(const Vec3& o) const { return {x+o.x, y+o.y, z+o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x-o.x, y-o.y, z-o.z}; }
    Vec3 operator*(float s) const { return {x*s, y*s, z*s}; }
    float dot(const Vec3& o) const { return x*o.x + y*o.y + z*o.z; }
    float length() const { return sqrtf(x*x + y*y + z*z); }
    Vec3 normalized() const { float l = length(); return l > 1e-6f ? Vec3{x/l,y/l,z/l} : Vec3{}; }
    bool is_finite() const { return std::isfinite(x) && std::isfinite(y) && std::isfinite(z); }
    bool is_plausible(float max_coord = 100000.f) const {
        return is_finite() && fabsf(x)<max_coord && fabsf(y)<max_coord && fabsf(z)<max_coord;
    }
    float dist(const Vec3& o) const { return (*this - o).length(); }
    float len() const { return length(); } // alias used in entity_reader / esp / aim
};

struct Vec4 {
    float x, y, z, w;
};

struct Quat {
    float x, y, z, w;
    Quat() : x(0), y(0), z(0), w(1) {}
    Quat(float x, float y, float z, float w) : x(x), y(y), z(z), w(w) {}

    // Rotate a vector by this quaternion: q * v * q^-1
    Vec3 rotate(const Vec3& v) const {
        Vec3 u{x, y, z};
        float s = w;
        Vec3 uxv{u.y*v.z - u.z*v.y, u.z*v.x - u.x*v.z, u.x*v.y - u.y*v.x};
        Vec3 uuxv{u.y*uxv.z - u.z*uxv.y, u.z*uxv.x - u.x*uxv.z, u.x*uxv.y - u.y*uxv.x};
        return {v.x + 2.f*(s*uxv.x + uuxv.x),
                v.y + 2.f*(s*uxv.y + uuxv.y),
                v.z + 2.f*(s*uxv.z + uuxv.z)};
    }
};

// 4x4 column-major matrix (Unity convention)
struct Matrix4x4 {
    float m[4][4];

    // Full homogeneous transform. Keep w: it carries the sign of view depth,
    // which is the only reliable way to tell front from behind.
    Vec4 transform_point4(const Vec3& p) const {
        return {
            m[0][0]*p.x + m[1][0]*p.y + m[2][0]*p.z + m[3][0],
            m[0][1]*p.x + m[1][1]*p.y + m[2][1]*p.z + m[3][1],
            m[0][2]*p.x + m[1][2]*p.y + m[2][2]*p.z + m[3][2],
            m[0][3]*p.x + m[1][3]*p.y + m[2][3]*p.z + m[3][3]
        };
    }

    Vec3 transform_point(const Vec3& p) const {
        Vec4 c = transform_point4(p);
        if (fabsf(c.w) < 1e-7f) return {};
        return {c.x/c.w, c.y/c.w, c.z/c.w};
    }

    bool world_to_screen(const Vec3& world, int screen_w, int screen_h, Vec2& out) const {
        return world_to_screen(world, (float)screen_w, (float)screen_h, out);
    }

    // Test w, not the divided z. Behind the camera w goes negative, and dividing
    // a negative clip z by a negative w gives a POSITIVE ndc z — so a `z <= 0`
    // test passes points that are behind you and draws them mirrored on screen.
    bool world_to_screen(const Vec3& world, float screen_w, float screen_h, Vec2& out) const {
        Vec4 c = transform_point4(world);
        if (!(c.w > 1e-4f)) return false;   // behind, on the plane, or NaN
        float inv = 1.f / c.w;
        float ndc_x = c.x * inv;
        float ndc_y = c.y * inv;
        if (!std::isfinite(ndc_x) || !std::isfinite(ndc_y)) return false;
        out.x = (1.f + ndc_x) * screen_w * 0.5f;
        out.y = (1.f - ndc_y) * screen_h * 0.5f;
        return true;
    }
};

// Left-handed perspective: view space has +Z going away from the camera, which
// is what Unity's world space uses, so the view matrix below can stay a plain
// inverse rigid transform with no axis flip.
//
// w_clip = z_view, so w carries view depth and world_to_screen's w > 0 test is
// exactly "in front of the camera". The earlier version set m[2][3] = -1 (the
// OpenGL -Z-forward convention) while the view matrix fed it +Z-forward data,
// and the two disagreed.
//
// ndc z is never read — only x, y and w — so the depth row just has to be
// monotonic in z.
inline Matrix4x4 build_proj_matrix(float fov_y_deg, float aspect, float near_z, float far_z) {
    Matrix4x4 p{};
    if (aspect < 1e-4f || far_z <= near_z || near_z <= 0.f) return p;
    float t = std::tan(fov_y_deg * (3.14159265f / 180.f) * 0.5f);
    if (t < 1e-6f) return p;
    float f = 1.f / t;

    p.m[0][0] = f / aspect;
    p.m[1][1] = f;
    p.m[2][2] = far_z / (far_z - near_z);
    p.m[3][2] = -near_z * far_z / (far_z - near_z);
    p.m[2][3] = 1.f;   // w = z_view
    p.m[3][3] = 0.f;
    return p;
}

// View * Projection combined (column-major multiply: result = proj * view)
inline Matrix4x4 matrix_mul(const Matrix4x4& a, const Matrix4x4& b) {
    Matrix4x4 out{};
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 4; ++row)
            for (int k = 0; k < 4; ++k)
                out.m[col][row] += a.m[k][row] * b.m[col][k];
    return out;
}

// World -> view for a camera at `pos` whose world rotation is `rot`.
//
// The transform is R^T * (p - pos): the INVERSE of the camera's rotation. The
// previous version stored R itself, so the view rotated the world the same way
// the camera was facing instead of undoing it — a camera at identity culled
// everything in front of it, and at 45 degrees nothing projected at all.
//
// transform_point dots p against (m[0][i], m[1][i], m[2][i]), i.e. row i as
// indexed here, so row i must be column i of R.
inline Matrix4x4 view_matrix_from_quat(const Vec3& pos, const Quat& rot) {
    float x2 = rot.x*2, y2 = rot.y*2, z2 = rot.z*2;
    float xx = rot.x*x2, yy = rot.y*y2, zz = rot.z*z2;
    float xy = rot.x*y2, xz = rot.x*z2, yz = rot.y*z2;
    float wx = rot.w*x2, wy = rot.w*y2, wz = rot.w*z2;

    Matrix4x4 r{};
    // rows of R^T == columns of R
    r.m[0][0] = 1-(yy+zz); r.m[1][0] = xy+wz;     r.m[2][0] = xz-wy;
    r.m[0][1] = xy-wz;     r.m[1][1] = 1-(xx+zz); r.m[2][1] = yz+wx;
    r.m[0][2] = xz+wy;     r.m[1][2] = yz-wx;     r.m[2][2] = 1-(xx+yy);

    r.m[3][0] = -(r.m[0][0]*pos.x + r.m[1][0]*pos.y + r.m[2][0]*pos.z);
    r.m[3][1] = -(r.m[0][1]*pos.x + r.m[1][1]*pos.y + r.m[2][1]*pos.z);
    r.m[3][2] = -(r.m[0][2]*pos.x + r.m[1][2]*pos.y + r.m[2][2]*pos.z);
    r.m[3][3] = 1.f;
    return r;
}

// Some models store the camera orientation already inverted. Nothing in the
// dump says which, so this is the one-line escape hatch: flip it from the menu
// if the ESP ends up mirrored, instead of waiting on a rebuild.
inline Quat quat_conjugate(const Quat& q) { return { -q.x, -q.y, -q.z, q.w }; }

inline float lerp(float a, float b, float t) { return a + (b-a)*t; }
inline float clamp(float v, float lo, float hi) { return std::max(lo, std::min(hi, v)); }
inline float deg2rad(float d) { return d * (3.14159265f / 180.f); }
inline float rad2deg(float r) { return r * (180.f / 3.14159265f); }

inline float angle_between_vec2(const Vec2& a, const Vec2& b) {
    float dot = a.x*b.x + a.y*b.y;
    float la = a.length(), lb = b.length();
    if (la < 1e-6f || lb < 1e-6f) return 0.f;
    return acosf(clamp(dot/(la*lb), -1.f, 1.f));
}
