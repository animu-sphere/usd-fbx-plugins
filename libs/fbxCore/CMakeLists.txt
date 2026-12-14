# SPDX-License-Identifier: Apache-2.0
add_library(fbxCore STATIC
    src/Animation.cpp
    src/EmbeddedImage.cpp
    src/LoadScene.cpp)
add_library(Fbx::Core ALIAS fbxCore)
target_include_directories(fbxCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(fbxCore PUBLIC cxx_std_20)
target_link_libraries(fbxCore PRIVATE Fbx::ufbx)
set_target_properties(fbxCore PROPERTIES POSITION_INDEPENDENT_CODE ON)
fbx_set_internal_visibility(fbxCore)
