# SPDX-License-Identifier: MIT
# Copyright (c) 2026 xpxop
# Run at every build (cmake -P): writes OUT with the git commit of the source tree, e.g.
#   #define VRKNOB_GIT_DESCRIBE "4b03037-dirty" (tags excluded: the version is shown separately)
# configure_file only touches OUT when the text changes, so nothing rebuilds needlessly.
# Without git (or outside a repository) the commit is "".
set(_desc "")
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${SRC}" describe --always --dirty --abbrev=7 --exclude=*
                    OUTPUT_VARIABLE _desc OUTPUT_STRIP_TRAILING_WHITESPACE
                    RESULT_VARIABLE _rc ERROR_QUIET)
    if(NOT _rc EQUAL 0)
        set(_desc "")
    endif()
endif()
file(WRITE "${OUT}.tmp" "#pragma once\n#define VRKNOB_GIT_DESCRIBE \"${_desc}\"\n")
configure_file("${OUT}.tmp" "${OUT}" COPYONLY)
