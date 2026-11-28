# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

cmake_minimum_required(VERSION 3.24)

project(watchtower VERSION 1.0.0 LANGUAGES CXX)

option(WATCHTOWER_TESTS      "Build the unit tests"                 ${PROJECT_IS_TOP_LEVEL})
option(WATCHTOWER_WERROR     "Treat compiler warnings as errors"    OFF)
option(WATCHTOWER_EXCEPTIONS "Build with C++ exceptions enabled"    ON)
option(WATCHTOWER_INSTALL    "Generate install rules"               ${PROJECT_IS_TOP_LEVEL})
set(WATCHTOWER_SANITIZE "" CACHE STRING "Sanitizers: address,undefined or thread; empty for none")

if(MSVC)
    message(FATAL_ERROR "MSVC is not supported yet: Windows support is milestone M6 (docs/watchtower.md section 23).")
endif()

if(PROJECT_IS_TOP_LEVEL)
    set(CMAKE_CXX_EXTENSIONS OFF)
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
endif()

# Private to watchtower's own targets; never exported to consumers.
add_library(watchtower_options INTERFACE)

target_compile_options(watchtower_options INTERFACE
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wconversion
    -Wsign-conversion
    -Wold-style-cast
    -Wnon-virtual-dtor
    -Woverloaded-virtual
    -Wcast-qual
    -Wnull-dereference
    $<$<CXX_COMPILER_ID:GNU>:-Wuseless-cast -Wduplicated-cond -Wduplicated-branches -Wlogical-op>
    $<$<BOOL:${WATCHTOWER_WERROR}>:-Werror>
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:-fno-exceptions>
)

# each is ignored by the other standard library
target_compile_definitions(watchtower_options INTERFACE
    $<$<CONFIG:Debug>:_GLIBCXX_ASSERTIONS>
    $<$<CONFIG:Debug>:_LIBCPP_HARDENING_MODE=_LIBCPP_HARDENING_MODE_DEBUG>
)

if(WATCHTOWER_SANITIZE)
    target_compile_options(watchtower_options INTERFACE -fsanitize=${WATCHTOWER_SANITIZE} -fno-omit-frame-pointer)
    target_link_options(watchtower_options INTERFACE -fsanitize=${WATCHTOWER_SANITIZE})
endif()

if(WATCHTOWER_TESTS)
    enable_testing()
endif()

add_subdirectory(core)
add_subdirectory(scheduler)
add_subdirectory(json)

# ABI compatibility holds across patch releases only, so each minor version is its own soname (D24)
set_target_properties(watchtower_core watchtower_scheduler watchtower_json PROPERTIES
    VERSION   ${PROJECT_VERSION}
    SOVERSION ${PROJECT_VERSION_MAJOR}.${PROJECT_VERSION_MINOR}
)

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(examples)
endif()

if(WATCHTOWER_INSTALL)
    include(GNUInstallDirs)
    include(CMakePackageConfigHelpers)
    set(watchtower_config_dir ${CMAKE_INSTALL_LIBDIR}/cmake/watchtower)

    install(TARGETS watchtower_core watchtower_scheduler watchtower_json EXPORT watchtower-targets FILE_SET HEADERS)
    install(EXPORT watchtower-targets NAMESPACE watchtower:: DESTINATION ${watchtower_config_dir})

    # source compatibility holds across a major version (D24)
    write_basic_package_version_file(
        ${CMAKE_CURRENT_BINARY_DIR}/watchtower-config-version.cmake
        COMPATIBILITY SameMajorVersion
    )
    install(FILES
        cmake/watchtower-config.cmake
        ${CMAKE_CURRENT_BINARY_DIR}/watchtower-config-version.cmake
        DESTINATION ${watchtower_config_dir}
    )
    install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/doc/watchtower)
endif()
