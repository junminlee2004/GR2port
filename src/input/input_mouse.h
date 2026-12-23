// SPDX-FileCopyrightText: Copyright 2024 shadPS4 Emulator Project
// SPDX-FileCopyrightText: Copyright 2026 GR2port
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "SDL3/SDL.h"
#include "common/types.h"

namespace Input {

enum MouseMode {
    Off = 0,
    Joystick,
    Gyro,
    Touchpad,
};

// TriggerButtonSwipe's directions.
enum ButtonSwipeDirection {
    BUTTON_SWIPE_UP = 0,
    BUTTON_SWIPE_DOWN = 1,
    BUTTON_SWIPE_LEFT = 2,
    BUTTON_SWIPE_RIGHT = 3,
};

bool ToggleMouseModeTo(MouseMode m);
void SetMouseMode(MouseMode m);
MouseMode GetMouseMode();
void SetMouseToJoystick(int joystick);
void SetMouseParams(float mouse_deadzone_offset, float mouse_speed, float mouse_speed_offset);
void SetMouseGyroRollMode(bool mode);
// While held, the mouse drives the gyro regardless of the mouse mode.
void SetMouseGyroHold(bool held);
// Global and per-axis (horizontal, vertical) mouse-to-joystick sensitivity multipliers.
void SetMouseSensitivity(float global, float horizontal, float vertical);
// The mouse's DPI scale, on every relative movement.
void SetMouseDpi(float scale);
// Touchscreen/mouse swipes played back as PS4 touchpad swipes; independent of the mouse mode.
void SetTouchpadSwipeSpeed(float speed);
void SetTouchpadSwipeThreshold(float threshold);
void EnableTouchpadSwipe(bool enable);
bool IsTouchpadSwipeEnabled();
void TouchpadSwipeOnFingerDown(GameController* controller, float abs_x, float abs_y);
void TouchpadSwipeOnFingerUp(GameController* controller, float abs_x, float abs_y);
// Milliseconds from a button swipe's press at the centre to its move, 200 by default.
void SetTouchpadSwipeButtonDelay(int delay_ms);
// A timed swipe: the touch pad pressed at the centre, moved to the direction's endpoint after the
// delay and released 100 ms later. Ignored while a swipe is in flight.
void TriggerButtonSwipe(GameController* controller, int direction);

void EmulateJoystick(GameController* controller, u32 interval);
void EmulateGyro(GameController* controller, u32 interval);

void ApplyMouseInputBlockers();

// GR2port, main thread: a mouse event's movement in counts, for the cameras: MousePolling's
// interval is too long to turn one smoothly.
void OnMouseMotion(float dx, float dy);

// Polls the mouse for changes
Uint32 MousePolling(void* param, Uint32 id, Uint32 interval);

} // namespace Input
