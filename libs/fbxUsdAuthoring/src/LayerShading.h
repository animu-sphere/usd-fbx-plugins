// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "LayerAttribute.h"

#include <pxr/usd/sdf/schema.h>

namespace fbx {

inline PXR_NS::SdfPrimSpecHandle MakeShader(
    const PXR_NS::SdfPrimSpecHandle& parent, const std::string& name, const char* id)
{
    using namespace PXR_NS;
    const auto shader = SdfPrimSpec::New(parent, name, SdfSpecifierDef, "Shader");
    if (shader
        && SetAttribute(shader, TfToken("info:id"), SdfValueTypeNames->Token, VtValue(TfToken(id)),
            SdfVariabilityUniform)) {
        return shader;
    }
    return {};
}

inline bool Connect(
    const PXR_NS::SdfAttributeSpecHandle& destination, const PXR_NS::SdfAttributeSpecHandle& source)
{
    if (!destination || !source) {
        return false;
    }
    destination->GetConnectionPathList().GetExplicitItems().push_back(source->GetPath());
    return true;
}

} // namespace fbx
