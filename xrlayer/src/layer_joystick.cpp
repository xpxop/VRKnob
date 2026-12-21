// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
#include "layer_joystick.h"

#ifdef _WIN32

#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>

#include <dinput.h>

#include "layer_logic.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <set>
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
    bool have_state = false;
    BYTE buttons[128]{};
    unsigned hats[4]{};
    std::set<long> errors; ///< failure codes logged once each
};

BOOL CALLBACK enum_device(const DIDEVICEINSTANCEW* inst, void* ctx) {
    static_cast<std::vector<DIDEVICEINSTANCEW>*>(ctx)->push_back(*inst);
    return DIENUM_CONTINUE;
}

void log_error(Device& d, const char* what, HRESULT hr, JoyLogFn log) {
    if (!d.errors.insert(static_cast<long>(hr)).second) return;
    char line[400];
    std::snprintf(line, sizeof line, "joystick: '%s': %s failed (0x%08lx)", d.name.c_str(), what,
                  static_cast<unsigned long>(hr));
    log(line);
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
    if (!window) log("joystick: no hidden window; devices use the default cooperative level");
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
        if (FAILED(hr = d.dev->SetDataFormat(&c_dfDIJoystick2))) log_error(d, "SetDataFormat", hr, log);
        if (window && FAILED(hr = d.dev->SetCooperativeLevel(window, DISCL_BACKGROUND | DISCL_NONEXCLUSIVE)))
            log_error(d, "SetCooperativeLevel", hr, log);
        DIDEVCAPS caps{};
        caps.dwSize = sizeof caps;
        d.dev->GetCapabilities(&caps);
        hr = d.dev->Acquire();
        d.acquired = SUCCEEDED(hr);
        if (!d.acquired) log_error(d, "Acquire", hr, log);
        std::snprintf(line, sizeof line, "joystick: '%s' (%lu buttons, %lu hats)%s", d.name.c_str(),
                      static_cast<unsigned long>(caps.dwButtons), static_cast<unsigned long>(caps.dwPOVs),
                      d.acquired ? "" : ", not acquired yet");
        log(line);
        devices.push_back(std::move(d));
    }
    if (devices.empty()) log("joystick: no game controllers found");
    // The button state is polled every few ms: encoder pulses last 50 ms or more, so no edge is missed.
    while (!g_stop.load()) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) DispatchMessageW(&msg);
        for (Device& d : devices) {
            if (!d.acquired) {
                hr = d.dev->Acquire();
                d.acquired = SUCCEEDED(hr);
                if (!d.acquired) {
                    log_error(d, "Acquire", hr, log);
                    continue;
                }
            }
            d.dev->Poll();
            DIJOYSTATE2 st{};
            hr = d.dev->GetDeviceState(sizeof st, &st);
            if (FAILED(hr)) {
                log_error(d, "GetDeviceState", hr, log);
                if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED) d.acquired = false;
                continue;
            }
            if (!d.have_state) { // the state at the start isn't a press
                d.have_state = true;
                std::memcpy(d.buttons, st.rgbButtons, sizeof d.buttons);
                for (int h = 0; h < 4; ++h) d.hats[h] = joy_hat_directions(st.rgdwPOV[h]);
                char line[400];
                std::snprintf(line, sizeof line, "joystick: '%s' read", d.name.c_str());
                log(line);
                continue;
            }
            for (int b = 0; b < 128; ++b) {
                const bool now = (st.rgbButtons[b] & 0x80) != 0, was = (d.buttons[b] & 0x80) != 0;
                if (now != was) on_button(d.name, b + 1, now);
                d.buttons[b] = st.rgbButtons[b];
            }
            for (int h = 0; h < 4; ++h) {
                const unsigned dirs = joy_hat_directions(st.rgdwPOV[h]);
                for (int dir = 0; dir < 4; ++dir) {
                    const bool now = (dirs >> dir) & 1u, was = (d.hats[h] >> dir) & 1u;
                    if (now != was) on_button(d.name, joy_hat_button(h + 1, dir), now);
                }
                d.hats[h] = dirs;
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
