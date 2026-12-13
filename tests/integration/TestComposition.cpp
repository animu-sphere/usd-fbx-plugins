// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/xform.h>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

void CheckComposition(const std::string& fixture)
{
    const auto stage = UsdStage::CreateInMemory();
    UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y);
    UsdGeomSetStageMetersPerUnit(stage, 1.0);
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/Parent"));
    Check(parent.AddTranslateOp().Set(GfVec3d(10, 0, 0)), "parent translation");
    const auto reference = stage->OverridePrim(SdfPath("/Parent/Referenced"));
    Check(reference.GetReferences().AddReference(fixture), "default-prim reference");
    const auto meshPath = SdfPath("/Parent/Referenced/Scene/Triangle/Geometry/Mesh");
    Check(GfIsClose(WorldPosition(stage, meshPath), {11, 0, -0.5}, 1e-9), "reference transform");
    const auto over = stage->OverridePrim(meshPath);
    Check(UsdGeomImageable(over).CreateVisibilityAttr().Set(UsdGeomTokens->invisible), "USD override");

    const auto payload = stage->OverridePrim(SdfPath("/Payload"));
    stage->Unload(payload.GetPath());
    Check(payload.GetPayloads().AddPayload(fixture), "default-prim payload");
    const auto payloadMesh = SdfPath("/Payload/Scene/Triangle/Geometry/Mesh");
    Check(!stage->GetPrimAtPath(payloadMesh), "payload starts unloaded");
    stage->Load(payload.GetPath());
    Check(GfIsClose(WorldPosition(stage, payloadMesh), {1, 0, -0.5}, 1e-9), "payload transform");
}

void CheckReload(const fs::path& fixture, const fs::path& scratch)
{
    const auto path = scratch / "reload.fbx";
    const auto original = ReadFile(fixture);
    WriteFile(path, original);
    const auto stage = UsdStage::Open(path.string());
    CheckTriangle(stage);

    auto changed = original;
    const auto translation = changed.find("100,0,0", changed.find("Lcl Translation"));
    Check(translation != std::string::npos, "reload fixture translation marker");
    changed.replace(translation, 7, "200,0,0");
    WriteFile(path, changed);
    const auto layer = stage->GetRootLayer();
    Check(layer->Reload(true), "valid reload");
    Check(
        GfIsClose(WorldPosition(stage, SdfPath("/Root/Scene/Triangle")), {2, 0, 0}, 1e-9), "reloaded values");

    WriteFile(path, "truncated input");
    const TfErrorMark mark;
    Check(!layer->Reload(true) && !mark.IsClean(), "invalid reload reports failure");
    mark.Clear();
    Check(GfIsClose(WorldPosition(stage, SdfPath("/Root/Scene/Triangle")), {2, 0, 0}, 1e-9),
        "invalid reload keeps the previous layer");
    fs::remove(path);
}

} // namespace fbx::test
