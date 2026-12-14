# SPDX-License-Identifier: Apache-2.0
find_package(Threads REQUIRED)

set(fixture_dir "${CMAKE_CURRENT_SOURCE_DIR}/fixtures")
set(resolver_dir "${CMAKE_CURRENT_BINARY_DIR}/resolver")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${fixture_dir}/triangle.fbx" "${fixture_dir}/look.fbx")
file(READ "${fixture_dir}/triangle.fbx" FBX_TEST_FIXTURE)
file(READ "${fixture_dir}/look.fbx" FBX_TEST_LOOK_FIXTURE)
configure_file(integration/Fixture.h.in generated/Fixture.h @ONLY)

add_library(FbxTestResolver MODULE integration/TestResolver.cpp)
target_compile_features(FbxTestResolver PRIVATE cxx_std_20)
target_link_libraries(FbxTestResolver PRIVATE Fbx::OpenUSD)
target_include_directories(FbxTestResolver PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
set_target_properties(FbxTestResolver PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "$<1:${resolver_dir}>"
    RUNTIME_OUTPUT_DIRECTORY "$<1:${resolver_dir}>")
set(FBX_TEST_RESOLVER_NAME "${CMAKE_SHARED_MODULE_PREFIX}FbxTestResolver${CMAKE_SHARED_MODULE_SUFFIX}")
configure_file(integration/resolverPlugInfo.json.in "${resolver_dir}/plugInfo.json" @ONLY)

add_executable(fbxIntegration
    integration/Import.cpp
    integration/TestAnimation.cpp
    integration/TestBlendShapes.cpp
    integration/TestComposition.cpp
    integration/TestGeometry.cpp
    integration/TestMaterials.cpp
    integration/TestScene.cpp
    integration/TestSkinning.cpp
    integration/TestSupport.cpp)
target_compile_features(fbxIntegration PRIVATE cxx_std_20)
target_link_libraries(fbxIntegration PRIVATE Fbx::OpenUSD Threads::Threads)
if(TARGET Fbx::OpenUSDImaging)
    target_link_libraries(fbxIntegration PRIVATE Fbx::OpenUSDImaging)
    target_compile_definitions(fbxIntegration PRIVATE FBX_TEST_HIO)
endif()
add_dependencies(fbxIntegration usdFbxFileFormat FbxTestResolver)

add_test(NAME fbx.import
    COMMAND fbxIntegration "${fixture_dir}" "${resolver_dir}" "${CMAKE_CURRENT_BINARY_DIR}"
        "$<TARGET_FILE:usdFbxFileFormat>")
set_tests_properties(fbx.import PROPERTIES ENVIRONMENT
    "PXR_PLUGINPATH_NAME=${CMAKE_BINARY_DIR}/plugin/resources/usdFbxFileFormat")

set(install_test_args
    "-Dconfig=$<CONFIG>"
    "-Dtest_program=$<TARGET_FILE:fbxIntegration>"
    "-Dplugin_file=$<TARGET_FILE_NAME:usdFbxFileFormat>"
    "-Dfixture_dir=${fixture_dir}"
    "-Dresolver_dir=${resolver_dir}")

add_test(NAME fbx.clean_install
    COMMAND "${CMAKE_COMMAND}" ${install_test_args} "-Dbuild_dir=${CMAKE_BINARY_DIR}"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/integration/CleanInstall.cmake")

configure_file(integration/StandaloneInstall.cmake.in StandaloneInstall.cmake @ONLY)
add_test(NAME fbx.standalone_install
    COMMAND "${CMAKE_COMMAND}" ${install_test_args}
        -P "${CMAKE_CURRENT_BINARY_DIR}/StandaloneInstall.cmake")
set_tests_properties(fbx.standalone_install PROPERTIES PROCESSORS 2)
