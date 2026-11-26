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

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(bench)
endif()
