#include "vrknob/paths.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <sstream>
#include <system_error>

namespace fs = std::filesystem;

namespace vrknob {

std::string normalize_separators(std::string_view path) {
    std::string s(path);
    std::replace(s.begin(), s.end(), '\\', '/');
    return s;
}

namespace {

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) ==
                      std::tolower(static_cast<unsigned char>(y));
           });
}

} // namespace

std::optional<fs::path> resolve_path(const fs::path& base, std::string_view relative) {
    const fs::path rel(normalize_separators(relative));
    std::error_code ec;
    const fs::path exact = (base / rel).lexically_normal();
    if (fs::exists(exact, ec)) return exact;

    fs::path cur = base;
    for (const auto& part : rel) {
        const std::string name = part.string();
        if (name.empty() || name == ".") continue;
        if (name == "..") {
            cur = cur.parent_path();
            continue;
        }
        const fs::path direct = cur / part;
        if (fs::exists(direct, ec)) {
            cur = direct;
            continue;
        }
        bool found = false;
        for (fs::directory_iterator it(cur, ec), end; !ec && it != end; it.increment(ec)) {
            if (iequals(it->path().filename().string(), name)) {
                cur = it->path();
                found = true;
                break;
            }
        }
        if (!found) return std::nullopt;
    }
    return cur.lexically_normal();
}

std::optional<std::string> read_text_file(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return std::nullopt;
    std::ostringstream ss;
    ss << in.rdbuf();
    return std::move(ss).str();
}

ProfilePaths profile_paths(const fs::path& plugin_dir, std::string_view acf_stem) {
    const std::string file = std::string(acf_stem) + ".json";
    return {plugin_dir / "profiles" / file, plugin_dir / "profiles" / "community" / file};
}

std::optional<fs::path> profile_to_load(const ProfilePaths& p) {
    std::error_code ec;
    if (fs::is_regular_file(p.own, ec)) return p.own;
    if (fs::is_regular_file(p.community, ec)) return p.community;
    return std::nullopt;
}

} // namespace vrknob
