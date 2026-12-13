# SPDX-License-Identifier: Apache-2.0
string(RANDOM LENGTH 12 suffix)
set(prefix "${build_dir}/test-install-${suffix}")
execute_process(COMMAND "${CMAKE_COMMAND}" --install "${build_dir}" --prefix "${prefix}"
    --config "${config}" RESULT_VARIABLE install_status)
if(NOT install_status STREQUAL "0")
    file(REMOVE_RECURSE "${prefix}")
    message(FATAL_ERROR "CTest could not install the FBX plugin")
endif()

execute_process(COMMAND "${CMAKE_COMMAND}" -E env
    "PXR_PLUGINPATH_NAME=${prefix}/plugin/resources/usdFbxFileFormat"
    "${test_program}" "${fixture_dir}" "${resolver_dir}" "${prefix}"
    RESULT_VARIABLE test_status)
file(REMOVE_RECURSE "${prefix}")
if(NOT test_status STREQUAL "0")
    message(FATAL_ERROR "The installed FBX plugin failed the integration test")
endif()
