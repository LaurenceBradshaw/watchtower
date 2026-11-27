# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

find_package(doctest CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED) # parses the output in tests only

add_executable(integrations_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/../../../core/test/main.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/integrations_tests.cpp
)
target_compile_features(integrations_tests PRIVATE cxx_std_20)
target_compile_options(integrations_tests PRIVATE -Werror)
target_compile_definitions(integrations_tests PRIVATE
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
)
target_link_libraries(integrations_tests PRIVATE integrations watchtower_options doctest::doctest nlohmann_json::nlohmann_json)

add_test(NAME integrations COMMAND integrations_tests)
# a notify called with the observer's lock held deadlocks rather than fails
set_tests_properties(integrations PROPERTIES TIMEOUT 60)

add_test(NAME integrations_example COMMAND integrations_example)
