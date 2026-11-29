// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Settings file: <plugin>/settings.json. Every field of vrknob::Settings, written with the
// defaults when the file does not exist. Unknown keys and wrong types are reported, not fatal.

#include "vrknob/settings.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob {

/// Reads `text` into `s` (fields not present keep their current value). Returns false if the
/// text is not a JSON object.
bool parse_settings(std::string_view text, Settings& s, std::vector<std::string>& warnings);

/// Pretty-printed JSON with every setting.
std::string settings_json(const Settings& s);

/// `text` (settings.json) with `key`.index ("axis_turn" / "axis_turn2") set; other content kept
/// (comments are dropped). nullopt if `text` is not a JSON object.
std::optional<std::string> set_axis_index(std::string_view text, std::string_view key, int index);

/// `text` (settings.json) with every setting replaced by the value in `s`; keys VRKnob doesn't know
/// ("_comment" ...) are kept (comments are dropped). If `text` is not a JSON object: settings_json(s).
std::string merge_settings_text(std::string_view text, const Settings& s);

} // namespace vrknob
