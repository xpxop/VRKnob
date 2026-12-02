// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/snapshot.h"

#include <charconv>
#include <format>

namespace vrknob {

std::string snapshot_text(const Snapshot& s) {
    std::string out = "# VRKnob diagnostics snapshot; reproduce with: obj8dump <acf> --snapshot <this file>\n";
    out += std::format("version {}\nacf {}\n", s.version, s.acf);
    if (s.head)
        out += std::format("head {:.4f} {:.4f} {:.4f} {:.3f} {:.3f}\n", (*s.head)[0], (*s.head)[1], (*s.head)[2],
                           (*s.head)[3], (*s.head)[4]);
    if (s.gaze) out += std::format("gaze {:.3f} {:.3f}\n", (*s.gaze)[0], (*s.gaze)[1]);
    for (const auto& [k, v] : s.values) out += std::format("value {} {:.6f}\n", k, v);
    for (const auto& m : s.missing) out += std::format("missing {}\n", m);
    return out;
}

namespace {
bool to_double(std::string_view t, double& v) {
    const auto r = std::from_chars(t.data(), t.data() + t.size(), v);
    return r.ec == std::errc() && r.ptr == t.data() + t.size();
}
std::vector<std::string_view> split(std::string_view line) {
    std::vector<std::string_view> out;
    std::size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && (line[i] == ' ' || line[i] == '\t')) ++i;
        const std::size_t b = i;
        while (i < line.size() && line[i] != ' ' && line[i] != '\t') ++i;
        if (i > b) out.push_back(line.substr(b, i - b));
    }
    return out;
}
} // namespace

Snapshot parse_snapshot(std::string_view text, std::vector<std::string>& warnings) {
    Snapshot s;
    int n = 0;
    while (!text.empty()) {
        const auto eol = text.find('\n');
        std::string_view line = text.substr(0, eol);
        text = eol == std::string_view::npos ? std::string_view() : text.substr(eol + 1);
        ++n;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto f = split(line);
        if (f.empty() || f[0].starts_with('#')) continue;
        auto rest = [&] { // the rest of the line after the keyword (paths may contain spaces)
            const auto p = line.find(f[0]) + f[0].size();
            auto r = line.substr(p);
            while (!r.empty() && (r.front() == ' ' || r.front() == '\t')) r.remove_prefix(1);
            return std::string(r);
        };
        if (f[0] == "version") s.version = rest();
        else if (f[0] == "acf") s.acf = rest();
        else if (f[0] == "head" && f.size() == 6) {
            std::array<double, 5> h{};
            bool ok = true;
            for (int k = 0; k < 5; ++k) ok = ok && to_double(f[static_cast<std::size_t>(k + 1)], h[static_cast<std::size_t>(k)]);
            if (ok) s.head = h;
            else warnings.push_back(std::format("line {}: bad head pose", n));
        } else if (f[0] == "gaze" && f.size() == 3) {
            std::array<double, 2> g{};
            if (to_double(f[1], g[0]) && to_double(f[2], g[1])) s.gaze = g;
            else warnings.push_back(std::format("line {}: bad gaze direction", n));
        } else if (f[0] == "value" && f.size() == 3) {
            double v = 0;
            if (to_double(f[2], v)) s.values[std::string(f[1])] = v;
            else warnings.push_back(std::format("line {}: bad value", n));
        } else if (f[0] == "missing" && f.size() == 2) {
            s.missing.emplace_back(f[1]);
        } else {
            warnings.push_back(std::format("line {}: not understood", n));
        }
    }
    return s;
}

ValueFn snapshot_values(const Snapshot& s) {
    return [values = s.values](const DataRef& d) {
        const auto it = values.find(d.to_string());
        return it == values.end() ? 0.0 : it->second;
    };
}

} // namespace vrknob
