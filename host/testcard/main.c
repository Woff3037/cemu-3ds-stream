// Wii U test card: labels both screens and shows live GamePad input.
// Lets us check window layout, frame rate, delay and controls without a game.
#include <coreinit/cache.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#include <mic/mic.h>
#include <stdio.h>
#include <sndcore2/core.h>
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

    // The microphone, X switches it on and off. Cemu only runs it together with sound output.
    AXInit();
    enum { MIC_SAMPLES = 0x2800 };
    int16_t *sound = memalign(0x40, MIC_SAMPLES * sizeof(int16_t));
    MICWorkMemory mic_memory = {MIC_SAMPLES, sound};
    MICError mic_error = MIC_ERROR_OK;
    MICHandle mic = MICInit(MIC_INSTANCE_0, 0, &mic_memory, &mic_error);
    int mic_on = mic_error == MIC_ERROR_OK && MICOpen(mic) == MIC_ERROR_OK;
    int mic_level = 0, mic_peak = 0;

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
        if (mic_error == MIC_ERROR_OK && (v.trigger & VPAD_BUTTON_X)) {
            if (mic_on)
                MICClose(mic);
            else
                MICOpen(mic);
            mic_on = !mic_on;
        }
        MICStatus heard = {0};
        if (mic_on && MICGetStatus(mic, &heard) == MIC_ERROR_OK) {
            for (int i = 0; i < heard.availableData; i++) {
                int level = abs(sound[(heard.bufferPos + i) % MIC_SAMPLES]);
                if (level > mic_peak)
                    mic_peak = level;
            }
            MICSetDataConsumed(mic, heard.availableData);
        }
        frame++;
        count++;
        if (OSGetTime() - mark >= (OSTime)OSSecondsToTicks(1)) {
            fps = count;
            mic_level = mic_peak * 100 / 32768;
            mic_peak = 0;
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
        snprintf(line, sizeof line, "microphone %s %3d %%", mic_on ? "ON " : "off", mic_level);
        OSScreenPutFontEx(SCREEN_DRC, 2, 14, line);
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
