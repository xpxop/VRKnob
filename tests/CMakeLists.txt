# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
include(FetchContent)
FetchContent_Declare(doctest
    GIT_REPOSITORY https://github.com/doctest/doctest.git
    GIT_TAG        v2.4.12
    GIT_SHALLOW    TRUE
    SYSTEM)
set(DOCTEST_NO_INSTALL ON CACHE BOOL "" FORCE)
FetchContent_MakeAvailable(doctest)

add_executable(vrknob_tests
    test_main.cpp
    test_eye_gaze.cpp
    test_version.cpp
    test_math.cpp
    test_obj8.cpp
    test_acf.cpp
    test_c172.cpp
    test_frames.cpp
    test_obj_writer.cpp
    test_raycast.cpp
    test_resolver.cpp
    test_c172_gaze.cpp
    test_lock.cpp
    test_actuator.cpp
    test_profile.cpp
    test_encoder.cpp
    test_dynamic.cpp
    test_m2d.cpp
    test_axis.cpp
    test_settings_ui.cpp
    test_control_editor.cpp
    test_groups.cpp
    test_snapshot.cpp
    test_xr.cpp
    test_xr_layer.cpp
    test_msfs_recorder.cpp)
target_link_libraries(vrknob_tests PRIVATE vrknob::core vrknob_xrlayer_logic vrknob_msfs_logic doctest::doctest)
vrknob_set_warnings(vrknob_tests)

# Tests that need the (gitignored) Laminar aircraft files read them from here and skip if absent.
target_compile_definitions(vrknob_tests PRIVATE
    VRKNOB_XP12_FILES_DIR="${PROJECT_SOURCE_DIR}/xp12_files"
    VRKNOB_MSFS_FILES_DIR="${PROJECT_SOURCE_DIR}/msfs/files"
    VRKNOB_FIXTURES_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
    VRKNOB_PROFILES_DIR="${PROJECT_SOURCE_DIR}/profiles/community")

include("${doctest_SOURCE_DIR}/scripts/cmake/doctest.cmake")
doctest_discover_tests(vrknob_tests)

# The OpenXR layer library, loaded by test_xr_layer.cpp against a fake runtime.
add_dependencies(vrknob_tests vrknob_xrlayer)
target_compile_definitions(vrknob_tests PRIVATE VRKNOB_XR_LAYER_PATH="$<TARGET_FILE:vrknob_xrlayer>")
target_link_libraries(vrknob_tests PRIVATE ${CMAKE_DL_LIBS})
