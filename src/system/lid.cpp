/*
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#include "lid.hpp"

#include <3ds.h>

namespace {
bool available = false;
}

void lid::init() { available = R_SUCCEEDED(ptmuInit()); }

bool lid::is_closed() {
    u8 open = 1;
    return available && R_SUCCEEDED(PTMU_GetShellState(&open)) && open == 0;
}

void lid::sleep_until_open() {
    // This asks the system to sleep now if the lid is closed. aptMainLoop then
    // only returns after waking up.
    aptSetSleepAllowed(true);
    while (aptMainLoop() && is_closed()) {
        svcSleepThread(50LL * 1000 * 1000);
    }
    aptSetSleepAllowed(false);
}
