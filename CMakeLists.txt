# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)
include(cmake/Version.cmake)
fbx_read_version("${CMAKE_CURRENT_SOURCE_DIR}" FBX_VERSION)
project(usd-fbx-plugins VERSION "${FBX_VERSION}" LANGUAGES C CXX)

include(cmake/Dependencies.cmake)
include(CTest)
add_subdirectory(plugins)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
