// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
#ifndef XR_NO_PROTOTYPES
#define XR_NO_PROTOTYPES
#endif
#ifdef _WIN32
#include <windows.h>

#include <d3d12.h>
#define XR_USE_GRAPHICS_API_D3D12
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#endif

#include "layer_cross.h"
#include "layer_logic.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

namespace vrknob::xrlayer {

namespace {

constexpr uint32_t kWidth = kAtlasCells * kCrossSize, kHeight = kCrossSize;

// DXGI_FORMAT values, so the choice also compiles (and is tested) without the Windows SDK.
constexpr int64_t kRgba8 = 28, kRgba8Srgb = 29, kBgra8 = 87, kBgra8Srgb = 91;

std::string code(const char* what, long long value) {
    char text[96];
    std::snprintf(text, sizeof text, "%s failed (%lld)", what, value);
    return text;
}

#ifdef _WIN32

template <class T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() {
        if (p) p->Release();
    }
    T* operator->() const { return p; }
};

/// Copies the image into the swapchain texture and waits for the GPU. OpenXR hands D3D12 colour
/// images over in the RENDER_TARGET state and wants them back in it.
bool upload(const CrossGraphics& g, ID3D12Resource* texture, DXGI_FORMAT format,
            const std::vector<unsigned char>& pixels, std::string& why) {
    auto* device = static_cast<ID3D12Device*>(g.device);
    auto* queue = static_cast<ID3D12CommandQueue*>(g.queue);
    constexpr UINT kRow = kWidth * 4;
    static_assert(kRow % D3D12_TEXTURE_DATA_PITCH_ALIGNMENT == 0);

    D3D12_HEAP_PROPERTIES heap{};
    heap.Type = D3D12_HEAP_TYPE_UPLOAD;
    D3D12_RESOURCE_DESC desc{};
    desc.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    desc.Width = pixels.size();
    desc.Height = 1;
    desc.DepthOrArraySize = 1;
    desc.MipLevels = 1;
    desc.SampleDesc.Count = 1;
    desc.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    Com<ID3D12Resource> buffer;
    HRESULT hr = device->CreateCommittedResource(&heap, D3D12_HEAP_FLAG_NONE, &desc, D3D12_RESOURCE_STATE_GENERIC_READ,
                                                 nullptr, IID_PPV_ARGS(&buffer.p));
    if (FAILED(hr)) return why = code("upload buffer", hr), false;
    void* mapped = nullptr;
    if (FAILED(hr = buffer->Map(0, nullptr, &mapped))) return why = code("mapping the upload buffer", hr), false;
    std::memcpy(mapped, pixels.data(), pixels.size());
    buffer->Unmap(0, nullptr);

    // The list type must match the app's queue (normally a direct queue).
    const D3D12_COMMAND_LIST_TYPE type = queue->GetDesc().Type;
    Com<ID3D12CommandAllocator> allocator;
    Com<ID3D12GraphicsCommandList> list;
    Com<ID3D12Fence> fence;
    if (FAILED(hr = device->CreateCommandAllocator(type, IID_PPV_ARGS(&allocator.p))) ||
        FAILED(hr = device->CreateCommandList(0, type, allocator.p, nullptr, IID_PPV_ARGS(&list.p))) ||
        FAILED(hr = device->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&fence.p))))
        return why = code("D3D12 command objects", hr), false;

    D3D12_RESOURCE_BARRIER barrier{};
    barrier.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
    barrier.Transition.pResource = texture;
    barrier.Transition.Subresource = 0;
    barrier.Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET;
    barrier.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
    list->ResourceBarrier(1, &barrier);
    D3D12_TEXTURE_COPY_LOCATION dst{}, src{};
    dst.pResource = texture;
    dst.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
    src.pResource = buffer.p;
    src.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
    src.PlacedFootprint.Footprint.Format = format;
    src.PlacedFootprint.Footprint.Width = kWidth;
    src.PlacedFootprint.Footprint.Height = kHeight;
    src.PlacedFootprint.Footprint.Depth = 1;
    src.PlacedFootprint.Footprint.RowPitch = kRow;
    list->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
    std::swap(barrier.Transition.StateBefore, barrier.Transition.StateAfter);
    list->ResourceBarrier(1, &barrier);
    if (FAILED(hr = list->Close())) return why = code("D3D12 command list", hr), false;

    ID3D12CommandList* lists[] = {list.p};
    queue->ExecuteCommandLists(1, lists);
    hr = queue->Signal(fence.p, 1);
    // The GPU still uses the buffer and the list until the fence is reached, so they may only be
    // released then. No event (nullptr) makes this call block until the fence or a device removal.
    if (SUCCEEDED(hr)) hr = fence->SetEventOnCompletion(1, nullptr);
    if (FAILED(hr)) {
        // Unknown GPU progress: leak the small objects rather than free them under the GPU.
        buffer.p = nullptr;
        list.p = nullptr;
        allocator.p = nullptr;
        fence.p = nullptr;
        return why = code("waiting for the GPU", hr), false;
    }
    return true;
}

#endif

} // namespace

CrossGraphics cross_graphics([[maybe_unused]] const XrSessionCreateInfo* info) {
    CrossGraphics g;
#ifdef _WIN32
    for (auto* n = info ? static_cast<const XrBaseInStructure*>(info->next) : nullptr; n; n = n->next) {
        if (n->type != XR_TYPE_GRAPHICS_BINDING_D3D12_KHR) continue;
        const auto* b = reinterpret_cast<const XrGraphicsBindingD3D12KHR*>(n);
        g.device = b->device;
        g.queue = b->queue;
    }
#endif
    return g;
}

XrSwapchain create_cross(XrSession session, const CrossFns& fns, [[maybe_unused]] const CrossGraphics& graphics,
                         std::string& why) {
    if (!fns.EnumerateFormats || !fns.Create || !fns.Destroy || !fns.EnumerateImages || !fns.Acquire || !fns.Wait ||
        !fns.Release) {
        why = "the runtime has no swapchain functions";
        return XR_NULL_HANDLE;
    }
#ifdef _WIN32
    if (!graphics.device || !graphics.queue) {
        why = "the app doesn't use D3D12";
        return XR_NULL_HANDLE;
    }
#endif
    uint32_t n = 0;
    XrResult r = fns.EnumerateFormats(session, 0, &n, nullptr);
    std::vector<int64_t> formats(n);
    if (XR_SUCCEEDED(r) && n > 0) r = fns.EnumerateFormats(session, n, &n, formats.data());
    if (XR_FAILED(r)) return why = code("xrEnumerateSwapchainFormats", r), XR_NULL_HANDLE;
    int64_t format = 0;
    for (const int64_t f : {kRgba8Srgb, kBgra8Srgb, kRgba8, kBgra8})
        if (format == 0 && std::find(formats.begin(), formats.end(), f) != formats.end()) format = f;
    if (format == 0) return why = "the runtime has no 8-bit RGBA swapchain format", XR_NULL_HANDLE;

    XrSwapchainCreateInfo ci{};
    ci.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_TRANSFER_DST_BIT |
                    XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = format;
    ci.sampleCount = 1;
    ci.width = kWidth;
    ci.height = kHeight;
    ci.faceCount = 1;
    ci.arraySize = 1;
    ci.mipCount = 1;
    XrSwapchain chain = XR_NULL_HANDLE;
    if (XR_FAILED(r = fns.Create(session, &ci, &chain))) return why = code("xrCreateSwapchain", r), XR_NULL_HANDLE;

    // One image is filled and released; the runtime keeps showing the last released one.
    uint32_t index = 0;
    bool ok = XR_SUCCEEDED(r = fns.Acquire(chain, nullptr, &index));
    if (!ok) why = code("xrAcquireSwapchainImage", r);
    if (ok) {
        XrSwapchainImageWaitInfo wi{};
        wi.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
        wi.timeout = 1'000'000'000; // 1 s
        r = fns.Wait(chain, &wi);
        ok = r == XR_SUCCESS; // XR_TIMEOUT_EXPIRED is no failure code, but the image isn't ours yet
        if (!ok) why = code("xrWaitSwapchainImage", r);
    }
#ifdef _WIN32
    if (ok) {
        uint32_t count = 0;
        r = fns.EnumerateImages(chain, 0, &count, nullptr);
        XrSwapchainImageD3D12KHR blank{};
        blank.type = XR_TYPE_SWAPCHAIN_IMAGE_D3D12_KHR;
        std::vector<XrSwapchainImageD3D12KHR> images(count, blank);
        if (XR_SUCCEEDED(r))
            r = fns.EnumerateImages(chain, count, &count, reinterpret_cast<XrSwapchainImageBaseHeader*>(images.data()));
        ok = XR_SUCCEEDED(r) && index < images.size() && images[index].texture;
        if (!ok) why = code("xrEnumerateSwapchainImages", r);
        if (ok)
            ok = upload(graphics, images[index].texture, static_cast<DXGI_FORMAT>(format),
                        cross_image(format == kBgra8 || format == kBgra8Srgb), why);
    }
#endif
    if (ok) {
        r = fns.Release(chain, nullptr);
        ok = XR_SUCCEEDED(r);
        if (!ok) why = code("xrReleaseSwapchainImage", r);
    }
    if (!ok) {
        fns.Destroy(chain);
        return XR_NULL_HANDLE;
    }
    return chain;
}

} // namespace vrknob::xrlayer
