// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/blendShapeQuery.h>
#include <pxr/usd/usdSkel/cache.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeletonQuery.h>
#include <pxr/usd/usdSkel/skinningQuery.h>

#include <array>
#include <cmath>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

void CheckBlendShapePoints(const UsdStageRefPtr& stage, const SdfPath& rootPath, UsdTimeCode time,
    float smileWeight, bool skinned, const std::array<GfVec3d, 3>& expected,
    const GfVec3d& offset = GfVec3d(0), float expectedInbetweenWeight = 0.5f)
{
    const auto root = UsdSkelRoot::Get(stage, rootPath);
    const auto meshPath = rootPath.AppendPath(SdfPath("Scene/Face/Geometry/Mesh"));
    const auto mesh = UsdGeomMesh::Get(stage, meshPath);
    CheckMaterialBinding(stage, meshPath, rootPath.AppendPath(SdfPath("Materials/Material_0")));
    UsdSkelCache cache;
    Check(root && cache.Populate(root, UsdPrimDefaultPredicate), "populate the facial animation SkelRoot");
    const auto skin = cache.GetSkinningQuery(mesh.GetPrim());
    const UsdSkelBindingAPI binding(mesh.GetPrim());
    const auto skeleton = binding.GetInheritedSkeleton();
    const auto skeletonQuery = cache.GetSkelQuery(skeleton);
    const auto skeletonParent =
        skinned ? rootPath.AppendChild(TfToken("Skeletons")) : meshPath.GetParentPath();
    Check(mesh.GetPrim().HasAPI<UsdSkelBindingAPI>() && skin && skin.HasBlendShapes()
            && skin.HasJointInfluences() == skinned && skeletonQuery
            && skeleton.GetPath().GetParentPath() == skeletonParent,
        "facial animation binds to a joint skeleton or a local morph-only skeleton");
    const auto animation = skeletonQuery.GetAnimQuery();
    const auto& shapeOrder = animation.GetBlendShapeOrder();
    VtTokenArray meshShapeOrder;
    VtFloatArray weights;
    Check(animation && binding.GetBlendShapesAttr().Get(&meshShapeOrder) && meshShapeOrder == shapeOrder
            && shapeOrder.size() == 2 && animation.ComputeBlendShapeWeights(&weights, time)
            && weights.size() == 2 && std::abs(weights[0] - smileWeight) < 1e-6 && weights[1] == 0.25f,
        "selected animation uses the mesh's blend shape order and normalized weights");

    const UsdSkelBlendShapeQuery blend(binding);
    const auto smile = blend.GetBlendShape(0);
    const auto inbetweens = smile.GetInbetweens();
    const auto indices = blend.ComputeBlendShapePointIndices();
    VtVec3fArray normals;
    float inbetweenWeight = 0;
    Check(blend.GetNumBlendShapes() == 2 && indices.size() == 2 && indices[0] == VtIntArray({0, 1, 2})
            && indices[1] == VtIntArray({2}) && inbetweens.size() == 1
            && inbetweens[0].GetWeight(&inbetweenWeight) && inbetweenWeight == expectedInbetweenWeight
            && inbetweens[0].GetNormalOffsets(&normals)
            && normals == VtVec3fArray({{0, 0, 0}, {0.25f, 0, 0}, {0, 0, 0}}),
        "sparse in-between and primary targets share an ordered point index array");

    VtFloatArray subWeights;
    VtUIntArray shapeIndices, subIndices;
    VtVec3fArray points;
    Check(blend.ComputeSubShapeWeights(weights, &subWeights, &shapeIndices, &subIndices)
            && mesh.GetPointsAttr().Get(&points) && points.size() == expected.size()
            && blend.ComputeDeformedPoints(
                subWeights, shapeIndices, subIndices, indices, blend.ComputeSubShapePointOffsets(), points),
        "evaluate morph targets with UsdSkel");
    if (skinned) {
        VtMatrix4dArray transforms;
        Check(skeletonQuery.ComputeSkinningTransforms(&transforms, time)
                && skin.ComputeSkinnedPoints(transforms, &points, time),
            "apply joint skinning to the blend shape result");
    }
    const auto world =
        UsdGeomXformCache(time).GetLocalToWorldTransform(skinned ? skeleton.GetPrim() : mesh.GetPrim());
    for (std::size_t i = 0; i < points.size(); ++i) {
        Check(GfIsClose(world.Transform(GfVec3d(points[i])), expected[i] + offset, 1e-5),
            "blend shape deformation in world meters");
    }
}

} // namespace

void CheckBlendShapes(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const auto stage = UsdStage::Open(file);
    Check(stage && stage->GetStartTimeCode() == 7.5 && stage->GetEndTimeCode() == 13.5,
        "facial animation playback range");
    const SdfPath root("/Root");
    const std::array<GfVec3d, 3> defaults = {{{2.1, 0, 0}, {3.1, 0, 0.15}, {2.15, 1, 0}}};
    // The jaw rotates the already-morphed points 90 degrees around X=2 m.
    const std::array<GfVec3d, 3> endpoint = {{{1.2, 0.1, 0}, {2, 1.1, 0}, {1, 0.15, 0.4}}};
    CheckBlendShapePoints(stage, root, UsdTimeCode::Default(), 0.25f, true, defaults);
    CheckBlendShapePoints(stage, root, 13.5, 1.0f, true, endpoint);
    const auto staticPose = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"animation", "false"}}));
    Check(staticPose && !staticPose->HasAuthoredTimeCodeRange(), "static facial pose has no playback range");
    CheckBlendShapePoints(staticPose, root, 13.5, 0.25f, true, defaults);
    const auto morphOnly = UsdStage::Open(SdfLayer::CreateIdentifier(
        file, {{"skinning", "false"}, {"animationStack", "Smile"}, {"sampleRate", "15"}}));
    Check(morphOnly && !morphOnly->GetPrimAtPath(SdfPath("/Root/Skeletons")), "skinning opt-out on a morph");
    CheckBlendShapePoints(morphOnly, root, 7.5, 0.25f, false, defaults);
    CheckBlendShapePoints(morphOnly, root, 9.5, 0.5f, false, {{{2.1, 0, 0}, {3.1, 0, 0.3}, {2.15, 1, 0}}});
    CheckBlendShapePoints(
        morphOnly, root, 11.5, 0.75f, false, {{{2.1, 0.4, 0}, {3.1, 0, 0.15}, {2.15, 1, 0.2}}});

    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"blendShapes", "false"}}));
    Check(disabled, "blend shape opt-out opens");
    const auto disabledMesh = disabled->GetPrimAtPath(SdfPath("/Root/Scene/Face/Geometry/Mesh"));
    const UsdSkelBindingAPI disabledBinding(disabledMesh);
    const auto disabledSkeleton = disabledBinding.GetInheritedSkeleton();
    Check(disabledSkeleton && !disabledBinding.GetBlendShapesAttr().HasAuthoredValue()
            && !disabledBinding.GetBlendShapeTargetsRel().HasAuthoredTargets()
            && UsdSkelCache().GetSkelQuery(disabledSkeleton).GetAnimQuery(),
        "blend shape opt-out retains joint animation");

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(60);
    const auto parent = UsdGeomXform::Define(host, SdfPath("/Parent"));
    const GfVec3d offset(3, 4, 5);
    Check(parent.AddTranslateOp().Set(offset), "facial animation host transform");
    const auto reference = host->OverridePrim(SdfPath("/Parent/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Parent/Payload"));
    Check(reference.GetReferences().AddReference(file) && payload.GetPayloads().AddPayload(file),
        "compose facial animation reference and payload");
    CheckBlendShapePoints(host, reference.GetPath(), 27, 1.0f, true, endpoint, offset);
    CheckBlendShapePoints(host, payload.GetPath(), 27, 1.0f, true, endpoint, offset);

    // Reverse ends at frame 6. At 60 fps with a 15-frame offset this coincides
    // with Smile's endpoint, but the jaw turns -90 degrees with a half smile.
    const auto reverse = SdfLayer::CreateIdentifier(file, {{"animationStackIndex", "1"}});
    const auto other = host->OverridePrim(SdfPath("/Parent/Reverse"));
    Check(other.GetPayloads().AddPayload(reverse, SdfPath(), SdfLayerOffset(15)),
        "compose a second take of the same character");
    const std::array<GfVec3d, 3> halfSmile = {{{2, -0.1, 0}, {2, -1.1, 0.3}, {3, -0.15, 0}}};
    CheckBlendShapePoints(host, other.GetPath(), 15, 0.25f, true, defaults, offset);
    CheckBlendShapePoints(host, other.GetPath(), 27, 0.5f, true, halfSmile, offset);
    CheckBlendShapePoints(host, reference.GetPath(), 27, 1.0f, true, endpoint, offset);

    const auto exported = scratch / "blend-shapes.usdc";
    Check(stage->GetRootLayer()->Export(exported.string()), "export facial animation to USDC");
    CheckBlendShapePoints(UsdStage::Open(exported.string()), root, 13.5, 1.0f, true, endpoint);
    const auto contents = ReadFile(fixture);
    auto signedTargets = contents;
    const std::string skinConnection = R"(C: "OO",250,200)";
    signedTargets.replace(signedTargets.find(skinConnection), skinConnection.size(), "");
    signedTargets.replace(signedTargets.find("a: 40,80"), 8, "a: -40,80");
    signedTargets.replace(signedTargets.find("a: 20,80"), 8, "a: 20,-60");
    const auto morphPath = scratch / "signed-blend-shapes.fbx";
    WriteFile(morphPath, signedTargets);
    const auto signedStage = UsdStage::Open(morphPath.string());
    Check(static_cast<bool>(signedStage), "open a morph-only mesh with a negative target weight");
    CheckBlendShapePoints(signedStage, root, 13.5, -0.75f, false,
        {{{2.1, 0, 0}, {3.1, 0, 0.45}, {2.15, 1, 0}}}, GfVec3d(0), -0.5f);

    CheckInvalidScene(
        scratch, contents, "a: 2,0", "a: 3,0", "invalid or duplicate blend shape control point");
    CheckInvalidScene(
        scratch, contents, "a: 2,0", "a: 0,0", "invalid or duplicate blend shape control point");
    CheckInvalidScene(scratch, contents, "a: 40,80", "a: 80,80", "blend shape target weights");
    CheckInvalidScene(scratch, contents, "a: 0,0,30", "a: 0,0,1e50", "blend shape offset outside");
}

} // namespace fbx::test
