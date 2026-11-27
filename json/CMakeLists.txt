# Copyright 2026 Laurence Bradshaw
# SPDX-License-Identifier: BSL-1.0

file(GLOB_RECURSE watchtower_json_sources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp)

add_library(watchtower_json ${watchtower_json_sources})
add_library(watchtower::json ALIAS watchtower_json)

file(GLOB_RECURSE watchtower_json_headers CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/include/*.h)

# the file set's base directory is the include path, in the build tree and once installed
target_sources(watchtower_json
    PUBLIC FILE_SET HEADERS BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include FILES ${watchtower_json_headers}
)
target_include_directories(watchtower_json PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
set_target_properties(watchtower_json PROPERTIES EXPORT_NAME json)
target_compile_features(watchtower_json PUBLIC cxx_std_20)
target_link_libraries(watchtower_json
    PUBLIC  watchtower::core
    PRIVATE $<BUILD_INTERFACE:watchtower_options>
)

if(WATCHTOWER_TESTS)
    add_subdirectory(test)
endif()

