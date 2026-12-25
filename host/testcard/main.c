// Wii U test card: labels both screens and shows live GamePad input.
// Lets us check window layout, frame rate, delay and controls without a game.
#include <coreinit/cache.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <vpad/input.h>
#include <whb/proc.h>

static void rect(OSScreenID s, int x0, int y0, int x1, int y1, uint32_t c) {
    for (int y = y0; y < y1; y++)
        for (int x = x0; x < x1; x++)
            OSScreenPutPixelEx(s, x, y, c);
}

static void border(OSScreenID s, int w, int h, int t, uint32_t c) {
    rect(s, 0, 0, w, t, c);
    rect(s, 0, h - t, w, h, c);
    rect(s, 0, 0, t, h, c);
    rect(s, w - t, 0, w, h, c);
}

int main(void) {
    WHBProcInit();
    OSScreenInit();
    uint32_t tv_size = OSScreenGetBufferSizeEx(SCREEN_TV);
    uint32_t drc_size = OSScreenGetBufferSizeEx(SCREEN_DRC);
    void *tv = memalign(0x100, tv_size), *drc = memalign(0x100, drc_size);
    OSScreenSetBufferEx(SCREEN_TV, tv);
    OSScreenSetBufferEx(SCREEN_DRC, drc);
    OSScreenEnableEx(SCREEN_TV, TRUE);
    OSScreenEnableEx(SCREEN_DRC, TRUE);

    VPADStatus v = {0};
    VPADTouchData touch = {0};
    // A touch that jumps further than a finger can move is a mistake in the touch path.
    unsigned touches = 0, jumps = 0;
    int was_touched = 0, last_x = 0, last_y = 0;
    unsigned frame = 0, fps = 0, count = 0;
    OSTime mark = OSGetTime();
    OSTime next = mark;
    const OSTime period = OSSecondsToTicks(1) / 60;
    char line[96];

    while (WHBProcIsRunning()) {
        // OSScreen does not wait for vsync, so pace to 60 fps ourselves.
        OSTime now = OSGetTime();
        next += period;
        if (next > now)
            OSSleepTicks(next - now);
        else
            next = now;

        VPADReadError err;
        VPADRead(VPAD_CHAN_0, &v, 1, &err);
        VPADGetTPCalibratedPoint(VPAD_CHAN_0, &touch, &v.tpNormal);
        if (touch.touched) {
            if (!was_touched)
                touches++;
            else if (abs(touch.x - last_x) + abs(touch.y - last_y) > 300)
                jumps++;
            last_x = touch.x;
            last_y = touch.y;
        }
        was_touched = touch.touched;
        frame++;
        count++;
        if (OSGetTime() - mark >= (OSTime)OSSecondsToTicks(1)) {
            fps = count;
            count = 0;
            mark = OSGetTime();
        }

        OSScreenClearBufferEx(SCREEN_TV, 0x00206000);
        OSScreenClearBufferEx(SCREEN_DRC, 0x60200000);
        border(SCREEN_TV, 1280, 720, 8, 0x00FFFF00);
        border(SCREEN_DRC, 854, 480, 6, 0xFFFF0000);
        int bar = (frame * 8) % 1200;
        rect(SCREEN_TV, 40 + bar, 640, 80 + bar, 680, 0xFFFFFF00);

        OSScreenPutFontEx(SCREEN_TV, 4, 3, "TV SCREEN - should be on TOP");
        snprintf(line, sizeof line, "frame %u   fps %u", frame, fps);
        OSScreenPutFontEx(SCREEN_TV, 4, 5, line);

        OSScreenPutFontEx(SCREEN_DRC, 2, 2, "GAMEPAD - should be on BOTTOM");
        snprintf(line, sizeof line, "buttons %08X  fps %u", (unsigned)v.hold, fps);
        OSScreenPutFontEx(SCREEN_DRC, 2, 4, line);
        snprintf(line, sizeof line, "L %+.2f %+.2f  R %+.2f %+.2f", v.leftStick.x,
                 v.leftStick.y, v.rightStick.x, v.rightStick.y);
        OSScreenPutFontEx(SCREEN_DRC, 2, 6, line);
        snprintf(line, sizeof line, "gyro %+.2f %+.2f %+.2f", v.gyro.x, v.gyro.y, v.gyro.z);
        OSScreenPutFontEx(SCREEN_DRC, 2, 8, line);
        snprintf(line, sizeof line, "touch %s %4d %4d", touch.touched ? "ON " : "off", touch.x, touch.y);
        OSScreenPutFontEx(SCREEN_DRC, 2, 10, line);
        snprintf(line, sizeof line, "touches %u  jumps %u  last %d %d", touches, jumps, last_x, last_y);
        OSScreenPutFontEx(SCREEN_DRC, 2, 12, line);
        if (touch.touched) {
            int x = touch.x * 854 / 1280, y = touch.y * 480 / 720;
            if (x > 12 && x < 842 && y > 12 && y < 468)
                rect(SCREEN_DRC, x - 10, y - 10, x + 10, y + 10, 0xFFFFFF00);
        }

        DCFlushRange(tv, tv_size);
        DCFlushRange(drc, drc_size);
        OSScreenFlipBuffersEx(SCREEN_TV);
        OSScreenFlipBuffersEx(SCREEN_DRC);
    }
    OSScreenShutdown();
    WHBProcShutdown();
    return 0;
}
