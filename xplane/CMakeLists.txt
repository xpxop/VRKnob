# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# The X-Plane plugin: the only target allowed to include XPLM headers.
add_library(vrknob_xplane SHARED
    src/plugin.cpp
    src/log.cpp
    src/aircraft_loader.cpp
    src/headprobe.cpp
    src/controller.cpp
    src/settings_window.cpp
    src/editor_window.cpp
    src/list_window.cpp
    src/ui_draw.cpp
    src/clipboard.cpp
    src/xr_input.cpp
    src/xr_hands.cpp)

target_link_libraries(vrknob_xplane PRIVATE vrknob::core XPLM::SDK)

# Git commit of the build (version display: log, PluginAdmin, menu), refreshed at every build.
set(_git_info "${CMAKE_CURRENT_BINARY_DIR}/generated/vrknob_git.h")
add_custom_target(vrknob_git_info
    COMMAND "${CMAKE_COMMAND}" -DSRC=${PROJECT_SOURCE_DIR} -DOUT=${_git_info}
            -P "${PROJECT_SOURCE_DIR}/cmake/git_info.cmake"
    BYPRODUCTS "${_git_info}"
    COMMENT "VRKnob git info"
    VERBATIM)
add_dependencies(vrknob_xplane vrknob_git_info)
target_include_directories(vrknob_xplane PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
vrknob_set_warnings(vrknob_xplane)

# Fat-plugin layout (SDK 3.0+): VRKnob/<platform>_x64/VRKnob.xpl
set_target_properties(vrknob_xplane PROPERTIES
    OUTPUT_NAME "VRKnob"
    PREFIX ""
    SUFFIX ".xpl"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

# Release-type builds go straight into dist/; debug builds stay in the build tree.
if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
    set(_out "${VRKNOB_DIST_DIR}/${VRKNOB_PLATFORM_DIR}")
    set_target_properties(vrknob_xplane PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY "${_out}"   # Windows .xpl (DLL)
        LIBRARY_OUTPUT_DIRECTORY "${_out}"   # Linux .xpl (.so)
        PDB_OUTPUT_DIRECTORY     "${_out}")
endif()

if(WIN32)
    target_link_libraries(vrknob_xplane PRIVATE user32) # clipboard (Ctrl+V)
    target_compile_definitions(vrknob_xplane PRIVATE
        WIN32_LEAN_AND_MEAN NOMINMAX
        # Guard against older msvcp140.dll on the user's machine (STL 17.10+ constexpr mutex change).
        _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR)
    target_link_options(vrknob_xplane PRIVATE
        /DEBUG:FULL /OPT:REF /OPT:ICF /MANIFEST:NO
        "/PDB:$<TARGET_FILE_DIR:vrknob_xplane>/VRKnob.pdb")
    # Don't leave the import library next to the plugin.
    set_target_properties(vrknob_xplane PROPERTIES
        ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/implib")
elseif(UNIX AND NOT APPLE)
    target_link_options(vrknob_xplane PRIVATE
        "-Wl,--version-script=${CMAKE_CURRENT_SOURCE_DIR}/exports.map"
        -Wl,--no-undefined-version
        -static-libstdc++ -static-libgcc)
    set_property(TARGET vrknob_xplane APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/exports.map")
endif()
