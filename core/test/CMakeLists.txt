# Core's tests (docs/watchtower.md §20.1).
#
# The test executable compiles core's sources a second time with WATCHTOWER_UNIT_TESTS defined, so the
# internal tests at the bottom of each .cpp file are built, plus the public-API tests in this
# directory. It does not link watchtower_core: the two compilations genuinely differ. The library
# build never defines the macro, so core itself never includes doctest.
find_package(doctest CONFIG REQUIRED)

file(GLOB_RECURSE watchtower_core_test_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp)

add_executable(watchtower_core_tests ${watchtower_core_sources} ${watchtower_core_test_sources})
target_include_directories(watchtower_core_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../include
    ${CMAKE_CURRENT_SOURCE_DIR}/../src
)
target_compile_features(watchtower_core_tests PRIVATE cxx_std_20)
target_compile_definitions(watchtower_core_tests PRIVATE WATCHTOWER_UNIT_TESTS)
target_link_libraries(watchtower_core_tests PRIVATE watchtower_options doctest::doctest)

add_test(NAME core COMMAND watchtower_core_tests)
