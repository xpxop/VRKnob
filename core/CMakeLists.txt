# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Sim-independent core. Must never include XPLM headers so it stays unit-testable on the host.
include(FetchContent)
# JSON for settings and per-aircraft profiles (header-only; used only inside core .cpp files).
FetchContent_Declare(nlohmann_json
    URL https://github.com/nlohmann/json/releases/download/v3.11.3/json.tar.xz
    URL_HASH SHA256=d6c65aca6b1ed68e7a182f4757257b107ae403032760ed6ef121c9d55e81757d
    DOWNLOAD_EXTRACT_TIMESTAMP TRUE
    SYSTEM)
set(JSON_Install OFF CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(nlohmann_json)

configure_file(include/vrknob/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/vrknob/version.h" @ONLY)

add_library(vrknob_core STATIC
    src/version.cpp
    src/obj8.cpp
    src/acf.cpp
    src/paths.cpp
    src/aircraft.cpp
    src/frames.cpp
    src/obj_writer.cpp
    src/highlight.cpp
    src/raycast.cpp
    src/cockpit.cpp
    src/resolver.cpp
    src/actuator.cpp
    src/lock.cpp
    src/profile.cpp
    src/settings_io.cpp
    src/settings_ui.cpp
    src/control_editor.cpp
    src/groups.cpp
    src/encoder.cpp
    src/vrconfig.cpp
    src/axis.cpp
    src/snapshot.cpp
    src/xr_mapping.cpp
    src/eye_gaze.cpp)
add_library(vrknob::core ALIAS vrknob_core)

target_include_directories(vrknob_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
target_link_libraries(vrknob_core PRIVATE nlohmann_json::nlohmann_json)
set_target_properties(vrknob_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
vrknob_set_warnings(vrknob_core)
