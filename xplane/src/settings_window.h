// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The settings window (M5a): draws the page model from core/settings_ui.h with XPLMDrawString and
// translucent dark boxes (no OpenGL), and turns mouse / VR-laser clicks into setting changes.
// Opened by vrknob/settings or Plugins > VRKnob > Settings. In VR it is a VR window.

#include "vrknob/settings_ui.h"

#include <XPLMDisplay.h>

#include <functional>
#include <vector>

namespace vrknob::xp {

class SettingsWindow {
public:
    /// `on_change` is called after every click that changed `settings`.
    SettingsWindow(Settings& settings, std::function<void(const ClickResult&)> on_change);
    ~SettingsWindow();
    SettingsWindow(const SettingsWindow&) = delete;
    SettingsWindow& operator=(const SettingsWindow&) = delete;

    void toggle(bool vr);
    void place(bool vr); ///< VR window or free desktop window
    /// Each hand's controller (XrControllerKind), for the button names on the hand pages.
    void set_controllers(std::uint32_t left, std::uint32_t right) {
        ctx_.controller[0] = left;
        ctx_.controller[1] = right;
    }

private:
    static void draw_cb(XPLMWindowID id, void* refcon);
    static int click_cb(XPLMWindowID id, int x, int y, XPLMMouseStatus status, void* refcon);
    static int wheel_cb(XPLMWindowID id, int x, int y, int wheel, int clicks, void* refcon);
    static XPLMCursorStatus cursor_cb(XPLMWindowID id, int x, int y, void* refcon);

    void local(int x, int y, int& lx, int& ly) const;
    void apply(const ClickResult& r);

    Settings& settings_;
    std::function<void(const ClickResult&)> on_change_;
    XPLMWindowID window_ = nullptr;
    int group_ = 0;
    int hover_item_ = -1;
    int hover_row_ = -1;
    std::vector<UiItem> items_; ///< as last drawn
    SettingsContext ctx_;
};

} // namespace vrknob::xp
