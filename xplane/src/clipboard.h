// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Reading the OS clipboard for Ctrl+V in the text fields of the VRKnob windows (XPLM has no
// clipboard API). Windows only; elsewhere it returns nothing.

#include <string>

namespace vrknob::xp {

[[nodiscard]] bool clipboard_supported();
/// The first line of the clipboard text: printable ASCII only, trimmed; "" if none.
[[nodiscard]] std::string clipboard_line();

} // namespace vrknob::xp
