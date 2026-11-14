# Sim-independent core. Must never include XPLM headers so it stays unit-testable on the host.
configure_file(include/vrknob/version.h.in "${CMAKE_CURRENT_BINARY_DIR}/generated/vrknob/version.h" @ONLY)

add_library(vrknob_core STATIC
    src/version.cpp
    src/obj8.cpp
    src/acf.cpp
    src/paths.cpp
    src/aircraft.cpp
    src/frames.cpp
    src/obj_writer.cpp
    src/raycast.cpp
    src/cockpit.cpp
    src/resolver.cpp
    src/actuator.cpp
    src/lock.cpp)
add_library(vrknob::core ALIAS vrknob_core)

target_include_directories(vrknob_core PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/include"
    "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(vrknob_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
vrknob_set_warnings(vrknob_core)
