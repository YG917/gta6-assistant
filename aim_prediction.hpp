#pragma once
#include "gta6_mem.hpp"

namespace gta6 {

struct AimPrediction {
    Vec3 point{};
    double flight_seconds = 0.0;
    bool valid = false;
};

// Constant-world-velocity intercept for the verified ordinary bullet path.
// Both velocity and muzzle speed are native values per GAME second. That path
// constructs normalize(end-start)*speed and does not add shooter velocity.
// Do not use this for thrown/accelerating projectiles or invent a default speed.
inline AimPrediction predict_intercept(const Vec3& origin, const Vec3& target,
    const Vec3& velocity, float bullet_speed, double max_flight_seconds = 2.0) noexcept {
    AimPrediction out{};
    out.point = target;
    const auto finite = [](const Vec3& p) {
        return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
    };
    if (!finite(origin) || !finite(target) || !finite(velocity) ||
        !std::isfinite(bullet_speed) || bullet_speed <= 0.f ||
        !std::isfinite(max_flight_seconds) || max_flight_seconds <= 0.0) return out;
    const double rx = double(target.x) - origin.x, ry = double(target.y) - origin.y,
        rz = double(target.z) - origin.z;
    const double vx = velocity.x, vy = velocity.y, vz = velocity.z;
    const double speed_sq = double(bullet_speed) * bullet_speed;
    const double a = vx * vx + vy * vy + vz * vz - speed_sq;
    const double b = 2.0 * (rx * vx + ry * vy + rz * vz);
    const double c = rx * rx + ry * ry + rz * rz;
    if (c <= 1e-8) return out;
    double time = -1.0;
    if (std::fabs(a) <= 1e-10 * std::max(1.0, speed_sq)) {
        if (b < -1e-10) time = -c / b;
    } else {
        const double discriminant = b * b - 4.0 * a * c;
        if (!std::isfinite(discriminant) || discriminant < 0.0) return out;
        const double q = -0.5 * (b + std::copysign(std::sqrt(discriminant), b));
        const double first = q / a;
        const double second = q != 0.0 ? c / q : -1.0;
        if (first > 0.0 && std::isfinite(first)) time = first;
        if (second > 0.0 && std::isfinite(second) && (time <= 0.0 || second < time)) time = second;
    }
    if (!std::isfinite(time) || time <= 0.0 || time > max_flight_seconds) return out;
    const Vec3 point{static_cast<float>(target.x + vx * time),
        static_cast<float>(target.y + vy * time), static_cast<float>(target.z + vz * time)};
    if (!finite(point)) return out;
    out.point = point;
    out.flight_seconds = time;
    out.valid = true;
    return out;
}

} // namespace gta6
