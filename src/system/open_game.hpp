/*
 * Which of the PC's games is open, so that the app can warn before it closes one.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <string>
#include <vector>

// Returns the place of the open game in the list, or -1.
// running:   the id of the game that Sunshine started, or 0
// forgotten: whether a game is open that Sunshine does not know about, because it
//            had to restart. That is the one we played last.
inline int find_open_game(const std::vector<int> &ids,
                          const std::vector<std::string> &names, int running,
                          bool forgotten, const std::string &last_played) {
    for (size_t i = 0; i < ids.size(); i++) {
        if (running ? ids[i] == running
                    : forgotten && names[i] == last_played) {
            return i;
        }
    }
    return -1;
}
