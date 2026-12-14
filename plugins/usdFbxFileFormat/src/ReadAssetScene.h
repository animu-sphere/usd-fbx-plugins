// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "fbxCore/LoadScene.h"

#include <pxr/usd/ar/resolvedPath.h>

namespace fbx {

Scene ReadAssetScene(const PXR_NS::ArResolvedPath& path, SceneContent content, std::string& error,
    const SceneLoadOptions& load = {});

} // namespace fbx
