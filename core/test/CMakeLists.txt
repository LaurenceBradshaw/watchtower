# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

# Recompiles core's sources with WATCHTOWER_UNIT_TESTS for the inline tests.
find_package(doctest CONFIG REQUIRED)

file(GLOB watchtower_core_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(watchtower_core_tests ${watchtower_core_sources} ${watchtower_core_test_sources})
target_include_directories(watchtower_core_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_features(watchtower_core_tests PRIVATE cxx_std_20)
# Public headers must stay warning-free for consumers.
target_compile_options(watchtower_core_tests PRIVATE -Werror)
target_compile_definitions(watchtower_core_tests PRIVATE
    WATCHTOWER_UNIT_TESTS
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
)
target_link_libraries(watchtower_core_tests PRIVATE watchtower_options doctest::doctest)

add_test(NAME core COMMAND watchtower_core_tests)

# Each file must draw a diagnostic matching the regex in its "// expect:" line.
file(GLOB watchtower_core_diagnostic_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/diagnostics/*.cpp)
foreach(source ${watchtower_core_diagnostic_sources})
    get_filename_component(name ${source} NAME_WE)
    file(STRINGS ${source} expect_line REGEX "^// expect: " LIMIT_COUNT 1)
    string(REGEX REPLACE "^// expect: " "" expected_diagnostic "${expect_line}")
    add_library(diagnostic_${name} OBJECT EXCLUDE_FROM_ALL ${source})
    target_include_directories(diagnostic_${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    target_compile_features(diagnostic_${name} PRIVATE cxx_std_20)
    target_link_libraries(diagnostic_${name} PRIVATE watchtower_options)
    # As an error the object is never produced, so every run recompiles.
    target_compile_options(diagnostic_${name} PRIVATE -Werror)
    add_test(NAME diagnostic.${name}
        COMMAND ${CMAKE_COMMAND} --build ${CMAKE_BINARY_DIR} --target diagnostic_${name})
    set_tests_properties(diagnostic.${name} PROPERTIES PASS_REGULAR_EXPRESSION "${expected_diagnostic}")
endforeach()

# Public headers compiled as user code would be, in each supported language mode.
foreach(standard 20 23)
    add_library(consumer_check_cxx${standard} OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/consumer/consumer.cpp)
    target_include_directories(consumer_check_cxx${standard} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    target_link_libraries(consumer_check_cxx${standard} PRIVATE watchtower_options)
    target_compile_options(consumer_check_cxx${standard} PRIVATE -Werror)
    set_target_properties(consumer_check_cxx${standard} PROPERTIES CXX_STANDARD ${standard} CXX_STANDARD_REQUIRED ON)
endforeach()

# Replaces global operator new, which sanitizers also do, so it is built only without them.
if(NOT WATCHTOWER_SANITIZE)
    add_executable(watchtower_core_alloc_tests ${watchtower_core_sources} ${CMAKE_CURRENT_SOURCE_DIR}/alloc/alloc_tests.cpp)
    target_include_directories(watchtower_core_alloc_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../include)
    target_compile_features(watchtower_core_alloc_tests PRIVATE cxx_std_20)
    target_compile_options(watchtower_core_alloc_tests PRIVATE -Werror)
    target_compile_definitions(watchtower_core_alloc_tests PRIVATE
        $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
    )
    target_link_libraries(watchtower_core_alloc_tests PRIVATE watchtower_options doctest::doctest)
    add_test(NAME core.alloc COMMAND watchtower_core_alloc_tests)
endif()
