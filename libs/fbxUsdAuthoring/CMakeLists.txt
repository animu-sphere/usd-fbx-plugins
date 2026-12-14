# SPDX-License-Identifier: Apache-2.0
add_library(fbxUsdAuthoring STATIC
    src/AuthorAnimation.cpp
    src/AuthorBlendShapes.cpp
    src/AuthorInstances.cpp
    src/AuthorMaterials.cpp
    src/AuthorMaterialX.cpp
    src/AuthorMesh.cpp
    src/AuthorNode.cpp
    src/AuthorOptics.cpp
    src/AuthorPreviewSurface.cpp
    src/AuthorScene.cpp
    src/AuthorSkeletonAnimation.cpp
    src/AuthorSkin.cpp
    src/MaterialBinding.cpp
    src/MaterialChannels.cpp
    src/PrimNaming.cpp
    src/SceneDiagnostics.cpp
    src/SceneTransform.cpp
    src/SkelBinding.cpp
    src/TextureSource.cpp)
add_library(Fbx::UsdAuthoring ALIAS fbxUsdAuthoring)
target_include_directories(fbxUsdAuthoring PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(fbxUsdAuthoring PUBLIC cxx_std_20)
target_link_libraries(fbxUsdAuthoring PUBLIC Fbx::Core Fbx::OpenUSD PRIVATE Fbx::ufbx)
set_target_properties(fbxUsdAuthoring PROPERTIES POSITION_INDEPENDENT_CODE ON)
fbx_set_usd_visibility(fbxUsdAuthoring)
