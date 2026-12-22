# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# VRKnob's OpenXR API layer (VRKnob_xr.dll): VR controller and eye gaze poses for the plugin.
# Standalone DLL: no XPLM, no core library; shares only the header vrknob/xr_bridge.h.
set(_oxr "${PROJECT_SOURCE_DIR}/third_party/openxr/include")

# Pure helpers, unit-tested on the host.
add_library(vrknob_xrlayer_logic STATIC src/layer_logic.cpp)
target_include_directories(vrknob_xrlayer_logic PUBLIC src "${PROJECT_SOURCE_DIR}/core/include")
target_include_directories(vrknob_xrlayer_logic SYSTEM PUBLIC "${_oxr}")
target_compile_definitions(vrknob_xrlayer_logic PUBLIC XR_NO_PROTOTYPES)
set_target_properties(vrknob_xrlayer_logic PROPERTIES POSITION_INDEPENDENT_CODE ON)
vrknob_set_warnings(vrknob_xrlayer_logic)

add_library(vrknob_xrlayer SHARED src/layer.cpp src/layer_input.cpp src/layer_eye.cpp src/layer_observe.cpp
    src/layer_joystick.cpp src/layer_cross.cpp)
target_link_libraries(vrknob_xrlayer PRIVATE vrknob_xrlayer_logic)
vrknob_set_warnings(vrknob_xrlayer)
set_target_properties(vrknob_xrlayer PROPERTIES
    OUTPUT_NAME "VRKnob_xr"
    PREFIX ""
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)

if(WIN32)
    target_compile_definitions(vrknob_xrlayer PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR
        _CRT_SECURE_NO_WARNINGS) # _wfopen, localtime (log under the layer lock), getenv (tests)
    target_link_libraries(vrknob_xrlayer PRIVATE advapi32 dinput8 dxguid user32) # MSFS role: registry, joysticks
    target_link_options(vrknob_xrlayer PRIVATE /DEBUG:FULL /OPT:REF /OPT:ICF /MANIFEST:NO
        "/PDB:$<TARGET_FILE_DIR:vrknob_xrlayer>/VRKnob_xr.pdb")
    set_target_properties(vrknob_xrlayer PROPERTIES ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/implib")
    # Release builds: dist/VRKnob/openxr/ = DLL + manifest (the plugin points the OpenXR loader there).
    if(NOT CMAKE_BUILD_TYPE STREQUAL "Debug")
        set(_out "${VRKNOB_DIST_DIR}/openxr")
        set_target_properties(vrknob_xrlayer PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${_out}" PDB_OUTPUT_DIRECTORY "${_out}")
        add_custom_command(TARGET vrknob_xrlayer POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/manifest/XR_APILAYER_VRKNOB_input.json" "${_out}/"
            VERBATIM)
        # MSFS 2024 test package (project_plan.md §8 M4): the same DLL under its own name and manifest,
        # so it never collides with the X-Plane plugin's copy. Not part of the X-Plane zip.
        set(_msfs "${VRKNOB_DIST_DIR}/../VRKnob-MSFS")
        add_custom_command(TARGET vrknob_xrlayer POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${_msfs}"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:vrknob_xrlayer>" "${_msfs}/VRKnob_msfs.dll"
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                    "${CMAKE_CURRENT_SOURCE_DIR}/manifest/XR_APILAYER_VRKNOB_msfs.json"
                    "${CMAKE_CURRENT_SOURCE_DIR}/manifest/VRKnob_msfs.txt" "${_msfs}/"
            VERBATIM)
    endif()
endif()
