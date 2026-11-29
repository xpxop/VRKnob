# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Common warning set, applied per target via vrknob_set_warnings(<target>).
function(vrknob_set_warnings target)
    if(MSVC)  # clang-cl
        target_compile_options(${target} PRIVATE /W4 -Wno-unused-parameter)
    else()
        target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic -Wshadow -Wconversion
                                                 -Wno-sign-conversion -Wno-unused-parameter)
    endif()
endfunction()
