# SPDX-License-Identifier: Apache-2.0
add_library(fbxCore STATIC Animation.cpp EmbeddedImage.cpp LoadScene.cpp ../../third_party/ufbx/ufbx.c)
target_include_directories(fbxCore PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(fbxCore PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/ufbx")
target_compile_features(fbxCore PUBLIC cxx_std_20 PRIVATE c_std_99)
target_compile_definitions(fbxCore PRIVATE UFBX_NO_FORMAT_OBJ)
if(UNIX)
    target_link_libraries(fbxCore PRIVATE m)
endif()
set_target_properties(fbxCore PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    C_VISIBILITY_PRESET hidden
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON)
