// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "ui_draw.h"

#include <XPLMGraphics.h>

#include <array>
#include <string>

namespace vrknob::xp {

void draw_ui_items(const std::vector<UiItem>& items, int l, int t, int hover_item, const std::string& help_override) {
    XPLMSetGraphicsState(0, 0, 0, 0, 1, 1, 0);
    int font_h = 10;
    XPLMGetFontDimensions(xplmFont_Proportional, nullptr, &font_h, nullptr);
    static constexpr std::array<float, 3> white{1, 1, 1}, grey{0.75f, 0.75f, 0.75f}, blue{0.55f, 0.8f, 1.0f},
        yellow{1.0f, 0.9f, 0.3f}, dim{0.6f, 0.6f, 0.6f},
        off{0.42f, 0.42f, 0.42f};
    for (std::size_t i = 0; i < items.size(); ++i) {
        const UiItem& it = items[i];
        const int x0 = l + it.rect.l, x1 = l + it.rect.r, y0 = t - it.rect.t, y1 = t - it.rect.b;
        const bool hover = static_cast<int>(i) == hover_item && it.clickable();
        if (it.clickable()) {
            XPLMDrawTranslucentDarkBox(x0, y0, x1, y1);
            if (hover || ((it.kind == UiItem::Kind::Tab || it.kind == UiItem::Kind::Run) && it.active))
                XPLMDrawTranslucentDarkBox(x0, y0, x1, y1);
        }
        const std::array<float, 3>* color = &white;
        switch (it.kind) {
        case UiItem::Kind::Tab: color = it.active ? &blue : &grey; break;
        case UiItem::Kind::Value: color = it.active ? &blue : &grey; break;
        case UiItem::Kind::Text: color = it.active ? &blue : &white; break;
        case UiItem::Kind::Run: color = it.active ? &yellow : &white; break; // armed: confirm with a 2nd click
        case UiItem::Kind::Help: color = help_override.empty() ? &dim : &yellow; break;
        default: color = &white; break;
        }
        if (it.disabled) color = &off;
        if (hover) color = &yellow;
        std::string text = it.kind == UiItem::Kind::Help && !help_override.empty() ? help_override : it.text;
        int x = x0 + 4;
        if (it.kind != UiItem::Kind::Label && it.kind != UiItem::Kind::Help && it.kind != UiItem::Kind::Text) {
            const int w = static_cast<int>(
                XPLMMeasureString(xplmFont_Proportional, text.c_str(), static_cast<int>(text.size())));
            // Centred; long values (editor bindings) start at the left edge instead.
            if (it.kind != UiItem::Kind::Value || w < x1 - x0 - 8) x = (x0 + x1 - w) / 2;
        }
        const int y = (y0 + y1 - font_h) / 2 + 2;
        XPLMDrawString(const_cast<float*>(color->data()), x, y, text.data(), nullptr, xplmFont_Proportional);
    }
}

} // namespace vrknob::xp
