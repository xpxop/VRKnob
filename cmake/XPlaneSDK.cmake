# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Imported target XPLM::SDK for the X-Plane plugin SDK.
#
# We only use APIs up to SDK 4.0 so the plugin loads on every X-Plane 12 build,
# even though the bundled SDK is 4.3.

set(XPSDK_ROOT "${PROJECT_SOURCE_DIR}/XPSDK430/SDK" CACHE PATH "X-Plane SDK root (contains CHeaders/ and Libraries/)")

if(NOT EXISTS "${XPSDK_ROOT}/CHeaders/XPLM/XPLMDefs.h")
    message(FATAL_ERROR "X-Plane SDK not found at XPSDK_ROOT='${XPSDK_ROOT}'")
endif()

add_library(XPLM::SDK INTERFACE IMPORTED)
target_include_directories(XPLM::SDK SYSTEM INTERFACE
    "${XPSDK_ROOT}/CHeaders/XPLM"
    "${XPSDK_ROOT}/CHeaders/Widgets")
target_compile_definitions(XPLM::SDK INTERFACE
    XPLM200=1 XPLM210=1 XPLM300=1 XPLM301=1 XPLM302=1 XPLM303=1 XPLM400=1)

if(WIN32)
    target_compile_definitions(XPLM::SDK INTERFACE IBM=1 APL=0 LIN=0)
    target_link_libraries(XPLM::SDK INTERFACE
        "${XPSDK_ROOT}/Libraries/Win/XPLM_64.lib"
        "${XPSDK_ROOT}/Libraries/Win/XPWidgets_64.lib")
    set(VRKNOB_PLATFORM_DIR "win_x64")
elseif(APPLE)
    target_compile_definitions(XPLM::SDK INTERFACE APL=1 IBM=0 LIN=0)
    target_link_libraries(XPLM::SDK INTERFACE
        "-F${XPSDK_ROOT}/Libraries/Mac" "-framework XPLM" "-framework XPWidgets")
    set(VRKNOB_PLATFORM_DIR "mac_x64")
else()
    # Linux: no import libraries; XPLM symbols are resolved by X-Plane at load time.
    target_compile_definitions(XPLM::SDK INTERFACE LIN=1 APL=0 IBM=0)
    set(VRKNOB_PLATFORM_DIR "lin_x64")
endif()
