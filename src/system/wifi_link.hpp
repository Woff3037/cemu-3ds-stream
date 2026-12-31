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

// Both must match host/hotspot.sh. Each PC adds "-" and some characters of its
// own to the name. PCs that were set up before 3.4.0 do not.
constexpr char NETWORK[] = "Cemu3DS";
constexpr char PC_ADDRESS[] = "10.42.73.1";

constexpr int SAVED_CONNECTIONS = 3;
// How long to wait for the hotspot, as the 3DS may be faster than the PC. An
// attempt takes about four seconds, so this is about two minutes.
constexpr int ATTEMPTS = 30;
// After a break, the PC may be asleep. It looks for the 3DS every five minutes
// (host/wake.py), so this is more than six.
constexpr int PATIENT_ATTEMPTS = 100;
constexpr int PATIENT_SECONDS = 400;

enum class Result { CONNECTED, NOT_SAVED, NOT_FOUND, CANCELLED };
enum class Attempt { FINISHED, TIMED_OUT, CANCELLED };

inline bool is_pc(const std::string &network) {
    const std::string name = NETWORK;
    return network == name ||
           network.compare(0, name.size() + 1, name + "-") == 0;
}

// Wifi needs:
//   std::string current()          name of the network in use, or ""
//   std::string saved(int i)       name of saved connection i, or ""
//   void disconnect()              leaves the network in use
//   Attempt connect(unsigned mask) joins one of the allowed connections
//
// Without a network, any PC's hotspot is fine.
template <class Wifi>
Result join(Wifi &wifi, const std::string &network = "",
            int attempts = ATTEMPTS) {
    auto fits = [&](const std::string &name) {
        return network.empty() ? is_pc(name) : name == network;
    };
    if (fits(wifi.current())) {
        return Result::CONNECTED;
    }

    int slots[SAVED_CONNECTIONS];
    int count = 0;
    for (int slot = 0; slot < SAVED_CONNECTIONS; slot++) {
        if (fits(wifi.saved(slot))) {
            slots[count++] = slot;
        }
    }
    if (count == 0) {
        return Result::NOT_SAVED;
    }

    // Luma3DS counts the first saved connection as bit 0, libctru as bit 1.
    // Try both, and only trust the name of the network we end up on. With the
    // hotspots of several PCs, take turns.
    for (int i = 0; i < attempts; i++) {
        int slot = slots[i % count];
        int bit = i / count % 3 == 1 ? slot + 1 : slot;
        // The console stays on a network it is already using.
        if (!wifi.current().empty()) {
            wifi.disconnect();
        }
        if (wifi.connect(1u << bit) == Attempt::CANCELLED) {
            return Result::CANCELLED;
        }
        if (fits(wifi.current())) {
            return Result::CONNECTED;
        }
    }
    return Result::NOT_FOUND;
}

// Whether the console talks to the PC over the hotspot, where only somebody with
// its password can listen
template <class Wifi> bool in_use(Wifi &wifi, const std::string &address) {
    return address == PC_ADDRESS && is_pc(wifi.current());
}

// The same with the console's real Wi-Fi. B cancels. Close all sockets first.
Result join();
// The same for any saved network, after sleep mode. Waits longer for the PC's.
Result rejoin(const std::string &network);
std::string current();
// The name of the network can be out of date after sleep mode. This makes sure
// that join() connects again.
void leave();
bool in_use(const std::string &address);

} // namespace wifi_link
