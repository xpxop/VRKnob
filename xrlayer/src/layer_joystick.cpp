// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
#include "layer_joystick.h"

#ifdef _WIN32

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>

#include <dinput.h>

#include <atomic>
#include <cstdio>
#include <thread>
#include <vector>

namespace vrknob::xrlayer {

namespace {

std::thread g_thread;
std::atomic<bool> g_stop{false};

std::string narrow(const wchar_t* w) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return {};
    std::string s(static_cast<std::size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, -1, s.data(), n, nullptr, nullptr);
    return s;
}

struct Device {
    IDirectInputDevice8W* dev = nullptr;
    std::string name;
    bool acquired = false;
};

BOOL CALLBACK enum_device(const DIDEVICEINSTANCEW* inst, void* ctx) {
    static_cast<std::vector<DIDEVICEINSTANCEW>*>(ctx)->push_back(*inst);
    return DIENUM_CONTINUE;
}

void run(JoyButtonFn on_button, JoyLogFn log) {
    HMODULE module = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&joystick_start), &module);
    IDirectInput8W* di = nullptr;
    HRESULT hr = DirectInput8Create(module, DIRECTINPUT_VERSION, IID_IDirectInput8W, reinterpret_cast<void**>(&di),
                                    nullptr);
    if (FAILED(hr) || !di) {
        char line[96];
        std::snprintf(line, sizeof line, "joystick: DirectInput not available (0x%08lx); no joystick buttons",
                      static_cast<unsigned long>(hr));
        log(line);
        return;
    }
    // A hidden window of our own for the cooperative level (never shown, background access).
    HWND window = CreateWindowExW(0, L"STATIC", L"VRKnob joystick", WS_OVERLAPPED, 0, 0, 1, 1, nullptr, nullptr,
                                  module, nullptr);
    std::vector<DIDEVICEINSTANCEW> found;
    di->EnumDevices(DI8DEVCLASS_GAMECTRL, enum_device, &found, DIEDFL_ATTACHEDONLY);
    std::vector<Device> devices;
    for (const DIDEVICEINSTANCEW& inst : found) {
        Device d;
        d.name = narrow(inst.tszProductName);
        char line[400];
        if (FAILED(di->CreateDevice(inst.guidInstance, &d.dev, nullptr)) || !d.dev) {
            std::snprintf(line, sizeof line, "joystick: '%s' can't be opened", d.name.c_str());
            log(line);
            continue;
        }
        d.dev->SetDataFormat(&c_dfDIJoystick2);
        if (window) d.dev->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE);
        DIPROPDWORD buffer{};
        buffer.diph.dwSize = sizeof(DIPROPDWORD);
        buffer.diph.dwHeaderSize = sizeof(DIPROPHEADER);
        buffer.diph.dwHow = DIPH_DEVICE;
        buffer.dwData = 128;
        d.dev->SetProperty(DIPROP_BUFFERSIZE, &buffer.diph);
        DIDEVCAPS caps{};
        caps.dwSize = sizeof caps;
        d.dev->GetCapabilities(&caps);
        d.acquired = SUCCEEDED(d.dev->Acquire());
        std::snprintf(line, sizeof line, "joystick: '%s' (%lu buttons)%s", d.name.c_str(),
                      static_cast<unsigned long>(caps.dwButtons), d.acquired ? "" : ", not acquired yet");
        log(line);
        devices.push_back(std::move(d));
    }
    if (devices.empty()) log("joystick: no game controllers found");
    while (!g_stop.load()) {
        MSG msg;
        while (window && PeekMessageW(&msg, window, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        for (Device& d : devices) {
            if (!d.acquired) {
                d.acquired = SUCCEEDED(d.dev->Acquire());
                if (!d.acquired) continue;
            }
            d.dev->Poll();
            DIDEVICEOBJECTDATA data[64];
            DWORD n = 64;
            hr = d.dev->GetDeviceData(sizeof(DIDEVICEOBJECTDATA), data, &n, 0);
            if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) {
                d.acquired = false;
                continue;
            }
            if (FAILED(hr)) continue;
            for (DWORD i = 0; i < n; ++i) {
                const DWORD ofs = data[i].dwOfs;
                if (ofs >= DIJOFS_BUTTON0 && ofs < DIJOFS_BUTTON(128))
                    on_button(d.name, static_cast<int>(ofs - DIJOFS_BUTTON0) + 1, (data[i].dwData & 0x80) != 0);
            }
        }
        Sleep(4);
    }
    for (Device& d : devices) {
        d.dev->Unacquire();
        d.dev->Release();
    }
    if (window) DestroyWindow(window);
    di->Release();
}

} // namespace

void joystick_start(JoyButtonFn on_button, JoyLogFn log) {
    if (g_thread.joinable()) return;
    g_stop = false;
    g_thread = std::thread(run, on_button, log);
}

void joystick_stop() {
    if (!g_thread.joinable()) return;
    g_stop = true;
    g_thread.join();
}

} // namespace vrknob::xrlayer

#else

namespace vrknob::xrlayer {

void joystick_start(JoyButtonFn, JoyLogFn) {}
void joystick_stop() {}

} // namespace vrknob::xrlayer

#endif
