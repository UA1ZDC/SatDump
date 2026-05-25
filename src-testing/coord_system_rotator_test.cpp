#include "common/tracking/obj_tracker/coord_system_rotator.h"

#include <cmath>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <string>

namespace
{
    constexpr double DEG_TO_RAD_TEST = 3.141592653589793238462643383279502884 / 180.0;

    void requireNear(const std::string &name, double actual, double expected, double tolerance)
    {
        if (!std::isfinite(actual) || std::abs(actual - expected) > tolerance)
            throw std::runtime_error(name + " expected " + std::to_string(expected) + ", got " + std::to_string(actual));
    }

    void requireAngleNear(const std::string &name, double actual, double expected, double tolerance)
    {
        const double delta = std::atan2(std::sin(actual - expected), std::cos(actual - expected));
        if (!std::isfinite(actual) || std::abs(delta) > tolerance)
            throw std::runtime_error(name + " expected " + std::to_string(expected) + ", got " + std::to_string(actual));
    }

    void requireVectorNear(const std::string &name, const Vector3 &actual, const Vector3 &expected, double tolerance)
    {
        for (size_t i = 0; i < actual.size(); i++)
            requireNear(name + "[" + std::to_string(i) + "]", actual[i], expected[i], tolerance);
    }

    double dot(const Vector3 &a, const Vector3 &b)
    {
        return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
    }

    void testZeroTiltKeepsVectors()
    {
        Vector3 pos = {12.5, -3.25, 8.0};
        Vector3 vel = {-0.5, 7.25, 1.125};

        rotate_coordinate_system({0.0, 0.0, 0.0}, pos, vel);

        requireVectorNear("zero tilt pos", pos, {12.5, -3.25, 8.0}, 1e-12);
        requireVectorNear("zero tilt vel", vel, {-0.5, 7.25, 1.125}, 1e-12);
    }

    void testAzimuthOffsetRotatesAroundZenith()
    {
        Vector3 pos = {1.0, 2.0, 3.0};
        Vector3 vel = {-4.0, 5.0, -6.0};

        rotate_coordinate_system({90.0, 0.0, 0.0}, pos, vel);

        requireVectorNear("azimuth offset pos", pos, {2.0, -1.0, 3.0}, 1e-12);
        requireVectorNear("azimuth offset vel", vel, {5.0, 4.0, -6.0}, 1e-12);
    }

    void testRotationPreservesMetric()
    {
        Vector3 pos = {6.0, -2.0, 4.5};
        Vector3 vel = {-0.75, 1.25, 3.0};
        const double posMagnitude = computeVectorMagnitude(pos);
        const double velMagnitude = computeVectorMagnitude(vel);
        const double posVelDot = dot(pos, vel);

        rotate_coordinate_system({37.0, 11.0, 123.0}, pos, vel);

        requireNear("rotated pos magnitude", computeVectorMagnitude(pos), posMagnitude, 1e-12);
        requireNear("rotated vel magnitude", computeVectorMagnitude(vel), velMagnitude, 1e-12);
        requireNear("rotated dot product", dot(pos, vel), posVelDot, 1e-12);
    }

    void testZeroTiltMatchesLibpredictObservation()
    {
        predict_observer_t *observer = predict_create_observer(
            "Test",
            55.7558 * DEG_TO_RAD_TEST,
            37.6173 * DEG_TO_RAD_TEST,
            180.0);
        if (observer == nullptr)
            throw std::runtime_error("predict_create_observer failed");

        predict_position orbit = {};
        orbit.time = predict_to_julian_double(1717243200.25);
        orbit.position[0] = 6985.123;
        orbit.position[1] = -1200.456;
        orbit.position[2] = 1650.789;
        orbit.velocity[0] = -1.34;
        orbit.velocity[1] = 7.42;
        orbit.velocity[2] = 0.91;
        orbit.eclipsed = 0;

        predict_observation expected = {};
        predict_observation actual = {};
        predict_observe_orbit(observer, &orbit, &expected);
        predict_observe_orbit_corrected({0.0, 0.0, 0.0}, observer, &orbit, &actual);

        requireAngleNear("zero tilt azimuth", actual.azimuth, expected.azimuth, 1e-12);
        requireNear("zero tilt azimuth rate", actual.azimuth_rate, expected.azimuth_rate, 1e-12);
        requireNear("zero tilt elevation", actual.elevation, expected.elevation, 1e-12);
        requireNear("zero tilt elevation rate", actual.elevation_rate, expected.elevation_rate, 1e-12);
        requireNear("zero tilt range", actual.range, expected.range, 1e-12);
        requireNear("zero tilt range rate", actual.range_rate, expected.range_rate, 1e-12);
        if (actual.visible != expected.visible)
            throw std::runtime_error("zero tilt visibility differs from libpredict");

        predict_destroy_observer(observer);
    }

    void testTiltedObservationPreservesRange()
    {
        predict_observer_t *observer = predict_create_observer(
            "Test",
            45.0 * DEG_TO_RAD_TEST,
            -73.0 * DEG_TO_RAD_TEST,
            50.0);
        if (observer == nullptr)
            throw std::runtime_error("predict_create_observer failed");

        predict_position orbit = {};
        orbit.time = predict_to_julian_double(1717243400.5);
        orbit.position[0] = 4700.0;
        orbit.position[1] = 5200.0;
        orbit.position[2] = 2300.0;
        orbit.velocity[0] = -4.8;
        orbit.velocity[1] = 4.1;
        orbit.velocity[2] = 3.2;

        predict_observation baseline = {};
        predict_observation tilted = {};
        predict_observe_orbit(observer, &orbit, &baseline);
        predict_observe_orbit_corrected({15.0, 6.0, 210.0}, observer, &orbit, &tilted);

        requireNear("tilted range", tilted.range, baseline.range, 1e-12);
        requireNear("tilted range rate", tilted.range_rate, baseline.range_rate, 1e-12);
        if (!std::isfinite(tilted.azimuth) || !std::isfinite(tilted.elevation) ||
            !std::isfinite(tilted.azimuth_rate) || !std::isfinite(tilted.elevation_rate))
            throw std::runtime_error("tilted observation produced non-finite angular values");

        predict_destroy_observer(observer);
    }
}

int main()
{
    try
    {
        testZeroTiltKeepsVectors();
        testAzimuthOffsetRotatesAroundZenith();
        testRotationPreservesMetric();
        testZeroTiltMatchesLibpredictObservation();
        testTiltedObservationPreservesRange();
    }
    catch (const std::exception &e)
    {
        std::cerr << "coord_system_rotator_test failed: " << e.what() << "\n";
        return 1;
    }

    return 0;
}
