# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

find_package(doctest CONFIG REQUIRED)

file(GLOB watchtower_scheduler_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(watchtower_scheduler_tests ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test/main.cpp ${watchtower_scheduler_test_sources})
target_compile_features(watchtower_scheduler_tests PRIVATE cxx_std_20)
target_compile_options(watchtower_scheduler_tests PRIVATE -Werror)
target_compile_definitions(watchtower_scheduler_tests PRIVATE
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
)
target_link_libraries(watchtower_scheduler_tests PRIVATE watchtower::scheduler watchtower_options doctest::doctest)

add_test(NAME scheduler COMMAND watchtower_scheduler_tests)

# The scheduler header compiled as user code would be, in each supported language mode.
foreach(standard 20 23)
    add_library(scheduler_consumer_check_cxx${standard} OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/consumer/consumer.cpp)
    target_link_libraries(scheduler_consumer_check_cxx${standard} PRIVATE watchtower::scheduler watchtower_options)
    target_compile_options(scheduler_consumer_check_cxx${standard} PRIVATE -Werror)
    set_target_properties(scheduler_consumer_check_cxx${standard} PROPERTIES CXX_STANDARD ${standard} CXX_STANDARD_REQUIRED ON)
endforeach()

# Replaces global operator new, which sanitizers also do, so it is built only without them.
if(NOT WATCHTOWER_SANITIZE)
    add_executable(watchtower_scheduler_alloc_tests ${CMAKE_CURRENT_SOURCE_DIR}/alloc/alloc_tests.cpp)
    target_compile_features(watchtower_scheduler_alloc_tests PRIVATE cxx_std_20)
    target_compile_options(watchtower_scheduler_alloc_tests PRIVATE -Werror)
    target_compile_definitions(watchtower_scheduler_alloc_tests PRIVATE
        $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
    )
    target_link_libraries(watchtower_scheduler_alloc_tests PRIVATE watchtower::scheduler watchtower_options doctest::doctest)
    add_test(NAME scheduler.alloc COMMAND watchtower_scheduler_alloc_tests)
endif()
