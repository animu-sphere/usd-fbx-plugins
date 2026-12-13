# SPDX-License-Identifier: Apache-2.0
cmake_minimum_required(VERSION 3.22)
get_filename_component(FBX_WORKSPACE_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${FBX_WORKSPACE_ROOT}/VERSION")
file(STRINGS "${FBX_WORKSPACE_ROOT}/VERSION" FBX_VERSION LIMIT_COUNT 1)
project(usdFbxFileFormat VERSION "${FBX_VERSION}" LANGUAGES C CXX)

include("${FBX_WORKSPACE_ROOT}/cmake/OpenUSD.cmake")
add_subdirectory("${FBX_WORKSPACE_ROOT}/libs/fbxCore" "${CMAKE_CURRENT_BINARY_DIR}/fbxCore")
add_subdirectory("${FBX_WORKSPACE_ROOT}/libs/fbxUsdAuthoring" "${CMAKE_CURRENT_BINARY_DIR}/fbxUsdAuthoring")

add_library(usdFbxFileFormat SHARED src/FbxFileFormat.cpp src/FbxPackageResolver.cpp src/ReadAssetScene.cpp)
target_include_directories(usdFbxFileFormat PRIVATE "${FBX_WORKSPACE_ROOT}/third_party/ufbx")
target_compile_definitions(usdFbxFileFormat PRIVATE FBX_PLUGIN_VERSION="${PROJECT_VERSION}")
target_link_libraries(usdFbxFileFormat PRIVATE fbxUsdAuthoring fbxCore)
set_target_properties(usdFbxFileFormat PROPERTIES
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${CMAKE_BINARY_DIR}/lib>")
if(APPLE)
    # Compile USD-facing code with default type visibility so the runtime can
    # match the RTTI of VtValue contents during USDC export.
    set_target_properties(usdFbxFileFormat PROPERTIES CXX_VISIBILITY_PRESET default)
    target_link_options(usdFbxFileFormat PRIVATE "LINKER:-no_exported_symbols")
else()
    set_target_properties(usdFbxFileFormat PROPERTIES CXX_VISIBILITY_PRESET hidden)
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
