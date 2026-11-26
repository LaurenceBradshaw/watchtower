cmake_minimum_required(VERSION 3.24)

project(watchtower VERSION 0.1.0 LANGUAGES CXX)

# Tests default on only when Watchtower is the project being built, not when another project pulls it
# in with add_subdirectory or FetchContent. Everything below that touches flags is likewise scoped to
# Watchtower's own targets, so a consumer never inherits our warnings, sanitizers or -fno-exceptions.
option(WATCHTOWER_TESTS      "Build the unit tests"                 ${PROJECT_IS_TOP_LEVEL})
option(WATCHTOWER_WERROR     "Treat compiler warnings as errors"    OFF)
option(WATCHTOWER_EXCEPTIONS "Build with C++ exceptions enabled"    ON)
set(WATCHTOWER_SANITIZE "" CACHE STRING "Sanitizers: address,undefined or thread; empty for none")

if(MSVC)
    message(FATAL_ERROR "MSVC is not supported yet: Windows support is milestone M6 (docs/watchtower.md §23).")
endif()

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    # Each preset has its own build/<preset>/bin, so a sanitized build never overwrites the Debug one.
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# Shared compile/link settings for Watchtower's own targets. Linked PRIVATE to the library (behind
# BUILD_INTERFACE, so it is never exported) and to the test executables. Sanitizer flags must match at
# compile and link time, which is why they live here rather than in CMAKE_CXX_FLAGS.
add_library(watchtower_options INTERFACE)

target_compile_options(watchtower_options INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wconversion
    -Wsign-conversion
    $<$<BOOL:${WATCHTOWER_WERROR}>:-Werror>
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:-fno-exceptions>
)

# A misused standard container aborts in a Debug build rather than being undefined behaviour that only
# the sanitizer build sees.
target_compile_definitions(watchtower_options INTERFACE $<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>)

if(WATCHTOWER_SANITIZE)
    target_compile_options(watchtower_options INTERFACE -fsanitize=${WATCHTOWER_SANITIZE} -fno-omit-frame-pointer)
    target_link_options(watchtower_options INTERFACE -fsanitize=${WATCHTOWER_SANITIZE})
endif()

if(WATCHTOWER_TESTS)
    enable_testing()
endif()

# One directory per target (docs/watchtower.md §22.1). scheduler/ joins in M3.
add_subdirectory(core)
