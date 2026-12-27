# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
cmake_minimum_required(VERSION 3.28)

project(VRKnob
    VERSION 1.4.0
    DESCRIPTION "Look-and-turn VR knob control for X-Plane 12"
    LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

option(VRKNOB_BUILD_XPLANE "Build the X-Plane plugin" ON)
option(VRKNOB_BUILD_TESTS  "Build unit tests (host only)" OFF)
option(VRKNOB_BUILD_TOOLS  "Build developer tools (obj8dump, ...)" OFF)

set(VRKNOB_DIST_DIR "${PROJECT_SOURCE_DIR}/dist/VRKnob" CACHE PATH
    "Fat-plugin staging folder (copy this folder into X-Plane 12/Resources/plugins/)")

include(cmake/CompilerWarnings.cmake)

add_subdirectory(core)

if(VRKNOB_BUILD_XPLANE)
    include(cmake/XPlaneSDK.cmake)
    add_subdirectory(xplane)
endif()

# OpenXR API layer (VR controller / eye poses). Staged into dist/ on Windows only.
add_subdirectory(xrlayer)

# MSFS 2024 tools (recording test). Nothing of it goes into the X-Plane package.
add_subdirectory(msfs)

if(VRKNOB_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(VRKNOB_BUILD_TOOLS)
    add_subdirectory(tools)
endif()
