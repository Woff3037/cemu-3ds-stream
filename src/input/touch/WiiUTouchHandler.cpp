/*
 * This file is part of Moonlight Embedded.
 *
 * Copyright (C) 2015-2017 Iwan Timmer
 *
 * Moonlight is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * Moonlight is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Moonlight; if not, see <http://www.gnu.org/licenses/>.
 */
#include "../../wiiu_layout.hpp"
#include "TouchHandler.hpp"
#include <Limelight.h>

// Both the normal gamepad and the one carrying touches are plugged in.
static const int GAMEPAD_MASK = 0b11;

static void send_touch(wiiu::Stick stick, bool down) {
    LiSendMultiControllerEvent(wiiu::TOUCH_PAD_NUMBER, GAMEPAD_MASK,
                               down ? A_FLAG : 0, 0, 0, stick.x, stick.y, 0, 0);
}

WiiUTouchHandler::~WiiUTouchHandler() { release(); }

void WiiUTouchHandler::_handle_touch_down(touchPosition touch) {
    if (!wiiu::on_gamepad(touch.py)) {
        return;
    }
    touching = true;
    last = wiiu::touch_to_stick(touch.px, touch.py);
    send_touch(last, true);
}

void WiiUTouchHandler::_handle_touch_up(touchPosition touch) { release(); }

void WiiUTouchHandler::_handle_touch_hold(touchPosition touch) {
    if (!touching) {
        return;
    }
    auto stick = wiiu::touch_to_stick(touch.px, touch.py);
    if (stick.x != last.x || stick.y != last.y) {
        last = stick;
        send_touch(last, true);
    }
}

void WiiUTouchHandler::release() {
    if (touching) {
        touching = false;
        send_touch(last, false);
    }
}
