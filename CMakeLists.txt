# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION")
file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" FBX_VERSION LIMIT_COUNT 1)
project(usd-fbx-plugins VERSION "${FBX_VERSION}" LANGUAGES C CXX)

include(CTest)
add_subdirectory(plugins/usdFbxFileFormat)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
