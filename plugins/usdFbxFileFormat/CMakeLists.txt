# SPDX-License-Identifier: Apache-2.0
get_filename_component(FBX_WORKSPACE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
if(CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
    cmake_minimum_required(VERSION 3.22)
    include("${FBX_WORKSPACE_ROOT}/cmake/Version.cmake")
    fbx_read_version("${FBX_WORKSPACE_ROOT}" FBX_VERSION)
    project(usdFbxFileFormat VERSION "${FBX_VERSION}" LANGUAGES C CXX)
    include("${FBX_WORKSPACE_ROOT}/cmake/Dependencies.cmake")
endif()

add_library(usdFbxFileFormat SHARED src/FbxFileFormat.cpp src/FbxPackageResolver.cpp src/ReadAssetScene.cpp)
target_compile_definitions(usdFbxFileFormat PRIVATE FBX_PLUGIN_VERSION="${FBX_VERSION}")
target_link_libraries(usdFbxFileFormat PRIVATE Fbx::UsdAuthoring Fbx::Core Fbx::ufbx Fbx::OpenUSD)
fbx_set_usd_visibility(usdFbxFileFormat)
set_target_properties(usdFbxFileFormat PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>")
if(APPLE)
    target_link_options(usdFbxFileFormat PRIVATE "LINKER:-no_exported_symbols")
endif()

set(resource_dir "plugin/resources/usdFbxFileFormat")
set(FBX_LIBRARY_NAME "${CMAKE_SHARED_LIBRARY_PREFIX}usdFbxFileFormat${CMAKE_SHARED_LIBRARY_SUFFIX}")
configure_file("${resource_dir}/plugInfo.json.in"
    "${CMAKE_BINARY_DIR}/${resource_dir}/plugInfo.json" @ONLY)

install(TARGETS usdFbxFileFormat LIBRARY DESTINATION lib RUNTIME DESTINATION lib)
install(FILES "${CMAKE_BINARY_DIR}/${resource_dir}/plugInfo.json" DESTINATION "${resource_dir}")
install(FILES openstrata.plugin.yaml DESTINATION .)
# OpenStrata packages the plugin resource tree from the managed install.
foreach(license_dir IN ITEMS share/licenses/usd-fbx-plugins "${resource_dir}/licenses")
    install(FILES "${FBX_WORKSPACE_ROOT}/LICENSE" DESTINATION "${license_dir}")
    install(FILES "${FBX_WORKSPACE_ROOT}/third_party/ufbx/LICENSE" DESTINATION "${license_dir}/ufbx")
endforeach()
