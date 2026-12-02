// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// VRKnob's OpenXR layer from the plugin's side (Windows only; elsewhere everything reports "not
// available"). See vrknob/xr_bridge.h and xrlayer/src/layer.cpp.

#include "vrknob/xr_bridge.h"

#include <filesystem>
#include <string>

namespace vrknob::xp {

/// Points the OpenXR loader at <plugin>/openxr (XR_API_LAYER_PATH) and enables the layer
/// (XR_ENABLE_API_LAYERS). Must run in XPluginStart: in the user's Log.txt, X-Plane creates its
/// OpenXR instance after the plugins started. Returns a line for the log.
/// `verbose`: the layer writes X-Plane's actions, bindings and every claim to its log (VRKNOB_XR_VERBOSE).
/// `eye`: the layer asks the runtime for eye gaze (VRKNOB_XR_EYE=0 when off).
std::string enable_xr_layer(const std::filesystem::path& plugin_dir, bool verbose, bool eye);

class XrInput {
public:
    /// Copies the layer's current state into `out`. False while the layer isn't loaded (no VR yet,
    /// not enabled, or X-Plane created its OpenXR instance before the plugin could enable it).
    /// Looks the layer up at most once per second until it's found.
    bool poll(XrBridgeState& out, float now);
    [[nodiscard]] bool loaded() const { return fn_ != nullptr; }
    /// Tells the layer which controller inputs VRKnob takes. False if the layer isn't loaded.
    bool configure(const XrBridgeConfig& cfg) const { return configure_ && configure_(&cfg) == 1; }
    /// A vibration on `hand` (0 left, 1 right).
    void haptic(int hand, float amplitude, float seconds) const {
        if (haptic_) haptic_(hand, amplitude, seconds);
    }

private:
    XrGetStateFn fn_ = nullptr;
    XrConfigureFn configure_ = nullptr;
    XrHapticFn haptic_ = nullptr;
    [[maybe_unused]] float next_lookup_ = 0; // Windows only
};

} // namespace vrknob::xp
