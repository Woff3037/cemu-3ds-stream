/*
 * Where the two Wii U screens sit in the video, and how touches map onto the
 * GamePad. Must match host/labwc/rc.xml (which is drawn at twice this size).
 * No 3DS headers in here, so that tests/ can check it on a PC.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <algorithm>

namespace wiiu {
constexpr int STREAM_W = 400;
constexpr int STREAM_H = 480;

// Part of the video shown on the 320x240 touch screen, one to one.
constexpr int BOTTOM_X = 40;
constexpr int BOTTOM_Y = 240;
constexpr int BOTTOM_W = 320;
constexpr int BOTTOM_H = 240;

// GamePad picture on the touch screen.
constexpr int PAD_Y = 30;
constexpr int PAD_H = 180;

// Touches travel as the left stick of a second gamepad, with A held down.
// Unlike a mouse or touchpad, that can never move the PC's mouse pointer.
constexpr int TOUCH_PAD_NUMBER = 1;

inline bool matches(int width, int height) {
    return width == STREAM_W && height == STREAM_H;
}

inline bool on_gamepad(int py) { return py >= PAD_Y && py < PAD_Y + PAD_H; }

struct Stick {
    short x, y;
};

inline Stick touch_to_stick(int px, int py) {
    float x = std::clamp(px / float(BOTTOM_W - 1), 0.0f, 1.0f);
    float y = std::clamp((py - PAD_Y) / float(PAD_H - 1), 0.0f, 1.0f);
    // Sticks count upwards, the screen counts downwards.
    return {short((x * 2 - 1) * 32767), short((1 - y * 2) * 32767)};
}
} // namespace wiiu
