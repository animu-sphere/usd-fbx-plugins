// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/primSpec.h>

struct ufbx_node;

namespace fbx {

struct MeshDeformBinding {
    PXR_NS::SdfPrimSpecHandle mesh;
    const ufbx_node* node;
    PXR_NS::SdfPrimSpecHandle skeleton;
};

bool ApplySkelBinding(const PXR_NS::SdfPrimSpecHandle& prim);
bool SetRelationship(
    const PXR_NS::SdfPrimSpecHandle& prim, const PXR_NS::TfToken& name, const PXR_NS::SdfPathVector& targets);
PXR_NS::SdfPrimSpecHandle GetOrCreateSkelAnimation(const PXR_NS::SdfPrimSpecHandle& skeleton);

} // namespace fbx
