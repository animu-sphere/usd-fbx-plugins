// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/cache.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeletonQuery.h>
#include <pxr/usd/usdSkel/skinningQuery.h>

#include <array>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

void CheckSkinnedPoints(const UsdStageRefPtr& stage, const SdfPath& rootPath, const GfVec3d& offset,
    UsdTimeCode animatedTime, bool animated)
{
    const auto root = UsdSkelRoot::Get(stage, rootPath);
    UsdSkelCache cache;
    Check(root && cache.Populate(root, UsdPrimDefaultPredicate), "populate the character SkelRoot");
    const auto meshPath = rootPath.AppendPath(SdfPath("Scene/Skin/Geometry/Mesh"));
    const auto mesh = UsdGeomMesh::Get(stage, meshPath);
    const auto skin = cache.GetSkinningQuery(mesh.GetPrim());
    const UsdSkelBindingAPI binding(mesh.GetPrim());
    const auto skeleton = binding.GetInheritedSkeleton();
    const auto skeletonQuery = cache.GetSkelQuery(skeleton);
    const auto scopePath = rootPath.AppendChild(TfToken("Skeletons"));
    Check(mesh.GetPrim().HasAPI<UsdSkelBindingAPI>() && skin && skeletonQuery
            && UsdGeomScope::Get(stage, scopePath) && skeleton.GetPath().GetParentPath() == scopePath
            && UsdGeomXform::Get(stage, rootPath.AppendPath(SdfPath("Scene/Skeletons"))),
        "skin binding resolves in the fixed scope alongside a colliding source model");
    CheckMaterialBinding(stage, meshPath, rootPath.AppendPath(SdfPath("Materials/Material_0")));
    Check(skeletonQuery.GetJointOrder()
            == VtTokenArray({TfToken("Hip"), TfToken("Hip/Spacer"), TfToken("Hip/Spacer/Knee"),
                TfToken("Skin"), TfToken("Skin/Geometry")}),
        "joint order includes unweighted ancestors and the geometry joint");

    VtMatrix4dArray binds, rest;
    Check(skeleton.GetBindTransformsAttr().Get(&binds) && binds.size() == 5
            && skeleton.GetRestTransformsAttr().Get(&rest) && rest.size() == 5,
        "joint bind and rest arrays");
    Check(GfIsClose(binds[0].ExtractTranslation(), {100, 0, 0}, 1e-9)
            && GfIsClose(binds[1].ExtractTranslation(), {100, 0, 30}, 1e-9)
            && GfIsClose(binds[2].ExtractTranslation(), {150, 0, 30}, 1e-9),
        "bind transforms come from the clusters and the ancestor bind pose");
    Check(rest[0].ExtractTranslation() == GfVec3d(120, 0, 0)
            && rest[1].ExtractTranslation() == GfVec3d(0, 0, 20)
            && rest[2].ExtractTranslation() == GfVec3d(50, 0, 0),
        "rest transforms come from the static joint locals");
    Check(GfIsClose(skin.GetGeomBindTransform().ExtractTranslation(), {110, 0, 0}, 1e-9),
        "mesh bind includes the geometric transform");
    VtIntArray indices;
    VtFloatArray weights;
    Check(skin.GetJointIndicesPrimvar().GetElementSize() == 2
            && skin.GetJointIndicesPrimvar().GetInterpolation() == UsdGeomTokens->vertex
            && skin.ComputeJointInfluences(&indices, &weights) && indices == VtIntArray({0, 0, 2, 0, 4, 0})
            && weights == VtFloatArray({1, 0, 0.75f, 0.25f, 1, 0}),
        "normalized, padded weights and the fallback influence");
    Check(static_cast<bool>(skeletonQuery.GetAnimQuery()) == animated, "skeleton animation presence");

    const auto checkPoints = [&](UsdTimeCode time, const std::array<GfVec3d, 3>& expected) {
        VtMatrix4dArray transforms;
        VtVec3fArray points;
        Check(skeletonQuery.ComputeSkinningTransforms(&transforms, time) && mesh.GetPointsAttr().Get(&points)
                && points.size() == expected.size() && skin.ComputeSkinnedPoints(transforms, &points, time),
            "evaluate the skinned mesh using UsdSkel");
        const auto world = UsdGeomXformCache(time).GetLocalToWorldTransform(skeleton.GetPrim());
        for (std::size_t i = 0; i < points.size(); ++i) {
            Check(GfIsClose(world.Transform(GfVec3d(points[i])), expected[i] + offset, 1e-5),
                "deformed point in world meters");
        }
    };
    checkPoints(UsdTimeCode::Default(), {{{1.3, 0, 0}, {2.3, -0.075, 0}, {2.1, 0, -1}}});
    if (animated) {
        // At the endpoint the knee rotates 90 degrees about FBX Z. Point 1
        // blends the hip and knee outputs 1:3, and point 2 follows the mesh.
        checkPoints(animatedTime, {{{1.7, 0, 0}, {2.25, -0.075, -0.45}, {2.6, 0, -1}}});
    }
}

} // namespace

void CheckSkinning(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const auto stage = UsdStage::Open(file);
    Check(stage && stage->GetStartTimeCode() == 7.5 && stage->GetEndTimeCode() == 10.5,
        "character playback range");
    const SdfPath root("/Root");
    CheckSkinnedPoints(stage, root, GfVec3d(0), 10.5, true);
    const auto staticPose = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"animation", "false"}}));
    Check(staticPose && !staticPose->HasAuthoredTimeCodeRange(), "static character has no playback range");
    CheckSkinnedPoints(staticPose, root, GfVec3d(0), UsdTimeCode::Default(), false);
    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"skinning", "false"}}));
    Check(disabled && disabled->GetDefaultPrim().IsA<UsdGeomXform>()
            && !disabled->GetPrimAtPath(SdfPath("/Root/Skeletons"))
            && GfIsClose(WorldPosition(disabled, SdfPath("/Root/Scene/Skin/Geometry/Mesh"), {0, 0, 0}, 10.5),
                {2.6, 0, 0}, 1e-9),
        "skinning opt-out retains mesh and transform animation");

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(60);
    const auto parent = UsdGeomXform::Define(host, SdfPath("/Parent"));
    const GfVec3d offset(3, 4, 5);
    Check(parent.AddTranslateOp().Set(offset), "character host transform");
    const auto reference = host->OverridePrim(SdfPath("/Parent/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Parent/Payload"));
    Check(reference.GetReferences().AddReference(file) && payload.GetPayloads().AddPayload(file),
        "compose character reference and payload");
    CheckSkinnedPoints(host, reference.GetPath(), offset, 21, true);
    CheckSkinnedPoints(host, payload.GetPath(), offset, 21, true);

    const auto exported = scratch / "skinning.usdc";
    Check(stage->GetRootLayer()->Export(exported.string()), "export character to USDC");
    CheckSkinnedPoints(UsdStage::Open(exported.string()), root, GfVec3d(0), 10.5, true);
    const auto contents = ReadFile(fixture);
    CheckInvalidScene(scratch, contents, "a: 0, 1", "a: 0, 9", "invalid skin control point index");
    CheckInvalidScene(scratch, contents, "a: 1,1", "a: 1,-1", "invalid skin weights");
    CheckInvalidScene(scratch, contents, "-50,0,-30,1", "-40,0,-30,1", "consistent geometry and joint bind");
    auto unsupported = contents;
    const std::string mode = "Mode: \"Normalize\"";
    const auto marker = unsupported.find(mode);
    Check(marker != std::string::npos, "unsupported skin fixture marker");
    unsupported.replace(marker, mode.size(), "Mode: \"Additive\"");
    const auto unsupportedPath = scratch / "additive.fbx";
    WriteFile(unsupportedPath, unsupported);
    const auto undeformed = UsdStage::Open(unsupportedPath.string());
    Check(undeformed && undeformed->GetDefaultPrim().IsA<UsdGeomXform>()
            && undeformed->GetPrimAtPath(SdfPath("/Root/Scene/Skin/Geometry/Mesh")),
        "unsupported additively skinned mesh opens undeformed");
}

} // namespace fbx::test
