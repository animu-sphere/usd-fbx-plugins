// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/primSpec.h>

#include <string>
#include <vector>

struct ufbx_node;

namespace fbx {

struct MeshMaterialBinding {
    PXR_NS::SdfPrimSpecHandle mesh;
    const ufbx_node* node;
    std::vector<std::string> uvNames;
};

bool AuthorMaterials(const PXR_NS::SdfPrimSpecHandle& root, const std::vector<MeshMaterialBinding>& bindings,
    const std::string& source, std::string& error);

} // namespace fbx
