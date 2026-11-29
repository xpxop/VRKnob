// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "editor_window.h"
#include "clipboard.h"

#include "log.h"
#include "ui_draw.h"

#include <XPLMUtilities.h>

#include <format>
#include <utility>

namespace vrknob::xp {

EditorWindow::EditorWindow(const Settings& global, std::function<void(const EditorClick&)> on_change)
    : global_(global), on_change_(std::move(on_change)) {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);
    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.visible = 0;
    p.drawWindowFunc = draw_cb;
    p.handleMouseClickFunc = click_cb;
    p.handleRightClickFunc = [](XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 1; };
    p.handleKeyFunc = key_cb;
    p.handleCursorFunc = cursor_cb;
    p.handleMouseWheelFunc = wheel_cb;
    p.refcon = this;
    p.layer = xplm_WindowLayerFloatingWindows;
    p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    p.left = l + 160;
    p.top = t - 160;
    p.right = p.left + kEditorWidth;
    p.bottom = p.top - editor_window_height();
    window_ = XPLMCreateWindowEx(&p);
    XPLMSetWindowTitle(window_, "VRKnob control editor");
    XPLMSetWindowResizingLimits(window_, kEditorWidth, editor_window_height(), kEditorWidth,
                                editor_window_height());
}

EditorWindow::~EditorWindow() {
    if (window_) XPLMDestroyWindow(window_);
}

void EditorWindow::open(ControlEditor editor, bool vr) {
    editor_ = std::move(editor);
    open_ = true;
    typing_ = renaming_ = false;
    status_.clear();
    place(vr);
    XPLMSetWindowIsVisible(window_, 1);
    XPLMBringWindowToFront(window_);
    log("EDIT #{} \"{}\" opened (profile key: label \"{}\", match \"{}\")", editor_.control, editor_.title,
        editor_.label, editor_.match);
}

void EditorWindow::close() {
    if (!open_) return;
    if (typing_) finish_typing(false);
    open_ = false;
    XPLMSetWindowIsVisible(window_, 0);
    log("EDIT #{} \"{}\" closed", editor_.control, editor_.title);
}

bool EditorWindow::is_open() const { return open_ && window_ && XPLMGetWindowIsVisible(window_) != 0; }

void EditorWindow::place(bool vr) {
    if (!window_) return;
    if (vr) {
        XPLMSetWindowPositioningMode(window_, xplm_WindowVR, -1);
        XPLMSetWindowGeometryVR(window_, kEditorWidth, editor_window_height());
    } else {
        XPLMSetWindowPositioningMode(window_, xplm_WindowPositionFree, -1);
    }
}

void EditorWindow::local(int x, int y, int& lx, int& ly) const {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(window_, &l, &t, &r, &b);
    lx = x - l;
    ly = t - y;
}

void EditorWindow::draw_cb(XPLMWindowID id, void* refcon) {
    auto* self = static_cast<EditorWindow*>(refcon);
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(id, &l, &t, &r, &b);
    self->items_ = editor_page(self->editor_, self->global_, self->hover_row_);
    std::string help = self->status_;
    if (self->typing_ && self->renaming_)
        help = std::format("name: {}_   (Enter = rename, Esc = cancel, Ctrl+V = paste)", self->buffer_);
    else if (self->typing_)
        help = std::format("{}: {}_   (Enter = set, Esc = cancel, Ctrl+V = paste)",
                           kInputSlotNames[static_cast<std::size_t>(self->editor_.slot)], self->buffer_);
    draw_ui_items(self->items_, l, t, self->hover_item_, help);
}

void EditorWindow::handle(const EditorClick& r) {
    if (r.action == EditorAction::Close) {
        close();
        return;
    }
    if (r.action == EditorAction::Type || r.action == EditorAction::Rename) {
        typing_ = true;
        renaming_ = r.action == EditorAction::Rename;
        buffer_ = renaming_ ? editor_.label : std::string();
        status_.clear();
        XPLMTakeKeyboardFocus(window_);
        return;
    }
    if (r.changed || r.action == EditorAction::Remove) on_change_(r);
}

void EditorWindow::finish_typing(bool accept) {
    // Read the mode first: giving the focus back calls key_cb(losing) at once, which clears it.
    const bool renaming = std::exchange(renaming_, false);
    typing_ = false;
    XPLMTakeKeyboardFocus(nullptr);
    if (renaming) {
        if (!accept || buffer_.empty() || buffer_ == editor_.label) return;
        EditorClick r;
        r.action = EditorAction::Rename;
        r.text = buffer_;
        on_change_(r);
        return;
    }
    if (!accept || buffer_.empty()) return;
    if (!XPLMFindCommand(buffer_.c_str())) {
        status_ = "unknown command: " + buffer_;
        log("EDIT {}: unknown command \"{}\"", kInputSlotNames[static_cast<std::size_t>(editor_.slot)], buffer_);
        return;
    }
    set_slot_command(editor_, editor_.slot, buffer_);
    status_ = std::format("{} = {}", kInputSlotNames[static_cast<std::size_t>(editor_.slot)], buffer_);
    EditorClick r;
    r.changed = true;
    on_change_(r);
}

int EditorWindow::click_cb(XPLMWindowID, int x, int y, XPLMMouseStatus status, void* refcon) {
    auto* self = static_cast<EditorWindow*>(refcon);
    if (status != xplm_MouseDown) return 1;
    if (self->typing_) self->finish_typing(false);
    self->status_.clear();
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    const auto items = editor_page(self->editor_, self->global_, self->hover_row_);
    const int i = hit_item(items, lx, ly);
    if (i >= 0) self->handle(click_editor(self->editor_, self->global_, items[static_cast<std::size_t>(i)]));
    return 1;
}

int EditorWindow::wheel_cb(XPLMWindowID, int x, int y, int wheel, int clicks, void* refcon) {
    auto* self = static_cast<EditorWindow*>(refcon);
    if (wheel != 0 || clicks == 0) return 1;
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    for (const auto& it : editor_page(self->editor_, self->global_, -1)) {
        if (it.kind != UiItem::Kind::Value || ly < it.rect.t || ly >= it.rect.b) continue;
        UiItem step{clicks > 0 ? UiItem::Kind::Plus : UiItem::Kind::Minus, {}, {}, it.row};
        self->handle(click_editor(self->editor_, self->global_, step));
        return 1;
    }
    return 1;
}

XPLMCursorStatus EditorWindow::cursor_cb(XPLMWindowID, int x, int y, void* refcon) {
    auto* self = static_cast<EditorWindow*>(refcon);
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    self->hover_item_ = hit_item(self->items_, lx, ly);
    self->hover_row_ = -1;
    for (const auto& it : self->items_)
        if (it.row >= 0 && ly >= it.rect.t && ly < it.rect.b) self->hover_row_ = it.row;
    return xplm_CursorDefault;
}

void EditorWindow::key_cb(XPLMWindowID, char key, XPLMKeyFlags flags, char vkey, void* refcon, int losing) {
    auto* self = static_cast<EditorWindow*>(refcon);
    if (losing) {
        self->typing_ = self->renaming_ = false;
        return;
    }
    if (!self->typing_ || !(flags & xplm_DownFlag)) return;
    const auto vk = static_cast<unsigned char>(vkey);
    if ((flags & xplm_ControlFlag) && vk == XPLM_VK_V) { // paste
        const std::size_t limit = self->renaming_ ? 60 : 200;
        const std::string text = clipboard_line();
        if (text.empty()) self->status_ = clipboard_supported() ? "clipboard: no text" : "paste: Windows only";
        else if (self->buffer_.size() < limit) self->buffer_ += text.substr(0, limit - self->buffer_.size());
        return;
    }
    if (vk == XPLM_VK_RETURN || vk == XPLM_VK_ENTER || vk == XPLM_VK_NUMPAD_ENT) self->finish_typing(true);
    else if (vk == XPLM_VK_ESCAPE) self->finish_typing(false);
    else if (vk == XPLM_VK_BACK) {
        if (!self->buffer_.empty()) self->buffer_.pop_back();
    } else if (key >= 32 && key < 127 && self->buffer_.size() < (self->renaming_ ? 60u : 200u)) {
        self->buffer_ += key;
    }
}

} // namespace vrknob::xp
