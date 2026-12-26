/*
 * What the microphone's page in the touch menu shows. Without 3DS headers, so
 * that tests/ can check it on a PC.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */
#pragma once

namespace microphone {

enum class Page {
    OFF,        // over the direct link: one tap switches it on
    WARNING,    // off, and others in this network could listen if it was on
    ON,         // over the direct link
    ON_EXPOSED, // on, although others in this network could listen
    REFUSED,    // on, but the PC does not take it, so nothing is recorded
};

// direct: over the direct link, where only somebody with its password can listen
// answers: the PC answers us, which it only does while its own switch is on
constexpr Page page(bool on, bool direct, bool answers) {
    if (!on) {
        return direct ? Page::OFF : Page::WARNING;
    }
    if (!answers) {
        return Page::REFUSED;
    }
    return direct ? Page::ON : Page::ON_EXPOSED;
}

// On any other network it takes a tap below the warning, in every stream anew
constexpr bool starts_on(bool setting, bool direct) {
    return setting && direct;
}

} // namespace microphone
