# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)
project(usdFbxFileFormat VERSION 0.0.1 LANGUAGES C CXX)

get_filename_component(FBX_WORKSPACE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
include("${FBX_WORKSPACE_ROOT}/cmake/OpenUSD.cmake")
add_subdirectory("${FBX_WORKSPACE_ROOT}/libs/fbxCore" "${CMAKE_CURRENT_BINARY_DIR}/fbxCore")
add_subdirectory("${FBX_WORKSPACE_ROOT}/libs/fbxUsdAuthoring" "${CMAKE_CURRENT_BINARY_DIR}/fbxUsdAuthoring")

add_library(usdFbxFileFormat SHARED src/FbxFileFormat.cpp)
target_link_libraries(usdFbxFileFormat PRIVATE fbxUsdAuthoring fbxCore)
set_target_properties(usdFbxFileFormat PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>")

set(resource_dir "plugin/resources/usdFbxFileFormat")
set(FBX_LIBRARY_NAME "${CMAKE_SHARED_LIBRARY_PREFIX}usdFbxFileFormat${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file("${resource_dir}/plugInfo.json.in"
    "${CMAKE_BINARY_DIR}/${resource_dir}/plugInfo.json" @ONLY)

install(TARGETS usdFbxFileFormat LIBRARY DESTINATION lib RUNTIME DESTINATION lib)
install(FILES "${CMAKE_BINARY_DIR}/${resource_dir}/plugInfo.json" DESTINATION "${resource_dir}")
install(FILES openstrata.plugin.yaml DESTINATION .)
install(FILES "${FBX_WORKSPACE_ROOT}/LICENSE" DESTINATION share/licenses/usd-fbx-plugins)
install(FILES "${FBX_WORKSPACE_ROOT}/third_party/ufbx/LICENSE"
    DESTINATION share/licenses/usd-fbx-plugins/ufbx)
