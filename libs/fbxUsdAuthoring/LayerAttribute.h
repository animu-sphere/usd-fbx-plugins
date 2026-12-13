// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/attributeSpec.h>

namespace fbx {

inline PXR_NS::SdfAttributeSpecHandle SetAttribute(const PXR_NS::SdfPrimSpecHandle& prim,
    const PXR_NS::TfToken& name, const PXR_NS::SdfValueTypeName& type, const PXR_NS::VtValue& value,
    PXR_NS::SdfVariability variability = PXR_NS::SdfVariabilityVarying)
{
    const auto attribute = PXR_NS::SdfAttributeSpec::New(prim, name.GetString(), type, variability);
    if (attribute && attribute->SetDefaultValue(value)) {
        return attribute;
    }
    return {};
}

} // namespace fbx
