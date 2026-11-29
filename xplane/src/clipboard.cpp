// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "clipboard.h"

#ifdef _WIN32
#include <windows.h>
#endif

namespace vrknob::xp {


#ifdef _WIN32
namespace {
std::string first_line(const std::string& raw) {
    std::string out;
    for (char ch : raw) {
        if (ch == '\r' || ch == '\n') {
            if (!out.empty()) break;
            continue;
        }
        if (ch == '\t') ch = ' ';
        if (ch >= 32 && ch < 127) out += ch;
    }
    while (!out.empty() && out.back() == ' ') out.pop_back();
    const auto b = out.find_first_not_of(' ');
    return b == std::string::npos ? std::string() : out.substr(b);
}
} // namespace

bool clipboard_supported() { return true; }

std::string clipboard_line() {
    if (!OpenClipboard(nullptr)) return {};
    std::string raw;
    if (HANDLE h = GetClipboardData(CF_UNICODETEXT)) {
        if (const auto* w = static_cast<const wchar_t*>(GlobalLock(h))) {
            for (const wchar_t* p = w; *p && raw.size() < 4096; ++p)
                raw += *p < 128 ? static_cast<char>(*p) : '?'; // commands and names are ASCII
            GlobalUnlock(h);
        }
    }
    CloseClipboard();
    return first_line(raw);
}
#else
bool clipboard_supported() { return false; }
std::string clipboard_line() { return {}; }
#endif

} // namespace vrknob::xp
