#pragma once
// Attitude maths. World axes are NED (north, east, down); body axes are
// forward, right, down. Quaternions rotate body vectors into the world, which
// is also the convention of X-Plane's sim/flightmodel/position/q.
#include <algorithm>
#include <cmath>
#include <numbers>

namespace upset {

inline constexpr double kDeg = std::numbers::pi / 180.0;

struct Vec3 {
  double x = 0, y = 0, z = 0;
};
inline Vec3 operator+(Vec3 a, Vec3 b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec3 operator*(Vec3 a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double length(Vec3 a) { return std::hypot(a.x, a.y, a.z); }

struct Quat {
  double w = 1, x = 0, y = 0, z = 0;
};
inline Quat operator*(Quat a, Quat b) {
  return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
          a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
          a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
          a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
inline Quat conjugate(Quat q) { return {q.w, -q.x, -q.y, -q.z}; }
inline Quat normalized(Quat q) {
  const double n = std::sqrt(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
  return n > 0 ? Quat{q.w / n, q.x / n, q.y / n, q.z / n} : Quat{};
}
inline Vec3 rotate(Quat q, Vec3 v) {
  const Quat r = q * Quat{0, v.x, v.y, v.z} * conjugate(q);
  return {r.x, r.y, r.z};
}

// Rotation vector (axis * angle, radians) of a unit quaternion, shortest way.
inline Vec3 rotationVector(Quat q) {
  const Quat p = q.w < 0 ? Quat{-q.w, -q.x, -q.y, -q.z} : q;
  const double s = length({p.x, p.y, p.z});
  const double k = s < 1e-9 ? 2.0 : 2.0 * std::atan2(s, p.w) / s;
  return {p.x * k, p.y * k, p.z * k};
}

struct Euler {  // radians
  double bank = 0, pitch = 0, heading = 0;
};
inline Quat toQuat(Euler e) {
  const auto half = [](double a, Vec3 axis) {
    const double s = std::sin(a / 2);
    return Quat{std::cos(a / 2), axis.x * s, axis.y * s, axis.z * s};
  };
  return half(e.heading, {0, 0, 1}) * half(e.pitch, {0, 1, 0}) * half(e.bank, {1, 0, 0});
}
inline Euler toEuler(Quat q) {
  return {std::atan2(2 * (q.w * q.x + q.y * q.z), 1 - 2 * (q.x * q.x + q.y * q.y)),
          std::asin(std::clamp(2 * (q.w * q.y - q.z * q.x), -1.0, 1.0)),
          std::atan2(2 * (q.w * q.z + q.x * q.y), 1 - 2 * (q.y * q.y + q.z * q.z))};
}

}  // namespace upset
