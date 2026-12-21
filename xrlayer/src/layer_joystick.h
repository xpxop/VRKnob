// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// Joystick buttons for the MSFS role (project_plan.md §8 M4 S3b): a background thread reads every
// game controller through DirectInput (buffered, so short encoder pulses aren't missed) and reports
// each button change. Windows only; elsewhere joystick_start() does nothing (tests feed button
// events through the observe role's test export instead).
#pragma once

#include <string>

namespace vrknob::xrlayer {

/// A button change: the device's product name, the button (1-based), pressed or released.
using JoyButtonFn = void (*)(const std::string& device, int button, bool pressed);
/// A log line from the reader thread.
using JoyLogFn = void (*)(const std::string& line);

/// Starts the reader thread (once; a second call while it runs does nothing).
void joystick_start(JoyButtonFn on_button, JoyLogFn log);
/// Stops and joins the reader thread. Don't call it while holding a lock the callbacks take.
void joystick_stop();

} // namespace vrknob::xrlayer
