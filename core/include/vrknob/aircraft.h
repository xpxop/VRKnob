#pragma once
// Loads an aircraft: parses the .acf and every attached OBJ8 file.
// Pure file I/O + parsing; safe to run on a worker thread.

#include "vrknob/acf.h"
#include "vrknob/obj8.h"

#include <filesystem>
#include <string>
#include <vector>

namespace vrknob {

struct LoadedObject {
    AcfObject attachment;
    std::filesystem::path path; ///< resolved path on disk (empty if not found)
    Obj8 obj;
    std::string error;          ///< empty when loaded successfully
    [[nodiscard]] bool ok() const { return error.empty(); }
};

struct AircraftModel {
    std::filesystem::path acf_path;
    Acf acf;
    std::vector<LoadedObject> objects;

    /// Total manipulator definitions over all loaded objects.
    [[nodiscard]] std::size_t manipulator_count() const;
};

/// Loads the aircraft. Returns an error string if the .acf itself cannot be read or parsed;
/// per-object problems are recorded in LoadedObject::error instead.
std::optional<std::string> load_aircraft(const std::filesystem::path& acf_path, AircraftModel& out);

} // namespace vrknob
