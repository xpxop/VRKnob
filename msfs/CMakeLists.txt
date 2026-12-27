# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# MSFS 2024 tools (project_plan.md §8 M4b). The logic builds everywhere (unit tests); the programs
# need Windows and the SimConnect header of the MSFS 2024 SDK, which is not part of this repository:
#   cmake --preset windows-release -DSIMCONNECT_INCLUDE_DIR=<folder with SimConnect.h>
add_library(vrknob_msfs_logic STATIC src/recorder.cpp)
target_include_directories(vrknob_msfs_logic PUBLIC src)
vrknob_set_warnings(vrknob_msfs_logic)

set(SIMCONNECT_INCLUDE_DIR "" CACHE PATH "Folder with SimConnect.h (MSFS 2024 SDK)")
if(WIN32 AND EXISTS "${SIMCONNECT_INCLUDE_DIR}/SimConnect.h")
    add_executable(vrknob_record src/record_main.cpp)
    target_link_libraries(vrknob_record PRIVATE vrknob_msfs_logic)
    target_include_directories(vrknob_record SYSTEM PRIVATE "${SIMCONNECT_INCLUDE_DIR}")
    target_compile_definitions(vrknob_record PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    vrknob_set_warnings(vrknob_record)
    target_link_options(vrknob_record PRIVATE /PDBALTPATH:%_PDB%) # no build path in the program
    set(_msfs "${VRKNOB_DIST_DIR}/../VRKnob-MSFS")
    set_target_properties(vrknob_record PROPERTIES OUTPUT_NAME "VRKnob_record")
    add_custom_command(TARGET vrknob_record POST_BUILD
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_msfs}"
        COMMAND "${CMAKE_COMMAND}" -E copy_if_different "$<TARGET_FILE:vrknob_record>"
                "${CMAKE_CURRENT_SOURCE_DIR}/files/VRKnob_record.txt"
                "${CMAKE_CURRENT_SOURCE_DIR}/files/VRKnob_followup.txt" "${_msfs}/"
        VERBATIM)
elseif(WIN32)
    message(STATUS "SIMCONNECT_INCLUDE_DIR not set: VRKnob_record.exe (MSFS 2024) is not built")
endif()
