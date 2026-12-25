// Opens the Wii U's pop-up keyboard, as games do when they ask for a name.
// Lets us check that it can be used from the 3DS.
#include <coreinit/cache.h>
#include <coreinit/filesystem.h>
#include <coreinit/screen.h>
#include <coreinit/thread.h>
#include <coreinit/time.h>
#include <malloc.h>
#include <nn/swkbd.h>
#include <stdio.h>
#include <vpad/input.h>
#include <whb/proc.h>

int main() {
    WHBProcInit();
    OSScreenInit();
    void *buffers[2];
    for (int i = 0; i < 2; i++) {
        auto screen = static_cast<OSScreenID>(i);
        buffers[i] = memalign(0x100, OSScreenGetBufferSizeEx(screen));
        OSScreenSetBufferEx(screen, buffers[i]);
        OSScreenEnableEx(screen, TRUE);
    }

    FSInit();
    static FSClient client;
    FSAddClient(&client, FS_ERROR_FLAG_NONE);
    nn::swkbd::CreateArg create;
    create.regionType = nn::swkbd::RegionType::USA;
    create.workMemory = memalign(0x100, nn::swkbd::GetWorkMemorySize(0));
    create.fsClient = &client;
    nn::swkbd::Create(create);
    nn::swkbd::AppearArg appear;
    appear.inputFormArg.maxTextLength = 8;
    nn::swkbd::AppearInputForm(appear);

    char name[64] = "";
    while (WHBProcIsRunning()) {
        VPADStatus pad = {};
        VPADReadError error;
        VPADRead(VPAD_CHAN_0, &pad, 1, &error);
        nn::swkbd::ControllerInfo controllers;
        controllers.vpad = &pad;
        nn::swkbd::Calc(controllers);
        if (nn::swkbd::IsDecideOkButton(nullptr)) {
            const char16_t *text = nn::swkbd::GetInputFormString();
            int n = 0;
            for (; text && text[n] && n < 63; n++)
                name[n] = static_cast<char>(text[n]);
            name[n] = 0;
            nn::swkbd::DisappearInputForm();
        }
        for (int i = 0; i < 2; i++) {
            auto screen = static_cast<OSScreenID>(i);
            char line[96];
            snprintf(line, sizeof line, "NAME: [%s]  touch %s", name,
                     pad.tpNormal.touched ? "ON" : "off");
            OSScreenClearBufferEx(screen, 0x00206000);
            OSScreenPutFontEx(screen, 4, 1, line);
            DCFlushRange(buffers[i], OSScreenGetBufferSizeEx(screen));
            OSScreenFlipBuffersEx(screen);
        }
        nn::swkbd::DrawTV();
        nn::swkbd::DrawDRC();
        OSSleepTicks(OSMillisecondsToTicks(16));
    }
    nn::swkbd::Destroy();
    OSScreenShutdown();
    WHBProcShutdown();
    return 0;
}
