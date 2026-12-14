// SPDX-License-Identifier: Apache-2.0
#include "MaterialBinding.h"

#include "LayerAttribute.h"

#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/primDefinition.h>
#include <pxr/usd/usd/schemaRegistry.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdGeom/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

bool Bind(const SdfPrimSpecHandle& prim, const SdfPath& material, const VtValue& bindingMetadata)
{
    const auto relationship = SdfRelationshipSpec::New(prim, "material:binding", false);
    if (!relationship) {
        return false;
    }
    prim->GetLayer()->SetField(prim->GetPath(), UsdTokens->apiSchemas, bindingMetadata);
    relationship->GetTargetPathList().GetExplicitItems().push_back(material);
    return true;
}

} // namespace

VtValue MakeBindingMetadata()
{
    // Use the runtime's schema value, including its VtValue type identity across shared libraries.
    const auto* definition =
        UsdSchemaRegistry::GetInstance().FindAppliedAPIPrimDefinition(TfToken("MaterialBindingAPI"));
    const auto layer = SdfLayer::CreateAnonymous("fbx-binding.usda");
    const SdfPath path("/Binding");
    if (definition && layer && definition->FlattenTo(layer, path)) {
        return layer->GetField(path, UsdTokens->apiSchemas);
    }
    return {};
}

bool AuthorMaterialSubsetFamily(const SdfPrimSpecHandle& mesh, bool partition, std::size_t subsetCount,
    std::size_t& remainingSubsets, std::string& error)
{
    if (subsetCount > remainingSubsets) {
        error = "material subset authoring budget exceeded at " + mesh->GetPath().GetString();
        return false;
    }
    remainingSubsets -= subsetCount;
    const auto& family = partition ? UsdGeomTokens->partition : UsdGeomTokens->nonOverlapping;
    if (!SetAttribute(mesh, TfToken("subsetFamily:materialBind:familyType"), SdfValueTypeNames->Token,
            VtValue(family), SdfVariabilityUniform)) {
        error = "could not author the material subset family at " + mesh->GetPath().GetString();
        return false;
    }
    return true;
}

bool BindMaterial(const SdfPrimSpecHandle& prim, const SdfPath& material, const VtValue& bindingMetadata,
    bool direct, std::uint32_t slot, const VtIntArray& faces, std::string& error)
{
    auto target = prim;
    if (!direct) {
        target = SdfPrimSpec::New(prim, "Material_" + std::to_string(slot), SdfSpecifierDef, "GeomSubset");
        if (!target
            || !SetAttribute(target, UsdGeomTokens->elementType, SdfValueTypeNames->Token,
                VtValue(UsdGeomTokens->face), SdfVariabilityUniform)
            || !SetAttribute(target, UsdGeomTokens->familyName, SdfValueTypeNames->Token,
                VtValue(TfToken("materialBind")), SdfVariabilityUniform)
            || !SetAttribute(target, UsdGeomTokens->indices, SdfValueTypeNames->IntArray, VtValue(faces))) {
            error = "could not author a material subset at " + prim->GetPath().GetString();
            return false;
        }
    }
    if (!Bind(target, material, bindingMetadata)) {
        error = "could not bind the material at " + target->GetPath().GetString();
        return false;
    }
    return true;
}

} // namespace fbx
