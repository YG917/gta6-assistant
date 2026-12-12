#include "aim_prediction.hpp"
#include <cassert>
#include <iostream>
#include <limits>

using gta6::Vec3;
void check(const Vec3& origin, const Vec3& target, const Vec3& velocity,
    float speed, double expected_time) {
    const auto prediction = gta6::predict_intercept(origin, target, velocity, speed, 5.0);
    assert(prediction.valid);
    assert(std::fabs(prediction.flight_seconds - expected_time) < 1e-6);
    const double t = prediction.flight_seconds;
    const double dx = prediction.point.x - origin.x, dy = prediction.point.y - origin.y,
        dz = prediction.point.z - origin.z;
    // Independently verify that bullet distance and target displacement meet
    // at the same time, including targets that cross or approach the shooter.
    assert(std::fabs(std::sqrt(dx*dx + dy*dy + dz*dz) - speed*t) < 1e-4);
    assert(std::fabs(prediction.point.x - (target.x + velocity.x*t)) < 1e-4);
    assert(std::fabs(prediction.point.y - (target.y + velocity.y*t)) < 1e-4);
}

int main() {
    check({}, {100,0,0}, {}, 100, 1.0);
    check({}, {100,0,0}, {10,0,0}, 100, 100.0/90.0);
    check({}, {100,0,0}, {-10,0,0}, 100, 100.0/110.0);
    check({}, {100,0,0}, {0,20,0}, 100, 100.0/std::sqrt(9600.0));
    check({500,-30,70}, {600,-30,70}, {-100,0,0}, 100, 0.5); // Equal-speed linear case.
    assert(!gta6::predict_intercept({}, {100,0,0}, {200,0,0}, 100).valid);
    assert(!gta6::predict_intercept({}, {100,0,0}, {0,200,0}, 100).valid);
    assert(!gta6::predict_intercept({}, {100,0,0}, {}, 0).valid);
    assert(!gta6::predict_intercept({}, {100,0,0}, {}, 100, 0.5).valid);
    assert(!gta6::predict_intercept({}, {}, {}, 100).valid);
    assert(!gta6::predict_intercept({}, {100,0,0},
        {std::numeric_limits<float>::quiet_NaN(),0,0}, 100).valid);
    std::cout << "Moving-target intercept, approaching/crossing motion and unsupported-input checks passed.\n";
}
