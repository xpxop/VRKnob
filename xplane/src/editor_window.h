// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// The control editor window (M5b): shows core/control_editor.h pages for one control, turns
// mouse / VR-laser clicks into changes, and takes typed command names from the keyboard.
// Opened by vrknob/edit (or the menu) on the locked / looked-at control.

#include "vrknob/control_editor.h"

#include <XPLMDisplay.h>

#include <functional>
#include <string>
#include <vector>

namespace vrknob::xp {

class EditorWindow {
public:
    /// `on_change` is called after every change of the edited config.
    EditorWindow(const Settings& global, std::function<void(const EditorClick&)> on_change);
    ~EditorWindow();
    EditorWindow(const EditorWindow&) = delete;
    EditorWindow& operator=(const EditorWindow&) = delete;

    void open(ControlEditor editor, bool vr);
    void close();
    /// Open and visible (closing it with the window's close box counts as closed).
    [[nodiscard]] bool is_open() const;
    [[nodiscard]] ControlEditor& editor() { return editor_; }
    void place(bool vr);

private:
    static void draw_cb(XPLMWindowID id, void* refcon);
    static int click_cb(XPLMWindowID id, int x, int y, XPLMMouseStatus status, void* refcon);
    static int wheel_cb(XPLMWindowID id, int x, int y, int wheel, int clicks, void* refcon);
    static XPLMCursorStatus cursor_cb(XPLMWindowID id, int x, int y, void* refcon);
    static void key_cb(XPLMWindowID id, char key, XPLMKeyFlags flags, char vkey, void* refcon, int losing);

    void local(int x, int y, int& lx, int& ly) const;
    void handle(const EditorClick& r);
    void finish_typing(bool accept);

    const Settings& global_;
    std::function<void(const EditorClick&)> on_change_;
    XPLMWindowID window_ = nullptr;
    ControlEditor editor_;
    bool open_ = false;
    int hover_item_ = -1, hover_row_ = -1;
    std::vector<UiItem> items_;
    bool typing_ = false;
    bool renaming_ = false; ///< typing the new label of an added control (else a command)
    std::string buffer_;
    std::string status_; ///< one-line message in the help line (e.g. unknown command)
};

} // namespace vrknob::xp
