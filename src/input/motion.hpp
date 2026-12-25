/*
 * Motion sensor math for the Wii U mode. No 3DS headers in here, so that
 * tests/ can check it on a PC.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <algorithm>
#include <cmath>

struct MotionVec {
    float x = 0, y = 0, z = 0;
};

// The 3DS sensors use: x = left, y = out of the touch screen, z = towards the
// hinge. Moonlight wants: x = right, y = out of the screen, z = towards the
// player. That is half a turn around y.

// raw_x, raw_yaw, raw_z are the three values in the order the console stores
// them. libctru names the second one "z" and the third one "y".
inline MotionVec gyro_to_moonlight(int raw_x, int raw_yaw, int raw_z,
                                   float raw_per_dps) {
    return {-raw_x / raw_per_dps, raw_yaw / raw_per_dps, -raw_z / raw_per_dps};
}

// At rest the 3DS reports where gravity pulls. Moonlight wants the opposite,
// the force holding the console up: +9.81 on y when it lies flat.
inline MotionVec accel_to_moonlight(int raw_x, int raw_y, int raw_z) {
    constexpr float raw_to_ms2 = 9.80665f / 512.0f;
    return {raw_x * raw_to_ms2, -raw_y * raw_to_ms2, raw_z * raw_to_ms2};
}

// Gyros report a small turn even when nothing moves. This learns that offset
// whenever the console is held still, and removes it.
class GyroDriftFilter {
  public:
    MotionVec update(MotionVec gyro, MotionVec accel, float seconds) {
        gyro_range.add(gyro);
        accel_range.add(accel);
        elapsed += seconds;
        if (elapsed >= WINDOW_SECONDS) {
            MotionVec mean = gyro_range.mean();
            if (gyro_range.widest() < STILL_DPS &&
                accel_range.widest() < STILL_MS2 && largest(mean) < MAX_DRIFT) {
                // Take the first reading as it is, then follow slowly.
                float blend = calibrated ? 0.25f : 1.0f;
                drift.x += (mean.x - drift.x) * blend;
                drift.y += (mean.y - drift.y) * blend;
                drift.z += (mean.z - drift.z) * blend;
                calibrated = true;
            }
            gyro_range = {};
            accel_range = {};
            elapsed = 0;
        }
        return {gyro.x - drift.x, gyro.y - drift.y, gyro.z - drift.z};
    }

    bool is_calibrated() const { return calibrated; }

  private:
    static constexpr float WINDOW_SECONDS = 0.5f;
    static constexpr float STILL_DPS = 1.5f;
    static constexpr float STILL_MS2 = 0.4f;
    static constexpr float MAX_DRIFT = 12.0f;

    static float largest(MotionVec v) {
        return std::max({std::fabs(v.x), std::fabs(v.y), std::fabs(v.z)});
    }

    struct Range {
        MotionVec lo, hi, sum;
        int count = 0;

        void add(MotionVec v) {
            if (count == 0) {
                lo = hi = v;
            }
            lo = {std::min(lo.x, v.x), std::min(lo.y, v.y),
                  std::min(lo.z, v.z)};
            hi = {std::max(hi.x, v.x), std::max(hi.y, v.y),
                  std::max(hi.z, v.z)};
            sum = {sum.x + v.x, sum.y + v.y, sum.z + v.z};
            count++;
        }
        float widest() const {
            return largest({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z});
        }
        MotionVec mean() const {
            return {sum.x / count, sum.y / count, sum.z / count};
        }
    };

    Range gyro_range, accel_range;
    MotionVec drift;
    float elapsed = 0;
    bool calibrated = false;
};
