file(GLOB_RECURSE watchtower_scheduler_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(watchtower_scheduler ${watchtower_scheduler_sources})
add_library(watchtower::scheduler ALIAS watchtower_scheduler)

target_include_directories(watchtower_scheduler
    PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_compile_features(watchtower_scheduler PUBLIC cxx_std_20)
target_link_libraries(watchtower_scheduler
    PUBLIC  watchtower::core
    PRIVATE $<BUILD_INTERFACE:watchtower_options>
)

if(WATCHTOWER_TESTS)
    add_subdirectory(test)
endif()

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(bench)
endif()
