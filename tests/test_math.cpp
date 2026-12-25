#include "../src/input/motion.hpp"
#include "../src/wiiu_layout.hpp"
#include <cstdio>

static int failures = 0;
static void check(bool ok, const char *what) {
    printf("%s  %s\n", ok ? "PASS" : "FAIL", what);
    failures += !ok;
}
static bool near(float a, float b, float tolerance) {
    return std::fabs(a - b) <= tolerance;
}

int main() {
    // --- touch
    auto top_left = wiiu::touch_to_stick(0, wiiu::PAD_Y);
    auto bottom_right =
        wiiu::touch_to_stick(319, wiiu::PAD_Y + wiiu::PAD_H - 1);
    check(top_left.x == -32767 && top_left.y == 32767, "touch: top left");
    check(bottom_right.x == 32767 && bottom_right.y == -32767,
          "touch: bottom right");
    auto above = wiiu::touch_to_stick(160, 0);
    check(above.y == 32767, "touch: dragging off the picture stops at its edge");
    check(!wiiu::on_gamepad(29) && wiiu::on_gamepad(30) &&
              wiiu::on_gamepad(209) && !wiiu::on_gamepad(210),
          "touch: black bars do not count");

    // --- motion directions
    auto flat = accel_to_moonlight(0, -512, 0);
    check(near(flat.y, 9.80665f, 0.001f) && flat.x == 0 && flat.z == 0,
          "accel: lying flat is 1 g upwards");
    auto spin = gyro_to_moonlight(0, 144, 0, 14.375f);
    check(near(spin.y, 10.017f, 0.01f), "gyro: keeps fractions of a degree");

    // --- drift
    const float dt = 0.01f;
    const MotionVec gravity{0, 9.8f, 0};
    GyroDriftFilter filter;
    MotionVec out;
    for (int i = 0; i < 100; i++) {
        float noise = (i % 2) ? 0.2f : -0.2f;
        out = filter.update({-5 + noise, 2 + noise, 0}, gravity, dt);
    }
    check(filter.is_calibrated() && near(out.x, 0, 0.3f) &&
              near(out.y, 0, 0.3f),
          "drift: gone after a second at rest");
    out = filter.update({85, 2, 0}, gravity, dt);
    check(near(out.x, 90, 0.3f), "drift: a real turn comes through in full");

    GyroDriftFilter moving;
    for (int i = 0; i < 300; i++) {
        out = moving.update({40 * std::sin(i * 0.1f), 0, 0}, gravity, dt);
    }
    check(!moving.is_calibrated(), "drift: not learned while moving");

    GyroDriftFilter turning;
    for (int i = 0; i < 300; i++) {
        out = turning.update({0, 30, 0}, gravity, dt);
    }
    check(near(out.y, 30, 0.01f), "drift: a steady fast turn is not drift");

    printf("%s\n", failures ? "FAILED" : "all passed");
    return failures != 0;
}
