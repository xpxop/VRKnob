// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// "Edit all controls" window (M5b): every control of the aircraft in a scrollable list with
// [reset] [edit] [ignore] buttons per row, filters (all / visible / customized / ignored) and a
// keyboard search. The controller does the actions (open the editor, toggle ignore, reset).

#include "vrknob/control_editor.h"

#include <XPLMDisplay.h>

#include <functional>
#include <string>
#include <vector>

namespace vrknob::xp {

class ListWindow {
public:
    /// `cockpit` returns the current cockpit (nullptr while none); `on_action` handles Edit/Reset/Ignore.
    ListWindow(std::function<const Cockpit*()> cockpit, std::function<void(const ListClick&)> on_action);
    ~ListWindow();
    ListWindow(const ListWindow&) = delete;
    ListWindow& operator=(const ListWindow&) = delete;

    void toggle(bool vr);
    void close();
    void place(bool vr);

private:
    static void draw_cb(XPLMWindowID id, void* refcon);
    static int click_cb(XPLMWindowID id, int x, int y, XPLMMouseStatus status, void* refcon);
    static int wheel_cb(XPLMWindowID id, int x, int y, int wheel, int clicks, void* refcon);
    static XPLMCursorStatus cursor_cb(XPLMWindowID id, int x, int y, void* refcon);
    static void key_cb(XPLMWindowID id, char key, XPLMKeyFlags flags, char vkey, void* refcon, int losing);

    void local(int x, int y, int& lx, int& ly) const;
    void stop_typing();

    std::function<const Cockpit*()> cockpit_;
    std::function<void(const ListClick&)> on_action_;
    XPLMWindowID window_ = nullptr;
    ControlList list_;
    int hover_item_ = -1;
    std::vector<UiItem> items_;
    bool typing_ = false;       ///< keyboard focus: search, or rename when rename_group_ >= 0
    int rename_group_ = -1;
    std::string rename_buffer_;
};

} // namespace vrknob::xp
