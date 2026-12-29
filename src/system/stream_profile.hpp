/*
 * The size of the stream, remembered separately for each address. A phone's
 * mobile data carries far less than the direct link.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <iostream>
#include <map>
#include <sstream>
#include <string>

namespace stream_profile {

struct Profile {
    int fps;
    int bitrate; // kbps
    int packet_size;

    bool operator==(const Profile &other) const {
        return fps == other.fps && bitrate == other.bitrate &&
               packet_size == other.packet_size;
    }
};

constexpr Profile NORMAL = {60, 3000, 1392};
// Tried on mobile data: NORMAL arrived over two seconds late. The packets also
// have to fit through Tailscale (1280 bytes) in one piece.
constexpr Profile PHONE = {30, 1000, 1024};

// The page that phone/relay.py answers itself, and what it says
constexpr char RELAY_QUESTION[] = "cemu-3ds-relay";
constexpr char RELAY_ANSWER[] = "played through a phone";

// The phone's hotspot can get another address each time, so all share one entry
inline std::string place(bool relayed, const std::string &address, int port) {
    return relayed ? "phone" : address + ":" + std::to_string(port);
}

using Profiles = std::map<std::string, Profile>;

// One line for each place: name, fps, bitrate, packet size
inline Profiles read(std::istream &file) {
    Profiles profiles;
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream words(line);
        std::string name;
        Profile p;
        if (words >> name >> p.fps >> p.bitrate >> p.packet_size && p.fps > 0 &&
            p.bitrate > 0 && p.packet_size > 0) {
            profiles[name] = p;
        }
    }
    return profiles;
}

inline void write(std::ostream &file, const Profiles &profiles) {
    for (const auto &[name, p] : profiles) {
        file << name << ' ' << p.fps << ' ' << p.bitrate << ' ' << p.packet_size
             << '\n';
    }
}

inline Profile find(const Profiles &profiles, const std::string &name,
                    bool relayed) {
    auto found = profiles.find(name);
    return found != profiles.end() ? found->second : relayed ? PHONE : NORMAL;
}

} // namespace stream_profile
