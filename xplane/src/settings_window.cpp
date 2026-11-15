#include "settings_window.h"

#include "log.h"

#include <XPLMGraphics.h>
#include <XPLMUtilities.h>

#include <array>
#include <string>

namespace vrknob::xp {

SettingsWindow::SettingsWindow(Settings& settings, std::function<void(const ClickResult&)> on_change)
    : settings_(settings), on_change_(std::move(on_change)) {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetScreenBoundsGlobal(&l, &t, &r, &b);
    XPLMCreateWindow_t p{};
    p.structSize = sizeof(p);
    p.visible = 0;
    p.drawWindowFunc = draw_cb;
    p.handleMouseClickFunc = click_cb;
    p.handleRightClickFunc = [](XPLMWindowID, int, int, XPLMMouseStatus, void*) { return 1; };
    p.handleKeyFunc = [](XPLMWindowID, char, XPLMKeyFlags, char, void*, int) {};
    p.handleCursorFunc = cursor_cb;
    p.handleMouseWheelFunc = wheel_cb;
    p.refcon = this;
    p.layer = xplm_WindowLayerFloatingWindows;
    p.decorateAsFloatingWindow = xplm_WindowDecorationRoundRectangle;
    p.left = l + 120;
    p.top = t - 120;
    p.right = p.left + kSettingsWidth;
    p.bottom = p.top - settings_window_height();
    window_ = XPLMCreateWindowEx(&p);
    XPLMSetWindowTitle(window_, "VRKnob settings");
    XPLMSetWindowResizingLimits(window_, kSettingsWidth, settings_window_height(), kSettingsWidth,
                                settings_window_height());
}

SettingsWindow::~SettingsWindow() {
    if (window_) XPLMDestroyWindow(window_);
}

void SettingsWindow::toggle(bool vr) {
    if (!window_) return;
    const bool show = XPLMGetWindowIsVisible(window_) == 0;
    if (show) {
        place(vr);
        XPLMBringWindowToFront(window_);
    }
    XPLMSetWindowIsVisible(window_, show ? 1 : 0);
    log("settings window {}", show ? "opened" : "closed");
}

void SettingsWindow::place(bool vr) {
    if (!window_) return;
    if (vr) {
        XPLMSetWindowPositioningMode(window_, xplm_WindowVR, -1);
        XPLMSetWindowGeometryVR(window_, kSettingsWidth, settings_window_height());
    } else {
        XPLMSetWindowPositioningMode(window_, xplm_WindowPositionFree, -1);
    }
}

void SettingsWindow::local(int x, int y, int& lx, int& ly) const {
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(window_, &l, &t, &r, &b);
    lx = x - l;
    ly = t - y;
}

void SettingsWindow::draw_cb(XPLMWindowID id, void* refcon) {
    auto* self = static_cast<SettingsWindow*>(refcon);
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 1, 0);
    int l = 0, t = 0, r = 0, b = 0;
    XPLMGetWindowGeometry(id, &l, &t, &r, &b);
    self->items_ = settings_page(self->settings_, self->group_, self->hover_row_);
    int font_h = 10;
    XPLMGetFontDimensions(xplmFont_Proportional, nullptr, &font_h, nullptr);
    static constexpr std::array<float, 3> white{1, 1, 1}, grey{0.75f, 0.75f, 0.75f}, blue{0.55f, 0.8f, 1.0f},
        yellow{1.0f, 0.9f, 0.3f}, dim{0.6f, 0.6f, 0.6f};
    for (std::size_t i = 0; i < self->items_.size(); ++i) {
        const UiItem& it = self->items_[i];
        const int x0 = l + it.rect.l, x1 = l + it.rect.r, y0 = t - it.rect.t, y1 = t - it.rect.b;
        const bool hover = static_cast<int>(i) == self->hover_item_ && it.clickable();
        if (it.clickable()) {
            XPLMDrawTranslucentDarkBox(x0, y0, x1, y1);
            if (hover || (it.kind == UiItem::Kind::Tab && it.active)) XPLMDrawTranslucentDarkBox(x0, y0, x1, y1);
        }
        const std::array<float, 3>* color = &white;
        switch (it.kind) {
        case UiItem::Kind::Tab: color = it.active ? &blue : &grey; break;
        case UiItem::Kind::Label: color = &white; break;
        case UiItem::Kind::Value: color = it.active ? &blue : &grey; break;
        case UiItem::Kind::Help: color = &dim; break;
        default: color = &white; break;
        }
        if (hover) color = &yellow;
        std::string text = it.text;
        const bool centre = it.kind != UiItem::Kind::Label && it.kind != UiItem::Kind::Help;
        int x = x0 + 4;
        if (centre) {
            const int w = static_cast<int>(
                XPLMMeasureString(xplmFont_Proportional, text.c_str(), static_cast<int>(text.size())));
            x = (x0 + x1 - w) / 2;
        }
        const int y = (y0 + y1 - font_h) / 2 + 2;
        XPLMDrawString(const_cast<float*>(color->data()), x, y, text.data(), nullptr, xplmFont_Proportional);
    }
}

void SettingsWindow::apply(const ClickResult& r) {
    if (r.group >= 0) {
        group_ = r.group;
        hover_row_ = -1;
    }
    if (!r.command.empty()) {
        if (XPLMCommandRef c = XPLMFindCommand(r.command.c_str())) XPLMCommandOnce(c);
    }
    if (r.changed) on_change_(r);
}

int SettingsWindow::click_cb(XPLMWindowID, int x, int y, XPLMMouseStatus status, void* refcon) {
    auto* self = static_cast<SettingsWindow*>(refcon);
    if (status != xplm_MouseDown) return 1;
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    const auto items = settings_page(self->settings_, self->group_, self->hover_row_);
    const int i = hit_item(items, lx, ly);
    if (i >= 0) self->apply(click_item(self->settings_, items[static_cast<std::size_t>(i)]));
    return 1;
}

int SettingsWindow::wheel_cb(XPLMWindowID, int x, int y, int wheel, int clicks, void* refcon) {
    auto* self = static_cast<SettingsWindow*>(refcon);
    if (wheel != 0 || clicks == 0) return 1;
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    // Wheel anywhere on a row steps its value (desktop convenience).
    for (const auto& it : settings_page(self->settings_, self->group_, -1)) {
        if (it.row < 0 || ly < it.rect.t || ly >= it.rect.b) continue;
        const auto kind = setting_rows()[static_cast<std::size_t>(it.row)].kind;
        if (kind == RowKind::Command) return 1;
        UiItem step{clicks > 0 ? UiItem::Kind::Plus : UiItem::Kind::Minus, {}, {}, it.row};
        self->apply(click_item(self->settings_, step));
        return 1;
    }
    return 1;
}

XPLMCursorStatus SettingsWindow::cursor_cb(XPLMWindowID, int x, int y, void* refcon) {
    auto* self = static_cast<SettingsWindow*>(refcon);
    int lx = 0, ly = 0;
    self->local(x, y, lx, ly);
    self->hover_item_ = hit_item(self->items_, lx, ly);
    self->hover_row_ = -1;
    for (const auto& it : self->items_)
        if (it.row >= 0 && ly >= it.rect.t && ly < it.rect.b) self->hover_row_ = it.row;
    return xplm_CursorDefault;
}

} // namespace vrknob::xp
