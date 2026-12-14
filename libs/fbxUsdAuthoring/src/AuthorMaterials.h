// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/primSpec.h>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

struct ufbx_node;

namespace fbx {

enum class MaterialMode;

struct MeshMaterialBinding {
    PXR_NS::SdfPrimSpecHandle prim;
    const ufbx_node* node;
    std::shared_ptr<const std::vector<std::string>> uvNames;
    std::optional<std::uint32_t> uniformSlot;
};

bool AuthorMaterials(const PXR_NS::SdfPrimSpecHandle& root, const std::vector<MeshMaterialBinding>& bindings,
    MaterialMode mode, const std::string& source, std::string& error);

} // namespace fbx
