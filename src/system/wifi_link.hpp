/*
 * Joins the hotspot that host/hotspot.sh opens on the PC, so that the console
 * talks to the PC directly, like a Wii U GamePad.
 *
 * The decisions are in join(), without 3DS headers, so that tests/ can check
 * them on a PC. wifi_link.cpp has the part that controls the console.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <string>

namespace wifi_link {

// Both must match host/hotspot.sh
constexpr char NETWORK[] = "Cemu3DS";
constexpr char PC_ADDRESS[] = "10.42.73.1";

constexpr int SAVED_CONNECTIONS = 3;
// How long to wait for the hotspot, as the 3DS may be faster than the PC. An
// attempt takes about four seconds, so this is about two minutes.
constexpr int ATTEMPTS = 30;

enum class Result { CONNECTED, NOT_SAVED, NOT_FOUND, CANCELLED };
enum class Attempt { FINISHED, TIMED_OUT, CANCELLED };

// Wifi needs:
//   std::string current()          name of the network in use, or ""
//   std::string saved(int i)       name of saved connection i, or ""
//   void disconnect()              leaves the network in use
//   Attempt connect(unsigned mask) joins one of the allowed connections
template <class Wifi>
Result join(Wifi &wifi, const std::string &network = NETWORK) {
    if (wifi.current() == network) {
        return Result::CONNECTED;
    }

    int slot = 0;
    while (slot < SAVED_CONNECTIONS && wifi.saved(slot) != network) {
        slot++;
    }
    if (slot == SAVED_CONNECTIONS) {
        return Result::NOT_SAVED;
    }

    // Luma3DS counts the first saved connection as bit 0, libctru as bit 1.
    // Try both, and only trust the name of the network we end up on.
    for (int i = 0; i < ATTEMPTS; i++) {
        int bit = i % 3 == 1 ? slot + 1 : slot;
        // The console stays on a network it is already using.
        if (!wifi.current().empty()) {
            wifi.disconnect();
        }
        if (wifi.connect(1u << bit) == Attempt::CANCELLED) {
            return Result::CANCELLED;
        }
        if (wifi.current() == network) {
            return Result::CONNECTED;
        }
    }
    return Result::NOT_FOUND;
}

// Whether the console talks to the PC over the hotspot, where only somebody with
// its password can listen
template <class Wifi> bool in_use(Wifi &wifi, const std::string &address) {
    return address == PC_ADDRESS && wifi.current() == NETWORK;
}

// The same with the console's real Wi-Fi. B cancels. Close all sockets first.
Result join();
// The same for any saved network, after sleep mode
Result rejoin(const std::string &network);
std::string current();
// The name of the network can be out of date after sleep mode. This makes sure
// that join() connects again.
void leave();
bool in_use(const std::string &address);

} // namespace wifi_link
