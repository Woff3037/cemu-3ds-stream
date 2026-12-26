/*
 * Sends the console's microphone to the PC while a stream runs, as games listen
 * to the one in the Wii U GamePad. The stream itself has no room for that, so it
 * goes to host/mic_bridge.py on a port of its own.
 *
 * The microphone is only switched on while a game on the PC really listens. The
 * sound is not encrypted and the PC's answers are not signed, so only start this
 * on the direct link (see wifi_link::in_use).
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

namespace microphone {

// Must match host/mic_bridge.py and host/hotspot.sh
constexpr int PORT = 48002;
// The same distance from Sunshine's port if that is not the usual one
constexpr int PORT_OFFSET = PORT - 47989;

void start(const char *pc, int sunshine_port);
void stop();

} // namespace microphone
