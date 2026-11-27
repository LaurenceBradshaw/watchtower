# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

# Observers built only inside Watchtower's own tree (D23).
add_library(integrations STATIC json_lines.cpp threshold.cpp)
target_include_directories(integrations PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(integrations PUBLIC cxx_std_20)
target_link_libraries(integrations PUBLIC watchtower::json PRIVATE watchtower_options)
target_compile_options(integrations PRIVATE -Werror)

add_executable(integrations_example main.cpp)
target_link_libraries(integrations_example PRIVATE integrations watchtower_options)
target_compile_options(integrations_example PRIVATE -Werror)

if(WATCHTOWER_TESTS)
    add_subdirectory(test)
endif()
