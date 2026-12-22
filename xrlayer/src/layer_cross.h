// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// The gaze cross of the MSFS role (project_plan.md §8 M4 S3d): a small static swapchain with the
// cross image, filled once through the app's own D3D12 device and queue, which layer_observe.cpp
// shows as a quad layer. Windows only uploads the image; elsewhere (tests) the swapchain is created
// and released without an upload.
#pragma once

#include <openxr/openxr.h>

#include <string>

namespace vrknob::xrlayer {

/// Next functions the cross needs (nullptr = the runtime doesn't have it).
struct CrossFns {
    PFN_xrEnumerateSwapchainFormats EnumerateFormats = nullptr;
    PFN_xrCreateSwapchain Create = nullptr;
    PFN_xrDestroySwapchain Destroy = nullptr;
    PFN_xrEnumerateSwapchainImages EnumerateImages = nullptr;
    PFN_xrAcquireSwapchainImage Acquire = nullptr;
    PFN_xrWaitSwapchainImage Wait = nullptr;
    PFN_xrReleaseSwapchainImage Release = nullptr;
};

/// The app's graphics objects from xrCreateSession (ID3D12Device*, ID3D12CommandQueue*); they live
/// as long as the session.
struct CrossGraphics {
    void* device = nullptr;
    void* queue = nullptr;
};

/// The D3D12 objects in the session create info's chain (empty if the app uses another API).
CrossGraphics cross_graphics(const XrSessionCreateInfo* info);

/// Creates the cross swapchain (kAtlasCells * kCrossSize x kCrossSize, see cross_image()) and fills it; it can
/// be shown until the session ends. XR_NULL_HANDLE on failure, with the reason in `why`. Call it
/// from the app's frame thread, without holding a lock (it waits for the GPU once).
XrSwapchain create_cross(XrSession session, const CrossFns& fns, const CrossGraphics& graphics, std::string& why);

} // namespace vrknob::xrlayer
