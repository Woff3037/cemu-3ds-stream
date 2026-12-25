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

#pragma once

#include "motion.hpp"
#include "touch/N3dsTouchscreenInput.hpp"
#include <stdbool.h>

class N3dsInput {
  public:
    N3dsInput(int image_width, int image_height, bool swap_face_buttons,
              bool swap_triggers_and_shoulders, bool use_triggers_for_mouse_in,
              bool motion_controls_in);
    ~N3dsInput();
    // Call once the stream is running. Anything sent earlier gets lost.
    void start();
    void n3dsinput_handle_event();
    void set_touch_mode(N3dsTouchType type);

  private:
    void _add_gamepad();
    void _remove_gamepad();
    int _n3ds_to_li_buttons(u32 key_n3ds);
    bool _gamepad_state_changed();
    void _start_sensors();
    void _stop_sensors();
    void _send_motion();

  private:
    GAMEPAD_STATE gamepad_state, previous_state;
    std::unique_ptr<N3dsTouchscreenInput> touch_handler = nullptr;

    bool motion_controls = false;
    bool wiiu_mode = false;
    int gamepad_mask = 1;
    bool accel_running = false;
    bool gyro_running = false;
    float gyro_coeff = 0;
    GyroDriftFilter drift_filter;
    u64 last_motion_tick = 0;
    bool use_triggers_for_mouse = false;
    bool menu_active = false;

    uint32_t CUSTOM_KEY_A;
    uint32_t CUSTOM_KEY_B;
    uint32_t CUSTOM_KEY_X;
    uint32_t CUSTOM_KEY_Y;
    uint32_t CUSTOM_KEY_L;
    uint32_t CUSTOM_KEY_R;
    uint32_t CUSTOM_KEY_ZL;
    uint32_t CUSTOM_KEY_ZR;
};
