// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Internal helpers for the line-based text formats (OBJ8, ACF, vrconfig).

#include <charconv>
#include <optional>
#include <string_view>
#include <vector>

namespace vrknob::detail {

inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

inline std::string_view trim(std::string_view s) {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}

/// Splits on runs of spaces/tabs.
inline std::vector<std::string_view> split_ws(std::string_view s) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < s.size()) {
        while (i < s.size() && is_space(s[i])) ++i;
        const std::size_t start = i;
        while (i < s.size() && !is_space(s[i])) ++i;
        if (i > start) out.push_back(s.substr(start, i - start));
    }
    return out;
}

/// Position in `line` right after the n-th whitespace-separated token (0 = start).
inline std::size_t offset_after_tokens(std::string_view line, std::size_t n) {
    std::size_t i = 0;
    for (std::size_t t = 0; t < n; ++t) {
        while (i < line.size() && is_space(line[i])) ++i;
        while (i < line.size() && !is_space(line[i])) ++i;
    }
    return i;
}

inline std::optional<double> parse_double(std::string_view s) {
    double v = 0;
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

/// Like parse_double but accepts trailing garbage the way C's strtod/atof does ("-2.5.000000"
/// -> -2.5), as X-Plane does. Sets `lenient_used` when trailing characters were ignored.
inline std::optional<double> parse_double_lenient(std::string_view s, bool& lenient_used) {
    double v = 0;
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr == s.data()) return std::nullopt;
    if (ptr != s.data() + s.size()) lenient_used = true;
    return v;
}

inline std::optional<long long> parse_int(std::string_view s) {
    long long v = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc{} || ptr != s.data() + s.size()) return std::nullopt;
    return v;
}

/// Iterates over lines of a text buffer (handles \n and \r\n).
template <class F> void for_each_line(std::string_view text, F&& f) {
    std::size_t pos = 0;
    while (pos < text.size()) {
        std::size_t end = text.find('\n', pos);
        if (end == std::string_view::npos) end = text.size();
        std::string_view line = text.substr(pos, end - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        f(line);
        pos = end + 1;
    }
}

} // namespace vrknob::detail
