/*
 * The page PC STATUS in the touch menu. It asks the PC once a second how it is
 * doing (host/remote.py), but only while the page is open. The buttons send
 * orders, signed with the key that this 3DS was paired with.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <cstdint>

namespace pc_status {

// Must match host/cemu3ds.sh and host/hotspot.sh
constexpr int PORT = 48003;
// The same distance from Sunshine's port if that is not the usual one
constexpr int PORT_OFFSET = PORT - 47989;

void start(const char *pc, int sunshine_port);
void stop();

void show(bool visible);
// Returns true if the page should close
bool tap(int x, int y);
// PC_STATUS_CHANGED is posted whenever this changes. Only for one thread.
const uint8_t *picture();
// The last stream ended because of the button for that
bool pc_falls_asleep();

} // namespace pc_status
