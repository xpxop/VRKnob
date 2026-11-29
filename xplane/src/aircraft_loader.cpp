// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "aircraft_loader.h"

namespace vrknob::xp {

void AircraftLoader::start(const std::filesystem::path& acf_path) {
    if (acf_path == current_) return; // already loaded or loading
    wait(); // never run two loads at once
    current_ = acf_path;
    future_ = std::async(std::launch::async, [acf_path] {
        const auto t0 = std::chrono::steady_clock::now();
        LoadResult r;
        r.acf_path = acf_path;
        auto model = std::make_shared<AircraftModel>();
        r.error = load_aircraft(acf_path, *model);
        r.model = std::move(model);
        r.duration = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0);
        return r;
    });
}

std::optional<LoadResult> AircraftLoader::poll() {
    if (!future_.valid()) return std::nullopt;
    if (future_.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return std::nullopt;
    return future_.get();
}

void AircraftLoader::wait() {
    if (future_.valid()) future_.wait();
}

} // namespace vrknob::xp
