# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

add_executable(watchtower_core_bench bench.cpp)
target_link_libraries(watchtower_core_bench PRIVATE watchtower::core watchtower_options)
