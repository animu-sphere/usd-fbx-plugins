// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AuthorMaterials.h"
#include "SkelBinding.h"

#include <pxr/usd/sdf/path.h>

#include <vector>

namespace fbx {

struct SceneBindings {
    std::vector<MeshMaterialBinding> materials;
    std::vector<MeshDeformBinding> deformations;
    std::vector<PXR_NS::SdfPath> nodePaths;
};

} // namespace fbx
