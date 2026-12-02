// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "xr_input.h"

#include <format>

#ifdef _WIN32
#include <windows.h>
#endif

namespace vrknob::xp {

#ifdef _WIN32
namespace {

std::wstring get_env(const wchar_t* name) {
    const DWORD n = GetEnvironmentVariableW(name, nullptr, 0);
    if (n == 0) return {};
    std::wstring v(n, L'\0');
    const DWORD got = GetEnvironmentVariableW(name, v.data(), n);
    v.resize(got);
    return v;
}

/// `list` with `item` in front (';'-separated, case-insensitive duplicate check).
std::wstring with_item(const std::wstring& list, const std::wstring& item, bool front) {
    std::size_t pos = 0;
    while (pos <= list.size()) {
        const std::size_t end = std::min(list.find(L';', pos), list.size());
        if (CompareStringOrdinal(list.data() + pos, static_cast<int>(end - pos), item.data(),
                                 static_cast<int>(item.size()), TRUE) == CSTR_EQUAL)
            return list;
        pos = end + 1;
    }
    if (list.empty()) return item;
    return front ? item + L";" + list : list + L";" + item;
}

} // namespace
#endif

std::string enable_xr_layer(const std::filesystem::path& plugin_dir, bool verbose, bool eye) {
#ifdef _WIN32
    const std::filesystem::path dir = plugin_dir / "openxr";
    std::error_code ec;
    if (!std::filesystem::exists(dir / "XR_APILAYER_VRKNOB_input.json", ec))
        return std::format("OpenXR layer: {} is missing (copy the whole VRKnob folder)",
                           (dir / "XR_APILAYER_VRKNOB_input.json").string());
    const std::wstring name(kXrLayerName, kXrLayerName + std::char_traits<char>::length(kXrLayerName));
    const std::wstring paths = with_item(get_env(L"XR_API_LAYER_PATH"), dir.wstring(), true);
    const std::wstring layers = with_item(get_env(L"XR_ENABLE_API_LAYERS"), name, false);
    if (!SetEnvironmentVariableW(L"XR_API_LAYER_PATH", paths.c_str()) ||
        !SetEnvironmentVariableW(L"XR_ENABLE_API_LAYERS", layers.c_str()))
        return "OpenXR layer: cannot set the OpenXR loader's environment variables";
    SetEnvironmentVariableW(L"VRKNOB_XR_VERBOSE", verbose ? L"1" : nullptr);
    SetEnvironmentVariableW(L"VRKNOB_XR_EYE", eye ? nullptr : L"0");
    if (GetModuleHandleW(L"openxr_loader.dll"))
        return "OpenXR layer: enabled, but X-Plane has loaded its OpenXR loader already; if the layer doesn't "
               "show up in VR, X-Plane created its OpenXR instance before VRKnob started";
    return std::format("OpenXR layer: enabled ({})", dir.string());
#else
    (void)plugin_dir;
    (void)verbose;
    (void)eye;
    return "OpenXR layer: Windows only";
#endif
}

bool XrInput::poll(XrBridgeState& out, float now) {
#ifdef _WIN32
    if (!fn_) {
        if (now < next_lookup_) return false;
        next_lookup_ = now + 1.0f;
        // Pinned: the OpenXR loader frees layer DLLs with their instance; the plugin keeps a
        // pointer into it.
        HMODULE m = nullptr;
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_PIN, kXrLayerDll, &m) || !m) return false;
        fn_ = reinterpret_cast<XrGetStateFn>(reinterpret_cast<void*>(GetProcAddress(m, kXrGetStateExport)));
        if (!fn_) return false;
        configure_ = reinterpret_cast<XrConfigureFn>(reinterpret_cast<void*>(GetProcAddress(m, kXrConfigureExport)));
        haptic_ = reinterpret_cast<XrHapticFn>(reinterpret_cast<void*>(GetProcAddress(m, kXrHapticExport)));
    }
    out = XrBridgeState{};
    return fn_(&out) != 0;
#else
    (void)out;
    (void)now;
    return false;
#endif
}

} // namespace vrknob::xp
