# SPDX-License-Identifier: Apache-2.0
function(fbx_read_version workspace_root output_variable)
    set(version_file "${workspace_root}/VERSION")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${version_file}")
    file(STRINGS "${version_file}" version LIMIT_COUNT 1)
    set("${output_variable}" "${version}" PARENT_SCOPE)
endfunction()
