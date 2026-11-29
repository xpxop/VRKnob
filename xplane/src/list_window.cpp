// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "list_window.h"
#include "clipboard.h"

#include "log.h"
#include "ui_draw.h"

#include <XPLMGraphics.h>
#include <XPLMUtilities.h>

namespace vrknob::xp {

ListWindow::ListWindow(std::function<const Cockpit*()> cockpit, std::function<void(const ListClick&)> on_action)
    : cockpit_(std::move(cockpit)), on_action_(std::move(on_action)) {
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
    p.left = l + 80;
    p.top = t - 80;
    p.right = p.left + kListWidth;
    p.bottom = p.top - list_window_height();
    window_ = XPLMCreateWindowEx(&p);
    XPLMSetWindowTitle(window_, "VRKnob: all controls of this aircraft");
    XPLMSetWindowResizingLimits(window_, kListWidth, list_window_height(), kListWidth, list_window_height());
}

ListWindow::~ListWindow() {
    if (window_) XPLMDestroyWindow(window_);
}

void ListWindow::toggle(bool vr) {
    if (!window_) return;
    if (XPLMGetWindowIsVisible(window_)) {
        close();
        return;
    }
    place(vr);
    XPLMSetWindowIsVisible(window_, 1);
    XPLMBringWindowToFront(window_);
    log("control list opened");
}

void ListWindow::close() {
    if (typing_) stop_typing();
    if (window_ && XPLMGetWindowIsVisible(window_)) {
        XPLMSetWindowIsVisible(window_, 0);
        log("control list closed");
    }
}

void ListWindow::place(bool vr) {
    if (!window_) return;
    if (vr) {
        XPLMSetWindowPositioningMode(window_, xplm_WindowVR, -1);
        XPLMSetWindowGeometryVR(window_, kListWidth, list_window_height());
    } else {
        XPLMSetWindowPositioningMode(window_, xplm_WindowPositionFree, -1);
    }
}

void ListWindow::local(int x, int y, int& lx, int& ly) const {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(window_, &l, &t, &r, &b);
    lx = x - l;
    ly = t - y;
}

void ListWindow::stop_typing() {
    typing_ = false;
    rename_group_ = -1;
    XPLMTakeKeyboardFocus(nullptr);
}

void ListWindow::draw_cb(XPLMWindowID id, void* refcon) {
    auto* self = static_cast<ListWindow*>(refcon);
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(id, &l, &t, &r, &b);
    const Cockpit* cp = self->cockpit_();
    if (!cp) {
        self->items_.clear();
        static float white[3] = {1, 1, 1};
        XPLMDrawString(white, l + 10, t - 30, const_cast<char*>("No aircraft cockpit yet."), nullptr,
                       xplmFont_Proportional);
        return;
    }
    std::string search;
    if (self->typing_ && self->rename_group_ >= 0) search = "rename: " + self->rename_buffer_ + "_  (Enter/Esc, Ctrl+V)";
    else if (self->typing_) search = "search: " + self->list_.search + "_  (Enter/Esc, Ctrl+V)";
    else if (!self->list_.search.empty()) search = "search: " + self->list_.search;
    self->items_ = control_list_page(*cp, self->list_, search);
    draw_ui_items(self->items_, l, t, self->hover_item_);
}

int ListWindow::click_cb(XPLMWindowID, int x, int y, XPLMMouseStatus status, void* refcon) {
    auto* self = static_cast<ListWindow*>(refcon);
    if (status != xplm_MouseDown) return 1;
    const Cockpit* cp = self->cockpit_();
    if (!cp) return 1;
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    if (self->typing_) self->stop_typing(); // a click ends typing (rename: cancelled)
    const auto items = control_list_page(*cp, self->list_, {});
    const int i = hit_item(items, lx, ly);
    if (i < 0) return 1;
    const ListClick r = click_list(self->list_, *cp, items[static_cast<std::size_t>(i)]);
    if (r.action == ListAction::Search) {
        self->typing_ = true;
        XPLMTakeKeyboardFocus(self->window_);
    } else if (r.action == ListAction::GroupRename) {
        self->typing_ = true;
        self->rename_group_ = r.group;
        self->rename_buffer_ = r.text;
        XPLMTakeKeyboardFocus(self->window_);
    } else if (r.action == ListAction::Close) {
        self->close();
    } else if (r.action != ListAction::None) {
        self->on_action_(r);
    }
    return 1;
}

int ListWindow::wheel_cb(XPLMWindowID, int, int, int wheel, int clicks, void* refcon) {
    auto* self = static_cast<ListWindow*>(refcon);
    if (wheel == 0 && clicks != 0)
        if (const Cockpit* cp = self->cockpit_()) scroll_list(self->list_, *cp, clicks > 0 ? -3 : 3);
    return 1;
}

XPLMCursorStatus ListWindow::cursor_cb(XPLMWindowID, int x, int y, void* refcon) {
    auto* self = static_cast<ListWindow*>(refcon);
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    self->hover_item_ = hit_item(self->items_, lx, ly);
    return xplm_CursorDefault;
}

void ListWindow::key_cb(XPLMWindowID, char key, XPLMKeyFlags flags, char vkey, void* refcon, int losing) {
    auto* self = static_cast<ListWindow*>(refcon);
    if (losing) {
        self->typing_ = false;
        return;
    }
    if (!self->typing_ || !(flags & xplm_DownFlag)) return;
    const auto vk = static_cast<unsigned char>(vkey);
    if ((flags & xplm_ControlFlag) && vk == XPLM_VK_V) { // paste ('|' separates the title parts)
        std::string text = clipboard_line();
        std::erase(text, '|');
        auto& b = self->rename_group_ >= 0 ? self->rename_buffer_ : self->list_.search;
        const std::size_t limit = self->rename_group_ >= 0 ? 40 : 60;
        if (b.size() < limit) b += text.substr(0, limit - b.size());
        if (self->rename_group_ < 0) self->list_.scroll = 0;
        return;
    }
    if (self->rename_group_ >= 0) { // group name
        auto& b = self->rename_buffer_;
        if (vk == XPLM_VK_RETURN || vk == XPLM_VK_ENTER || vk == XPLM_VK_NUMPAD_ENT) {
            ListClick r;
            r.action = ListAction::GroupRename;
            r.group = self->rename_group_;
            r.text = b;
            self->stop_typing();
            self->on_action_(r);
        } else if (vk == XPLM_VK_ESCAPE) {
            self->stop_typing();
        } else if (vk == XPLM_VK_BACK) {
            if (!b.empty()) b.pop_back();
        } else if (key >= 32 && key < 127 && key != '|' && b.size() < 40) {
            b += key;
        }
        return;
    }
    auto& s = self->list_.search;
    if (vk == XPLM_VK_RETURN || vk == XPLM_VK_ENTER || vk == XPLM_VK_NUMPAD_ENT) {
        self->stop_typing();
    } else if (vk == XPLM_VK_ESCAPE) {
        s.clear();
        self->stop_typing();
    } else if (vk == XPLM_VK_BACK) {
        if (!s.empty()) s.pop_back();
    } else if (key >= 32 && key < 127 && s.size() < 60) {
        s += key;
    } else {
        return;
    }
    self->list_.scroll = 0; // the filtered list changed
}

} // namespace vrknob::xp
