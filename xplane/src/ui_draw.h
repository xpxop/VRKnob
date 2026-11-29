// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Draws UiItems (core/settings_ui.h) into an XPLM window: text with XPLMDrawString, buttons as
// translucent dark boxes (no OpenGL, works in VR). Shared by the settings and editor windows.

#include "vrknob/settings_ui.h"

#include <vector>

namespace vrknob::xp {

/// `l`, `t`: window left / top (global boxels). `hover_item`: index of the item under the
/// mouse/laser (-1 none). `help_override`: replaces the help line's text if not empty.
void draw_ui_items(const std::vector<UiItem>& items, int l, int t, int hover_item,
                   const std::string& help_override = {});

} // namespace vrknob::xp
