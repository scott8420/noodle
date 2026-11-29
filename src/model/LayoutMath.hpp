#pragma once
// LayoutMath -- the few Vec3 sums model::Layout needs. Private to src/model/
// (model/ stays dependency-free: no glm here; ARCHITECTURE keeps glm for GL).
#include "model/Types.hpp"

#include <cmath>

namespace noodle::model::lm {

inline Vec3 add(const Vec3& a, const Vec3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 sub(const Vec3& a, const Vec3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 mul(const Vec3& a, double k) { return {a.x * k, a.y * k, a.z * k}; }
inline double dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double len(const Vec3& a) { return std::sqrt(dot(a, a)); }
inline Vec3 unit(const Vec3& a, const Vec3& fallback = {1, 0, 0}) {
    const double l = len(a);
    return l > 1e-12 ? mul(a, 1.0 / l) : fallback;
}
// Rotate v about unit axis k by angle t (Rodrigues).
inline Vec3 rotate(const Vec3& v, const Vec3& k, double t) {
    const double c = std::cos(t), s = std::sin(t);
    return add(add(mul(v, c), mul(cross(k, v), s)), mul(k, dot(k, v) * (1 - c)));
}
// Any unit vector perpendicular to unit a.
inline Vec3 perp(const Vec3& a) {
    const Vec3 helper = std::fabs(a.x) < 0.9 ? Vec3{1, 0, 0} : Vec3{0, 1, 0};
    return unit(cross(a, helper));
}

inline constexpr double kPi = 3.14159265358979323846;

}  // namespace noodle::model::lm
