/*
 * Sends the console's microphone to the PC while a stream runs, as games listen
 * to the one in the Wii U GamePad. The stream itself has no room for that, so it
 * goes to host/mic_bridge.py on a port of its own.
 *
 * The microphone only records while its switch in the touch menu is on, and a
 * game on the PC really listens. The sound is not encrypted and the PC's answers
 * are not signed, so outside the direct link (see wifi_link::in_use) the switch
 * is off until somebody turns it on below a warning.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include "microphone_switch.hpp"

namespace microphone {

// Must match host/mic_bridge.py and host/hotspot.sh
constexpr int PORT = 48002;
// The same distance from Sunshine's port if that is not the usual one
constexpr int PORT_OFFSET = PORT - 47989;

void start(const char *pc, int sunshine_port, bool switched_on, bool direct);
void stop();

// The switch, which works at any time. While it is off, nothing is sent at all.
void set(bool switched_on);
bool is_on();

// What to show. MICROPHONE_CHANGED is posted whenever this changes.
Page current_page();

} // namespace microphone
