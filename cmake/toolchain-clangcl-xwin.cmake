# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Cross-compile Windows x64 (MSVC ABI) from Linux with clang-cl + lld-link
# against the MSVC CRT / Windows SDK downloaded by xwin:
#   xwin --accept-license splat --output ~/.xwin
#
# Override the LLVM suffix or xwin location with -DLLVM_SUFFIX=-20 / -DXWIN_DIR=...
# (the MSVC STL shipped by current xwin requires clang >= 19).

set(CMAKE_SYSTEM_NAME Windows)
set(CMAKE_SYSTEM_VERSION 10.0)
set(CMAKE_SYSTEM_PROCESSOR AMD64)

if(NOT DEFINED LLVM_SUFFIX)
    set(LLVM_SUFFIX "-20")
endif()
if(NOT DEFINED XWIN_DIR)
    set(XWIN_DIR "$ENV{HOME}/.xwin")
endif()
# Make these visible inside try_compile() projects too.
list(APPEND CMAKE_TRY_COMPILE_PLATFORM_VARIABLES LLVM_SUFFIX XWIN_DIR)

set(CMAKE_C_COMPILER   "clang-cl${LLVM_SUFFIX}")
set(CMAKE_CXX_COMPILER "clang-cl${LLVM_SUFFIX}")
set(CMAKE_LINKER       "lld-link${LLVM_SUFFIX}")
set(CMAKE_AR           "llvm-lib${LLVM_SUFFIX}")
set(CMAKE_RC_COMPILER  "llvm-rc${LLVM_SUFFIX}")
set(CMAKE_MT           "llvm-mt${LLVM_SUFFIX}")

set(CMAKE_C_COMPILER_TARGET   x86_64-pc-windows-msvc)
set(CMAKE_CXX_COMPILER_TARGET x86_64-pc-windows-msvc)

if(NOT EXISTS "${XWIN_DIR}/crt/include/yvals_core.h")
    message(FATAL_ERROR "xwin output not found at XWIN_DIR='${XWIN_DIR}'")
endif()

# CRT + Windows SDK headers as system includes (-imsvc keeps their warnings quiet).
set(_xwin_inc
    "-imsvc ${XWIN_DIR}/crt/include"
    "-imsvc ${XWIN_DIR}/sdk/include/ucrt"
    "-imsvc ${XWIN_DIR}/sdk/include/um"
    "-imsvc ${XWIN_DIR}/sdk/include/shared")
list(JOIN _xwin_inc " " _xwin_inc)
set(CMAKE_C_FLAGS_INIT   "${_xwin_inc}")
set(CMAKE_CXX_FLAGS_INIT "${_xwin_inc} /EHsc")

set(_xwin_lib
    "/libpath:${XWIN_DIR}/crt/lib/x86_64"
    "/libpath:${XWIN_DIR}/sdk/lib/um/x86_64"
    "/libpath:${XWIN_DIR}/sdk/lib/ucrt/x86_64")
list(JOIN _xwin_lib " " _xwin_lib)
set(CMAKE_EXE_LINKER_FLAGS_INIT    "${_xwin_lib}")
set(CMAKE_SHARED_LINKER_FLAGS_INIT "${_xwin_lib}")
set(CMAKE_MODULE_LINKER_FLAGS_INIT "${_xwin_lib}")

# Dynamic CRT (/MD), as Laminar recommends for plugins, and /Z7 debug info so
# lld-link can emit a PDB even for release builds.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
set(CMAKE_MSVC_DEBUG_INFORMATION_FORMAT "Embedded")

set(CMAKE_FIND_ROOT_PATH "${XWIN_DIR}")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
