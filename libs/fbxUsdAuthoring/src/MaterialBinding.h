// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/base/vt/types.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/primSpec.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace fbx {

PXR_NS::VtValue MakeBindingMetadata();

bool AuthorMaterialSubsetFamily(const PXR_NS::SdfPrimSpecHandle& mesh, bool partition,
    std::size_t subsetCount, std::size_t& remainingSubsets, std::string& error);
bool BindMaterial(const PXR_NS::SdfPrimSpecHandle& prim, const PXR_NS::SdfPath& material,
    const PXR_NS::VtValue& bindingMetadata, bool direct, std::uint32_t slot, const PXR_NS::VtIntArray& faces,
    std::string& error);

} // namespace fbx
