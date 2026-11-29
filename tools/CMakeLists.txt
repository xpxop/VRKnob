# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Developer tools (host only).
add_executable(obj8dump obj8dump/main.cpp)
target_link_libraries(obj8dump PRIVATE vrknob::core)
vrknob_set_warnings(obj8dump)
