# SPDX-License-Identifier: Apache-2.0
# Include from either entry point so all USD consumers can see SDK imports.
include("${CMAKE_CURRENT_LIST_DIR}/OpenUSD.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/TargetProperties.cmake")

get_filename_component(fbx_dependencies_root "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
add_subdirectory("${fbx_dependencies_root}/third_party" "${CMAKE_CURRENT_BINARY_DIR}/third_party")
add_subdirectory("${fbx_dependencies_root}/libs" "${CMAKE_CURRENT_BINARY_DIR}/libs")
unset(fbx_dependencies_root)
