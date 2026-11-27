# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

file(GLOB_RECURSE watchtower_scheduler_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(watchtower_scheduler ${watchtower_scheduler_sources})
add_library(watchtower::scheduler ALIAS watchtower_scheduler)

file(GLOB_RECURSE watchtower_scheduler_headers CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h)

# the file set's base directory is the include path, in the build tree and once installed
target_sources(watchtower_scheduler
    PUBLIC FILE_SET HEADERS BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include FILES ${watchtower_scheduler_headers}
)
target_include_directories(watchtower_scheduler PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(watchtower_scheduler PROPERTIES EXPORT_NAME scheduler)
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
