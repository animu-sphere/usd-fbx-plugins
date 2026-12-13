# SPDX-License-Identifier: Apache-2.0
add_library(fbxUsdAuthoring STATIC
    AuthorBlendShapes.cpp AuthorMaterials.cpp AuthorOptics.cpp AuthorScene.cpp AuthorSkin.cpp SkelBinding.cpp)
target_include_directories(fbxUsdAuthoring PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_include_directories(fbxUsdAuthoring PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../../third_party/ufbx")
target_link_libraries(fbxUsdAuthoring PUBLIC fbxOpenUSD PRIVATE fbxCore)
target_compile_features(fbxUsdAuthoring PUBLIC cxx_std_20)
set_target_properties(fbxUsdAuthoring PROPERTIES
    POSITION_INDEPENDENT_CODE ON
    VISIBILITY_INLINES_HIDDEN ON)
if(APPLE)
    set_target_properties(fbxUsdAuthoring PROPERTIES CXX_VISIBILITY_PRESET default)
else()
    set_target_properties(fbxUsdAuthoring PROPERTIES CXX_VISIBILITY_PRESET hidden)
endif()
