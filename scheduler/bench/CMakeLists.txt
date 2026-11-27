# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

add_executable(watchtower_scheduler_bench bench.cpp)
target_link_libraries(watchtower_scheduler_bench PRIVATE watchtower::scheduler watchtower_options)
