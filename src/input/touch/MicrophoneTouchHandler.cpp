/*
 * The microphone's page in the touch menu: a switch, and a way back.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */

#include "../../audio/microphone.hpp"
#include "../../system/dispatcher.hpp"
#include "TouchHandler.hpp"

// As in 3ds/gfx/microphone_*.png
static const int switch_y = 144;
static const int back_y = 192;

void MicrophoneTouchHandler::_handle_touch_down(touchPosition touch) {
    _handle_touch_hold(touch);
}

void MicrophoneTouchHandler::_handle_touch_hold(touchPosition touch) {
    last_y = touch.py;
}

void MicrophoneTouchHandler::_handle_touch_up(touchPosition touch) {
    if (last_y >= back_y) {
        MessageDispatcher::get_instance()->post(
            std::make_shared<TouchStateChangedMsg>(N3dsTouchType::MENU_TOUCH));
    } else if (last_y >= switch_y) {
        microphone::set(!microphone::is_on());
    }
}
