// SPDX-License-Identifier: Apache-2.0
#include "SkelBinding.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdSkel/tokens.h>

#include <array>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

bool ApplySkelBinding(const SdfPrimSpecHandle& prim)
{
    // Obtain the list-op value from the USD runtime to preserve its VtValue type identity.
    static const auto metadata = [] {
        std::array<VtValue, 2> values;
        const auto layer = SdfLayer::CreateAnonymous("fbx-skel-binding.usda");
        if (layer && layer->ImportFromString(R"(#usda 1.0
def "Skin" (prepend apiSchemas = ["SkelBindingAPI"]) {}
def "SkinAndMaterial" (prepend apiSchemas = ["MaterialBindingAPI", "SkelBindingAPI"]) {}
)")) {
            values[0] = layer->GetField(SdfPath("/Skin"), UsdTokens->apiSchemas);
            values[1] = layer->GetField(SdfPath("/SkinAndMaterial"), UsdTokens->apiSchemas);
        }
        return values;
    }();
    auto layer = prim->GetLayer();
    const auto& value = metadata[layer->HasField(prim->GetPath(), UsdTokens->apiSchemas) ? 1 : 0];
    if (value.IsEmpty()) {
        return false;
    }
    layer->SetField(prim->GetPath(), UsdTokens->apiSchemas, value);
    return true;
}

bool SetRelationship(const SdfPrimSpecHandle& prim, const TfToken& name, const SdfPathVector& targets)
{
    const auto rel = SdfRelationshipSpec::New(prim, name.GetString(), false);
    if (!rel) {
        return false;
    }
    rel->GetTargetPathList().GetExplicitItems() = targets;
    return true;
}

SdfPrimSpecHandle GetOrCreateSkelAnimation(const SdfPrimSpecHandle& skeleton)
{
    const auto path = skeleton->GetPath().AppendChild(TfToken("Animation"));
    if (const auto animation = skeleton->GetLayer()->GetPrimAtPath(path)) {
        return animation;
    }
    const auto animation = SdfPrimSpec::New(skeleton, "Animation", SdfSpecifierDef, "SkelAnimation");
    if (animation && ApplySkelBinding(skeleton)
        && SetRelationship(skeleton, UsdSkelTokens->skelAnimationSource, {path})) {
        return animation;
    }
    return {};
}

} // namespace fbx
