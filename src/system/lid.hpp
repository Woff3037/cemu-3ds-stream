/*
 * Closing the 3DS ends the stream, so that it can sleep. The PC then pauses the
 * game (see host/cemu3ds.sh).
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

#include <cstdint>

namespace lid {

// Decides when the lid counts as closed. Bumping it is not enough.
class Watch {
  public:
    static constexpr uint64_t CLOSED_FOR_MS = 500;

    bool update(bool closed_now, uint64_t now_ms) {
        if (!closed_now) {
            closing = false;
        } else if (!closing) {
            closing = true;
            since = now_ms;
        }
        return closing && now_ms - since >= CLOSED_FOR_MS;
    }

  private:
    bool closing = false;
    uint64_t since = 0;
};

void init();
bool is_closed();
// Returns when the lid is open again, or when the app has to close
void sleep_until_open();

} // namespace lid
