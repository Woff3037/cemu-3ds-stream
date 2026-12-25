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

#include "n3ds_input.hpp"
#include "../system/dispatcher.hpp"
#include "touch/TouchHandler.hpp"

#include <3ds.h>
#include <Limelight.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#define TOUCH_GAMEPAD_BUTTONS (SPECIAL_FLAG | LS_CLK_FLAG | RS_CLK_FLAG)
#define TOUCH_MOUSEPAD_BUTTONS (BUTTON_LEFT | BUTTON_RIGHT)
#define SUPPORTED_BUTTONS                                                      \
    (A_FLAG | B_FLAG | X_FLAG | Y_FLAG | RIGHT_FLAG | LEFT_FLAG | UP_FLAG |    \
     DOWN_FLAG | RB_FLAG | LB_FLAG | LS_CLK_FLAG | RS_CLK_FLAG | BACK_FLAG |   \
     PLAY_FLAG | SPECIAL_FLAG)
#define N3DS_ANALOG_MAX 150
#define N3DS_C_STICK_MAX 100
#define N3DS_ANALOG_POS_FACTOR 5

// The 3DS only has one controller; set it to P1. The Wii U mode adds a second
// one that carries nothing but touches (see WiiUTouchHandler).
#define CONTROLLER_NUMBER 0

// Slightly faster than the 100 or so samples per second the sensors deliver
static const float MOTION_INTERVAL_SECONDS = 0.008f;

N3dsInput::N3dsInput(int image_width, int image_height, bool swap_face_buttons,
                     bool swap_triggers_and_shoulders,
                     bool use_triggers_for_mouse_in,
                     bool motion_controls_in)
    : motion_controls(motion_controls_in),
      wiiu_mode(wiiu::matches(image_width, image_height)),
      gamepad_mask(wiiu_mode ? 0b11 : 0b01) {
    hidInit();
    HIDUSER_GetGyroscopeRawToDpsCoefficient(&gyro_coeff);
    if (motion_controls) {
        _start_sensors();
    }
    use_triggers_for_mouse = use_triggers_for_mouse_in;

    // Ternary setup is less efficient, but more readable.
    // We can afford the minor performance cost here.
    CUSTOM_KEY_A = swap_face_buttons ? KEY_B : KEY_A;
    CUSTOM_KEY_B = swap_face_buttons ? KEY_A : KEY_B;
    CUSTOM_KEY_X = swap_face_buttons ? KEY_Y : KEY_X;
    CUSTOM_KEY_Y = swap_face_buttons ? KEY_X : KEY_Y;

    CUSTOM_KEY_L = swap_triggers_and_shoulders ? KEY_ZL : KEY_L;
    CUSTOM_KEY_R = swap_triggers_and_shoulders ? KEY_ZR : KEY_R;
    CUSTOM_KEY_ZL = swap_triggers_and_shoulders ? KEY_L : KEY_ZL;
    CUSTOM_KEY_ZR = swap_triggers_and_shoulders ? KEY_R : KEY_ZR;

    aptSetHomeAllowed(false);
    touch_handler = std::make_unique<N3dsTouchscreenInput>(
        &gamepad_state, image_width, image_height);
}

N3dsInput::~N3dsInput() {
    _stop_sensors();
    _remove_gamepad();
    gamepad_state = GAMEPAD_STATE();
    previous_state = GAMEPAD_STATE();
    touch_handler = nullptr;
    aptSetHomeAllowed(true);
    printf("Input handler shutdown successfully\n");
}

// Position of the newest sample. It moves about 100 times a second while the
// sensor is running.
static u32 accel_index() { return hidSharedMem[70]; }
static u32 gyro_index() { return hidSharedMem[90]; }

void N3dsInput::_start_sensors() {
    // The console counts how often each sensor was switched on and off, and
    // only reads it while the count is above zero. That count outlives apps.
    // The regular Moonlight app switches the sensors off more often than on,
    // which leaves the count below zero until the console restarts. So switch
    // them on until samples really arrive. A single "off" at the end then
    // brings the count back to zero, which repairs it for other apps too.
    const int MAX_TRIES = 30;
    const int WAKE_UP_STEPS = 25; // of 10 ms
    int accel_tries = 0, gyro_tries = 0;

    printf("Starting motion sensors...\n");
    while ((!accel_running && accel_tries < MAX_TRIES) ||
           (!gyro_running && gyro_tries < MAX_TRIES)) {
        u32 accel_before = accel_index();
        u32 gyro_before = gyro_index();
        if (!accel_running) {
            HIDUSER_EnableAccelerometer();
            accel_tries++;
        }
        if (!gyro_running) {
            HIDUSER_EnableGyroscope();
            gyro_tries++;
        }
        for (int i = 0; i < WAKE_UP_STEPS && !(accel_running && gyro_running);
             i++) {
            svcSleepThread(10 * 1000 * 1000);
            accel_running |= accel_index() != accel_before;
            gyro_running |= gyro_index() != gyro_before;
        }
    }
    printf("Accelerometer %s (%d), gyro %s (%d)\n",
           accel_running ? "on" : "FAILED", accel_tries,
           gyro_running ? "on" : "FAILED", gyro_tries);

    // Undo everything for a sensor that never started
    for (int i = 0; !accel_running && i < accel_tries; i++) {
        HIDUSER_DisableAccelerometer();
    }
    for (int i = 0; !gyro_running && i < gyro_tries; i++) {
        HIDUSER_DisableGyroscope();
    }
}

void N3dsInput::_stop_sensors() {
    if (accel_running) {
        HIDUSER_DisableAccelerometer();
    }
    if (gyro_running) {
        HIDUSER_DisableGyroscope();
    }
    accel_running = gyro_running = false;
}

void N3dsInput::start() {
    _add_gamepad();
    set_touch_mode(wiiu_mode ? N3dsTouchType::WIIU_TOUCH
                             : N3dsTouchType::MENU_TOUCH);
}

void N3dsInput::_add_gamepad() {
    // Sunshine picks the virtual controller from this. Only the PlayStation one
    // passes motion on to games.
    unsigned short capabilities =
        motion_controls ? (LI_CCAP_ACCEL | LI_CCAP_GYRO) : 0;
    unsigned char type = motion_controls ? LI_CTYPE_PS : LI_CTYPE_NINTENDO;
    LiSendControllerArrivalEvent(CONTROLLER_NUMBER, gamepad_mask, type,
                                 SUPPORTED_BUTTONS, capabilities);
    if (wiiu_mode) {
        LiSendControllerArrivalEvent(wiiu::TOUCH_PAD_NUMBER, gamepad_mask,
                                     LI_CTYPE_XBOX, A_FLAG, 0);
    }
}

void N3dsInput::_remove_gamepad() {
    LiSendMultiControllerEvent(CONTROLLER_NUMBER, 0, 0, 0, 0, 0, 0, 0, 0);
}

static inline int n3ds_to_li_button(u32 key_in, u32 key_n3ds, int key_li) {
    return (key_in & key_n3ds) ? key_li : 0;
}

int N3dsInput::_n3ds_to_li_buttons(u32 key_n3ds) {
    int li_out = 0;
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_A, A_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_B, B_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_SELECT, BACK_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_START, PLAY_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_DRIGHT, RIGHT_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_DLEFT, LEFT_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_DUP, UP_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, KEY_DDOWN, DOWN_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_R, RB_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_L, LB_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_X, X_FLAG);
    li_out |= n3ds_to_li_button(key_n3ds, CUSTOM_KEY_Y, Y_FLAG);
    return li_out;
}

static inline uint8_t n3ds_to_li_trigger(u32 key_in, u32 key_n3ds) {
    return (key_in & key_n3ds) ? 255UL : 0UL;
}

static inline int scale_n3ds_axis(int axis_n3ds, int axis_max) {
    if (axis_n3ds > axis_max) {
        return SHRT_MAX;
    } else if (axis_n3ds < -axis_max) {
        return -SHRT_MAX;
    }
    return (axis_n3ds * SHRT_MAX) / axis_max;
}

static inline bool joystick_state_changed(short before, short after) {
    return (before / N3DS_ANALOG_POS_FACTOR) !=
           (after / N3DS_ANALOG_POS_FACTOR);
}

bool N3dsInput::_gamepad_state_changed() {
    return (previous_state.buttons != gamepad_state.buttons) ||
           (previous_state.leftTrigger != gamepad_state.leftTrigger) ||
           (previous_state.rightTrigger != gamepad_state.rightTrigger) ||
           joystick_state_changed(previous_state.leftStickX,
                                  gamepad_state.leftStickX) ||
           joystick_state_changed(previous_state.leftStickY,
                                  gamepad_state.leftStickY) ||
           joystick_state_changed(previous_state.rightStickX,
                                  gamepad_state.rightStickX) ||
           joystick_state_changed(previous_state.rightStickY,
                                  gamepad_state.rightStickY);
}

void N3dsInput::set_touch_mode(N3dsTouchType type) {
    MessageDispatcher::get_instance()->post(
        std::make_shared<TouchStateChangedMsg>(type));
}

void N3dsInput::_send_motion() {
    // Always send, even when nothing moved: motion packets may get lost, and
    // the next one then puts the PC right again.
    u64 now = svcGetSystemTick();
    float seconds = (now - last_motion_tick) / float(SYSCLOCK_ARM11);
    if (seconds < MOTION_INTERVAL_SECONDS) {
        return;
    }
    last_motion_tick = now;

    accelVector raw_accel;
    angularRate raw_gyro;
    hidAccelRead(&raw_accel);
    hidGyroRead(&raw_gyro);
    MotionVec accel =
        accel_to_moonlight(raw_accel.x, raw_accel.y, raw_accel.z);
    // The console stores x, yaw, z. libctru calls them x, z, y.
    MotionVec gyro =
        gyro_to_moonlight(raw_gyro.x, raw_gyro.z, raw_gyro.y, gyro_coeff);
    gyro = drift_filter.update(gyro, accel, std::min(seconds, 0.1f));

    if (accel_running) {
        LiSendControllerMotionEvent(CONTROLLER_NUMBER, LI_MOTION_TYPE_ACCEL,
                                    accel.x, accel.y, accel.z);
    }
    if (gyro_running) {
        LiSendControllerMotionEvent(CONTROLLER_NUMBER, LI_MOTION_TYPE_GYRO,
                                    gyro.x, gyro.y, gyro.z);
    }
}

void N3dsInput::n3dsinput_handle_event() {
    hidScanInput();
    u32 kDown = hidKeysDown();
    u32 kUp = hidKeysUp();
    previous_state = gamepad_state;

    touch_handler->n3dsinput_handle_touch(kDown, kUp);

    if (kDown & ~KEY_TOUCH) {
        gamepad_state.buttons |= _n3ds_to_li_buttons(kDown);
        gamepad_state.leftTrigger |= n3ds_to_li_trigger(kDown, CUSTOM_KEY_ZL);
        gamepad_state.rightTrigger |= n3ds_to_li_trigger(kDown, CUSTOM_KEY_ZR);
    }
    if (kUp & ~KEY_TOUCH) {
        gamepad_state.buttons &= ~_n3ds_to_li_buttons(kUp);
        gamepad_state.leftTrigger &= ~n3ds_to_li_trigger(kUp, CUSTOM_KEY_ZL);
        gamepad_state.rightTrigger &= ~n3ds_to_li_trigger(kUp, CUSTOM_KEY_ZR);
    }

    // Use the HOME button to open the menu
    if (aptCheckHomePressRejected()) {
        if (!menu_active) {
            set_touch_mode(N3dsTouchType::MENU_TOUCH);
            menu_active = true;
        }
        return;
    } else {
        menu_active = false;
    }

    circlePosition cpad_pos;
    hidCircleRead(&cpad_pos);
    gamepad_state.leftStickX = scale_n3ds_axis(cpad_pos.dx, N3DS_ANALOG_MAX);
    gamepad_state.leftStickY = scale_n3ds_axis(cpad_pos.dy, N3DS_ANALOG_MAX);

    circlePosition cstick_pos;
    hidCstickRead(&cstick_pos);
    gamepad_state.rightStickX =
        scale_n3ds_axis(cstick_pos.dx, N3DS_C_STICK_MAX);
    gamepad_state.rightStickY =
        scale_n3ds_axis(cstick_pos.dy, N3DS_C_STICK_MAX);

    if (_gamepad_state_changed()) {
        if (use_triggers_for_mouse) {
            if (previous_state.leftTrigger != gamepad_state.leftTrigger) {
                LiSendMouseButtonEvent(gamepad_state.leftTrigger
                                           ? BUTTON_ACTION_PRESS
                                           : BUTTON_ACTION_RELEASE,
                                       BUTTON_LEFT);
            }
            if (previous_state.rightTrigger != gamepad_state.rightTrigger) {
                LiSendMouseButtonEvent(gamepad_state.rightTrigger
                                           ? BUTTON_ACTION_PRESS
                                           : BUTTON_ACTION_RELEASE,
                                       BUTTON_RIGHT);
            }
            LiSendMultiControllerEvent(
                CONTROLLER_NUMBER, gamepad_mask, gamepad_state.buttons,
                0, 0, gamepad_state.leftStickX, gamepad_state.leftStickY,
                gamepad_state.rightStickX, gamepad_state.rightStickY);
        } else {
            LiSendMultiControllerEvent(
                CONTROLLER_NUMBER, gamepad_mask, gamepad_state.buttons,
                gamepad_state.leftTrigger, gamepad_state.rightTrigger,
                gamepad_state.leftStickX, gamepad_state.leftStickY,
                gamepad_state.rightStickX, gamepad_state.rightStickY);
        }
    }

    if (motion_controls) {
        _send_motion();
    }
}
