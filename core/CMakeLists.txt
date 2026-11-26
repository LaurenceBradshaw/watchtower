# watchtower::core: registry, results, history, observers and the text reporter (docs/watchtower.md §8).
#
# Public headers live in include/watchtower/ and are included as <watchtower/name.h> everywhere, the
# library's own sources included, so library code sees exactly what users see. Private headers sit in
# src/ beside the .cpp files that use them and are never installed.
#
# Sources are globbed; CONFIGURE_DEPENDS makes Ninja re-run CMake when a file appears or disappears.
file(GLOB_RECURSE watchtower_core_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(watchtower_core ${watchtower_core_sources})
add_library(watchtower::core ALIAS watchtower_core)

target_include_directories(watchtower_core
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_features(watchtower_core PUBLIC cxx_std_20)
target_link_libraries(watchtower_core PRIVATE $<BUILD_INTERFACE:watchtower_options>)

if(WATCHTOWER_TESTS)
    add_subdirectory(test)
endif()
