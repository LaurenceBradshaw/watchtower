# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

cmake_minimum_required(VERSION 3.24)
project(watchtower_example_warehouse LANGUAGES CXX)

# Standalone: pull Watchtower in from the repository root.
if(NOT TARGET watchtower::core)
    add_subdirectory(${CMAKE_CURRENT_SOURCE_DIR}/../.. ${CMAKE_BINARY_DIR}/watchtower EXCLUDE_FROM_ALL)
endif()

find_package(Threads REQUIRED)

add_executable(warehouse
    main.cpp
    fulfilment.cpp
    health_monitor.cpp
    inventory.cpp
    orders.cpp
    reconciliation.cpp
)
target_compile_features(warehouse PRIVATE cxx_std_20)
target_link_libraries(warehouse PRIVATE watchtower::core watchtower::scheduler Threads::Threads)

# Inside Watchtower's own build, hold the example to the project warning set.
if(NOT PROJECT_IS_TOP_LEVEL)
    target_link_libraries(warehouse PRIVATE watchtower_options)
    target_compile_options(warehouse PRIVATE -Werror)
endif()
