# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)
project(usd-fbx-plugins VERSION 0.0.1 LANGUAGES C CXX)

include(CTest)
add_subdirectory(plugins/usdFbxFileFormat)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()
