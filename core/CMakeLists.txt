# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

file(GLOB_RECURSE watchtower_core_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(watchtower_core ${watchtower_core_sources})
add_library(watchtower::core ALIAS watchtower_core)

file(GLOB_RECURSE watchtower_core_headers CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h)

# the file set's base directory is the include path, in the build tree and once installed
target_sources(watchtower_core
    PUBLIC FILE_SET HEADERS BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include FILES ${watchtower_core_headers}
)
target_include_directories(watchtower_core PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(watchtower_core PROPERTIES EXPORT_NAME core)
target_compile_features(watchtower_core PUBLIC cxx_std_20)
target_link_libraries(watchtower_core PRIVATE $<BUILD_INTERFACE:watchtower_options>)

if(WATCHTOWER_TESTS)
    add_subdirectory(test)
endif()

if(PROJECT_IS_TOP_LEVEL)
    add_subdirectory(bench)
endif()
