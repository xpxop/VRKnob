#pragma once
// Path helpers. X-Plane paths may mix '\' and '/', and aircraft authored on Windows/macOS
// may reference files with different letter case than on disk.

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace vrknob {

/// Replaces every '\' with '/'.
std::string normalize_separators(std::string_view path);

/// Resolves `relative` (may contain "..", '\' or '/') against `base`. If the exact path does not
/// exist, each component is matched case-insensitively. Returns std::nullopt if not found.
std::optional<std::filesystem::path> resolve_path(const std::filesystem::path& base,
                                                  std::string_view relative);

/// Reads a whole file. Returns std::nullopt on failure.
std::optional<std::string> read_text_file(const std::filesystem::path& path);

/// The per-aircraft profile files of one aircraft:
///  - own:       <plugin>/profiles/<acf stem>.json, the user's file, written by the editors;
///  - community: <plugin>/profiles/community/<acf stem>.json, shipped with VRKnob (replaced by
///    updates, never written).
struct ProfilePaths {
    std::filesystem::path own, community;
};
ProfilePaths profile_paths(const std::filesystem::path& plugin_dir, std::string_view acf_stem);

/// The profile to load: the own file if it exists, else the community one, else std::nullopt.
std::optional<std::filesystem::path> profile_to_load(const ProfilePaths& p);

} // namespace vrknob
