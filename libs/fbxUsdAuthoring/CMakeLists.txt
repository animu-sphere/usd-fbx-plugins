# SPDX-License-Identifier: Apache-2.0
add_library(fbxUsdAuthoring STATIC
    AuthorAnimation.cpp
    AuthorBlendShapes.cpp
    AuthorInstances.cpp
    AuthorMaterials.cpp
    AuthorMesh.cpp
    AuthorNode.cpp
    AuthorOptics.cpp
    AuthorPreviewSurface.cpp
    AuthorScene.cpp
    AuthorSkeletonAnimation.cpp
    AuthorSkin.cpp
    MaterialBinding.cpp
    MaterialChannels.cpp
    PrimNaming.cpp
    SceneDiagnostics.cpp
    SceneTransform.cpp
    SkelBinding.cpp
    TextureSource.cpp)
add_library(Fbx::UsdAuthoring ALIAS fbxUsdAuthoring)
target_include_directories(fbxUsdAuthoring PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_features(fbxUsdAuthoring PUBLIC cxx_std_20)
target_link_libraries(fbxUsdAuthoring PUBLIC Fbx::Core Fbx::OpenUSD PRIVATE Fbx::ufbx)
set_target_properties(fbxUsdAuthoring PROPERTIES POSITION_INDEPENDENT_CODE ON)
fbx_set_usd_visibility(fbxUsdAuthoring)
