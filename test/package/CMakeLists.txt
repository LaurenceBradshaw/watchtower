# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

# A consumer project for the packaging smoke tests (section 26.9, D23). Driven by smoke.sh.
cmake_minimum_required(VERSION 3.24)

project(watchtower_smoke LANGUAGES CXX)

set(WATCHTOWER_SMOKE_ROUTE   "find_package" CACHE STRING "find_package or fetch")
set(WATCHTOWER_SMOKE_VERSION "1.0"          CACHE STRING "Version asked of find_package")
set(WATCHTOWER_SMOKE_SOURCE  ""             CACHE PATH   "Watchtower's source tree, for the fetch route")

if(WATCHTOWER_SMOKE_ROUTE STREQUAL "find_package")
    find_package(watchtower ${WATCHTOWER_SMOKE_VERSION} REQUIRED)
elseif(WATCHTOWER_SMOKE_ROUTE STREQUAL "fetch")
    include(FetchContent)
    FetchContent_Declare(watchtower SOURCE_DIR "${WATCHTOWER_SMOKE_SOURCE}")
    FetchContent_MakeAvailable(watchtower)
else()
    message(FATAL_ERROR "unknown WATCHTOWER_SMOKE_ROUTE '${WATCHTOWER_SMOKE_ROUTE}'")
endif()

add_executable(smoke main.cpp)
target_compile_options(smoke PRIVATE -Wall -Wextra -Werror)
# not core: it must arrive through these
target_link_libraries(smoke PRIVATE watchtower::scheduler watchtower::json)
