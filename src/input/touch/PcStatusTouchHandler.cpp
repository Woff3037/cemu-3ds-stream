/*
 * The page PC STATUS in the touch menu: how the PC is doing, and a few buttons.
 *
 * Distributed under the terms of the GNU GPL v3 or later, like the rest of
 * this project.
 */

#include "../../system/dispatcher.hpp"
#include "../../system/pc_status.hpp"
#include "TouchHandler.hpp"

PcStatusTouchHandler::PcStatusTouchHandler() { pc_status::show(true); }

PcStatusTouchHandler::~PcStatusTouchHandler() { pc_status::show(false); }

void PcStatusTouchHandler::_handle_touch_down(touchPosition touch) {
    last = touch;
}

void PcStatusTouchHandler::_handle_touch_hold(touchPosition touch) {
    last = touch;
}

void PcStatusTouchHandler::_handle_touch_up(touchPosition touch) {
    if (pc_status::tap(last.px, last.py)) {
        MessageDispatcher::get_instance()->post(
            std::make_shared<TouchStateChangedMsg>(N3dsTouchType::MENU_TOUCH));
    }
}
