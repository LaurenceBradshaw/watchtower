# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

find_package(doctest CONFIG REQUIRED)
find_package(nlohmann_json CONFIG REQUIRED) # parses the output in tests only

file(GLOB watchtower_json_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(watchtower_json_tests ${CMAKE_CURRENT_SOURCE_DIR}/../../core/test/main.cpp ${watchtower_json_test_sources})
target_compile_features(watchtower_json_tests PRIVATE cxx_std_20)
target_compile_options(watchtower_json_tests PRIVATE -Werror)
target_compile_definitions(watchtower_json_tests PRIVATE
    $<$<NOT:$<BOOL:${WATCHTOWER_EXCEPTIONS}>>:DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS>
)
target_link_libraries(watchtower_json_tests PRIVATE watchtower::json watchtower_options doctest::doctest nlohmann_json::nlohmann_json)

add_test(NAME json COMMAND watchtower_json_tests)

# The json header compiled as user code would be, in each supported language mode.
foreach(standard 20 23)
    add_library(json_consumer_check_cxx${standard} OBJECT ${CMAKE_CURRENT_SOURCE_DIR}/consumer/consumer.cpp)
    target_link_libraries(json_consumer_check_cxx${standard} PRIVATE watchtower::json watchtower_options)
    target_compile_options(json_consumer_check_cxx${standard} PRIVATE -Werror)
    set_target_properties(json_consumer_check_cxx${standard} PROPERTIES CXX_STANDARD ${standard} CXX_STANDARD_REQUIRED ON)
endforeach()
