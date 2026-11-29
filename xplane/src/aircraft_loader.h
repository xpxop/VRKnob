// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#pragma once
// Loads the user's aircraft model (ACF + OBJ8 files) on a worker thread.
// Only file parsing runs off the main thread; no XPLM calls happen in the worker.

#include "vrknob/aircraft.h"

#include <chrono>
#include <filesystem>
#include <future>
#include <memory>
#include <optional>
#include <string>

namespace vrknob::xp {

struct LoadResult {
    std::filesystem::path acf_path;
    std::optional<std::string> error; ///< set if the .acf itself could not be loaded
    std::shared_ptr<const AircraftModel> model;
    std::chrono::milliseconds duration{0};
};

class AircraftLoader {
public:
    ~AircraftLoader() { wait(); }

    /// Starts loading `acf_path` unless that path is already loaded or loading.
    void start(const std::filesystem::path& acf_path);
    /// Returns the result once, when a load has finished (non-blocking).
    std::optional<LoadResult> poll();
    /// Blocks until a pending load is finished (used at plugin stop).
    void wait();
    [[nodiscard]] bool pending() const { return future_.valid(); }
    /// Forgets the current path so the next start() reloads (e.g. after PLANE_UNLOADED).
    void forget() { current_.clear(); }

private:
    std::filesystem::path current_;
    std::future<LoadResult> future_;
};

} // namespace vrknob::xp
