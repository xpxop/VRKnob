// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// VRKnob_record.exe: the recording test (recorder.h) on SimConnect. Runs beside MSFS 2024 on the
// same PC. SimConnect.dll comes from the user's MSFS SDK and is loaded at run time.

#include "recorder.h"

// clang-format off: SimConnect.h needs the Windows types
#include <windows.h>
#include <SimConnect.h>
// clang-format on

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <format>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mutex>
#include <thread>

using namespace vrknob::msfs;
namespace fs = std::filesystem;

namespace {

fs::path exe_dir() {
    wchar_t buf[MAX_PATH * 4];
    const DWORD n = GetModuleFileNameW(nullptr, buf, static_cast<DWORD>(std::size(buf)));
    return fs::path(std::wstring(buf, n)).parent_path();
}

std::string bounded(const char* s, std::size_t max) {
    return {s, strnlen(s, max)};
}

class WinHost : public Host {
  public:
    explicit WinHost(const fs::path& log) : file_(log, std::ios::binary) {
        // getline can't be interrupted; the thread ends with the process.
        std::thread([this] {
            std::string l;
            while (std::getline(std::cin, l)) {
                const std::lock_guard lock(mu_);
                lines_.push_back(l);
            }
        }).detach();
    }
    double now() override {
        return std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
    }
    void sleep(double s) override { std::this_thread::sleep_for(std::chrono::duration<double>(s)); }
    std::optional<std::string> line() override {
        const std::lock_guard lock(mu_);
        if (lines_.empty()) return std::nullopt;
        std::string l = std::move(lines_.front());
        lines_.pop_front();
        return l;
    }
    void print(const std::string& text) override {
        std::printf("%s\n", text.c_str());
        std::fflush(stdout);
        log(text);
    }
    void log(const std::string& text) override {
        file_ << std::format("{:8.2f} {}\r\n", now(), text) << std::flush;
    }

  private:
    std::ofstream file_;
    std::mutex mu_;
    std::deque<std::string> lines_;
    std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
};

/// The SimConnect functions used, taken from the DLL.
struct Api {
#define VRKNOB_FN(name) decltype(&::SimConnect_##name) name = nullptr;
#define VRKNOB_FNS                                                                                 \
    VRKNOB_FN(Open)                                                                                \
    VRKNOB_FN(Close)                                                                               \
    VRKNOB_FN(GetNextDispatch)                                                                     \
    VRKNOB_FN(GetLastSentPacketID)                                                                 \
    VRKNOB_FN(AddToDataDefinition)                                                                 \
    VRKNOB_FN(RequestDataOnSimObject)                                                              \
    VRKNOB_FN(SetDataOnSimObject)                                                                  \
    VRKNOB_FN(EnumerateInputEvents)                                                                \
    VRKNOB_FN(EnumerateInputEventParams)                                                           \
    VRKNOB_FN(GetInputEvent)                                                                       \
    VRKNOB_FN(SetInputEvent)                                                                       \
    VRKNOB_FN(SubscribeInputEvent)
    VRKNOB_FNS
#undef VRKNOB_FN

    /// Empty = fine, else what is missing.
    std::string load(const fs::path& dll) {
        const HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!m) return std::format("Windows error {}", GetLastError());
#define VRKNOB_FN(name)                                                                            \
    name = reinterpret_cast<decltype(name)>(                                                       \
        reinterpret_cast<void*>(GetProcAddress(m, "SimConnect_" #name)));                          \
    if (!name) return "SimConnect_" #name " is missing (an older SimConnect.dll?)";
        VRKNOB_FNS
#undef VRKNOB_FN
        return {};
    }
};

constexpr DWORD kListRequest = 1;
constexpr DWORD kTitle = 2;          ///< data definition and request
constexpr DWORD kVarBase = 100;      ///< definitions and requests of variables: 100 + index
constexpr DWORD kValueBase = 100000; ///< requests of input event values: 100000 + id

class SimConnectSim : public Sim {
  public:
    SimConnectSim(const Api& api, HANDLE h, Host& host) : api_(api), h_(h), host_(host) {
        sent(api_.AddToDataDefinition(h_, kTitle, "TITLE", nullptr, SIMCONNECT_DATATYPE_STRING256,
                                      0, SIMCONNECT_UNUSED),
             "reading the aircraft title");
        sent(api_.RequestDataOnSimObject(h_, kTitle, kTitle, SIMCONNECT_OBJECT_ID_USER_AIRCRAFT,
                                         SIMCONNECT_PERIOD_SECOND,
                                         SIMCONNECT_DATA_REQUEST_FLAG_CHANGED, 0, 0, 0),
             "requesting the aircraft title");
    }
    ~SimConnectSim() override { api_.Close(h_); }

    void list_events() override {
        entries_ = 0;
        sent(api_.EnumerateInputEvents(h_, kListRequest), "listing the input events");
    }
    void subscribe_all() override {
        sent(api_.SubscribeInputEvent(h_, 0), "subscribing to all input events");
    }
    void request_params(std::uint64_t hash) override {
        sent(api_.EnumerateInputEventParams(h_, hash), std::format("parameters of {}", hash));
    }
    void request_value(std::uint64_t hash, unsigned id) override {
        sent(api_.GetInputEvent(h_, kValueBase + id, hash), std::format("value of {}", hash));
    }
    void set_event(std::uint64_t hash, double value) override {
        sent(api_.SetInputEvent(h_, hash, sizeof value, &value), std::format("setting {}", hash));
    }
    void watch_var(unsigned index, const std::string& name) override {
        const DWORD id = kVarBase + index;
        sent(api_.AddToDataDefinition(h_, id, name.c_str(), "number", SIMCONNECT_DATATYPE_FLOAT64,
                                      0, SIMCONNECT_UNUSED),
             "defining " + name);
        sent(api_.RequestDataOnSimObject(h_, id, id, SIMCONNECT_OBJECT_ID_USER_AIRCRAFT,
                                         SIMCONNECT_PERIOD_VISUAL_FRAME,
                                         SIMCONNECT_DATA_REQUEST_FLAG_CHANGED, 0, 0, 0),
             "watching " + name);
    }
    void set_var(unsigned index, double value) override {
        sent(api_.SetDataOnSimObject(h_, kVarBase + index, SIMCONNECT_OBJECT_ID_USER_AIRCRAFT,
                                     SIMCONNECT_DATA_SET_FLAG_DEFAULT, 0, sizeof value, &value),
             std::format("setting variable {}", index));
    }

    void poll(std::vector<SimMsg>& out) override {
        SIMCONNECT_RECV* data = nullptr;
        DWORD size = 0;
        // GetNextDispatch fails when nothing is waiting; a closed connection is noticed by the
        // Quit message or by failing calls (sent()).
        while (SUCCEEDED(api_.GetNextDispatch(h_, &data, &size)) && data)
            translate(*data, size, out);
        if (failed_ >= 20) {
            SimMsg m;
            m.kind = SimMsg::Kind::Quit;
            out.push_back(m);
        }
    }

  private:
    /// Remembers what a call was for, so an exception can name it.
    void sent(HRESULT hr, std::string what) {
        if (FAILED(hr)) {
            ++failed_;
            host_.log(std::format("SimConnect call failed ({:08x}): {}", static_cast<unsigned>(hr),
                                  what));
            return;
        }
        failed_ = 0;
        DWORD id = 0;
        if (SUCCEEDED(api_.GetLastSentPacketID(h_, &id))) calls_.emplace_back(id, std::move(what));
        if (calls_.size() > 5000) calls_.pop_front();
    }

    /// Where the data of a record starts, in bytes.
    static std::size_t offset(const SIMCONNECT_RECV& r, const void* at) {
        return static_cast<std::size_t>(static_cast<const char*>(at) -
                                        reinterpret_cast<const char*>(&r));
    }

    /// Double or string at the end of a record.
    static void value(const SIMCONNECT_RECV& r, DWORD size, const void* at,
                      SIMCONNECT_INPUT_EVENT_TYPE type, SimMsg& m) {
        const auto* begin = reinterpret_cast<const char*>(&r);
        const auto* p = static_cast<const char*>(at);
        const std::size_t left =
            size - std::min<std::size_t>(size, static_cast<std::size_t>(p - begin));
        m.is_text = type == SIMCONNECT_INPUT_EVENT_TYPE_STRING;
        if (m.is_text)
            m.text = bounded(p, left);
        else if (left >= sizeof(double))
            std::memcpy(&m.value, p, sizeof(double));
        else if (left >= sizeof(float)) {
            float f = 0;
            std::memcpy(&f, p, sizeof f);
            m.value = f;
        }
    }

    void translate(const SIMCONNECT_RECV& r, DWORD size, std::vector<SimMsg>& out) {
        using K = SimMsg::Kind;
        SimMsg m;
        switch (r.dwID) {
        case SIMCONNECT_RECV_ID_OPEN: {
            const auto& o = static_cast<const SIMCONNECT_RECV_OPEN&>(r);
            host_.print(std::format("Connected to {} {}.{} (build {}.{}), SimConnect {}.{}",
                                    bounded(o.szApplicationName, sizeof o.szApplicationName),
                                    o.dwApplicationVersionMajor, o.dwApplicationVersionMinor,
                                    o.dwApplicationBuildMajor, o.dwApplicationBuildMinor,
                                    o.dwSimConnectVersionMajor, o.dwSimConnectVersionMinor));
            return;
        }
        case SIMCONNECT_RECV_ID_QUIT:
            m.kind = K::Quit;
            break;
        case SIMCONNECT_RECV_ID_EXCEPTION: {
            const auto& e = static_cast<const SIMCONNECT_RECV_EXCEPTION&>(r);
            m.kind = K::Exception;
            m.text = std::format("exception {} (parameter {})", e.dwException, e.dwIndex);
            for (auto it = calls_.rbegin(); it != calls_.rend(); ++it)
                if (it->first == e.dwSendID) {
                    m.text += " while " + it->second;
                    break;
                }
            break;
        }
        case SIMCONNECT_RECV_ID_ENUMERATE_INPUT_EVENTS: {
            const auto& l = static_cast<const SIMCONNECT_RECV_ENUMERATE_INPUT_EVENTS&>(r);
            const std::size_t head = offset(r, &l.rgData);
            const std::size_t fit =
                size > head ? (size - head) / sizeof(SIMCONNECT_INPUT_EVENT_DESCRIPTOR) : 0;
            if (fit < l.dwArraySize)
                host_.log(std::format("list part {}: {} entries announced, {} fit in {} bytes",
                                      l.dwEntryNumber, l.dwArraySize, fit, size));
            for (std::size_t i = 0; i < std::min<std::size_t>(fit, l.dwArraySize); ++i) {
                SIMCONNECT_INPUT_EVENT_DESCRIPTOR d;
                std::memcpy(&d, reinterpret_cast<const char*>(&r) + head + i * sizeof d, sizeof d);
                SimMsg e;
                e.kind = K::Listed;
                e.hash = d.Hash;
                e.text = bounded(d.Name, sizeof d.Name);
                e.is_text = d.eType == SIMCONNECT_INPUT_EVENT_TYPE_STRING;
                out.push_back(std::move(e));
            }
            if (++entries_ < l.dwOutOf) return;
            m.kind = K::ListEnd;
            break;
        }
        case SIMCONNECT_RECV_ID_ENUMERATE_INPUT_EVENT_PARAMS: {
            const auto& p = static_cast<const SIMCONNECT_RECV_ENUMERATE_INPUT_EVENT_PARAMS&>(r);
            const std::size_t head = offset(r, &p.Value);
            m.kind = K::Params;
            m.hash = p.Hash;
            m.text = bounded(p.Value,
                             size > head ? std::min<std::size_t>(size - head, sizeof p.Value) : 0);
            break;
        }
        case SIMCONNECT_RECV_ID_SUBSCRIBE_INPUT_EVENT: {
            const auto& s = static_cast<const SIMCONNECT_RECV_SUBSCRIBE_INPUT_EVENT&>(r);
            m.kind = K::Changed;
            m.hash = s.Hash;
            value(r, size, &s.Value, s.eType, m);
            break;
        }
        case SIMCONNECT_RECV_ID_GET_INPUT_EVENT: {
            const auto& g = static_cast<const SIMCONNECT_RECV_GET_INPUT_EVENT&>(r);
            m.kind = K::Value;
            m.id = g.dwRequestID - kValueBase;
            value(r, size, &g.Value, g.eType, m);
            break;
        }
        case SIMCONNECT_RECV_ID_SIMOBJECT_DATA: {
            const auto& d = static_cast<const SIMCONNECT_RECV_SIMOBJECT_DATA&>(r);
            const std::size_t head = offset(r, &d.dwData);
            const std::size_t left = size > head ? size - head : 0;
            const auto* p = reinterpret_cast<const char*>(&r) + head;
            if (d.dwRequestID == kTitle) {
                m.kind = K::Title;
                m.text = bounded(p, std::min<std::size_t>(left, 256));
            } else if (d.dwRequestID >= kVarBase && left >= sizeof(double)) {
                m.kind = K::Var;
                m.id = d.dwRequestID - kVarBase;
                std::memcpy(&m.value, p, sizeof(double));
            } else {
                return;
            }
            break;
        }
        default:
            return;
        }
        out.push_back(std::move(m));
    }

    const Api& api_;
    HANDLE h_;
    Host& host_;
    std::deque<std::pair<DWORD, std::string>> calls_;
    DWORD entries_ = 0;
    int failed_ = 0;
};

/// Next to the program first, then where the MSFS 2024 SDK usually is.
std::vector<fs::path> dll_places(const fs::path& dir) {
    std::vector<fs::path> places{dir / "SimConnect.dll"};
    for (const wchar_t* var : {L"MSFS2024_SDK", L"MSFS_SDK"}) {
        wchar_t buf[MAX_PATH * 2];
        const DWORD n = GetEnvironmentVariableW(var, buf, static_cast<DWORD>(std::size(buf)));
        if (n > 0 && n < std::size(buf))
            places.push_back(fs::path(buf) / "SimConnect SDK" / "lib" / "SimConnect.dll");
    }
    places.emplace_back("C:/MSFS 2024 SDK/SimConnect SDK/lib/SimConnect.dll");
    return places;
}

/// `file`: the text file with the test, next to the program; the log gets its name.
int run(const std::string& file) {
    const fs::path dir = exe_dir();
    const fs::path test = dir / fs::path(file).filename();
    const fs::path log = fs::path(test).replace_extension(".log");
    WinHost host(log);
    host.print("VRKnob recording test for MSFS 2024: " + test.filename().string());
    host.print("");

    Api api;
    bool loaded = false;
    for (const fs::path& p : dll_places(dir)) {
        std::error_code ec;
        if (!fs::exists(p, ec)) continue;
        const std::string problem = api.load(p);
        if (problem.empty()) {
            host.log("using " + p.string());
            loaded = true;
            break;
        }
        host.print(p.string() + ": " + problem);
    }
    if (!loaded) {
        host.print("SimConnect.dll not found. Copy it from the MSFS 2024 SDK "
                   "(SimConnect SDK\\lib) next to this program.");
        return 1;
    }

    std::ifstream in(test, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const RecordConfig config = parse_record_config(text);
    if (config.controls.empty() && config.tests.empty())
        host.print("The file has no controls (or is missing); you can type names yourself.");

    HANDLE h = nullptr;
    HRESULT hr = E_FAIL;
    bool told = false;
    while (FAILED(hr = api.Open(&h, "VRKnob recording test", nullptr, 0, nullptr,
                                SIMCONNECT_OPEN_CONFIGINDEX_LOCAL))) {
        if (!told) host.print("Waiting for MSFS 2024 (start it now if it isn't running) ...");
        told = true;
        host.sleep(2);
    }
    SimConnectSim sim(api, h, host);
    const int rc = run_recording(sim, host, config);
    host.print("");
    host.print("Saved in " + log.string());
    return rc;
}

} // namespace

int main(int argc, char** argv) {
    int rc = 1;
    try {
        rc = run(argc > 1 ? argv[1] : "VRKnob_record.txt");
    } catch (const std::exception& e) {
        std::printf("Error: %s\n", e.what());
    }
    std::printf("You can close this window.\n");
    std::fflush(stdout);
    // Started by a double click, the window would vanish with the result.
    Sleep(INFINITE);
    return rc;
}
