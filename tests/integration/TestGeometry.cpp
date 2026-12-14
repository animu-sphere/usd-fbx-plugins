// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

void CheckUVSet(const UsdGeomMesh& mesh, const char* name, const char* sourceName,
    const VtVec2fArray& expectedValues, const VtIntArray& expectedIndices)
{
    const auto uv = UsdGeomPrimvarsAPI(mesh).GetPrimvar(TfToken(name));
    VtVec2fArray values;
    VtIntArray indices;
    Check(uv && uv.GetTypeName() == SdfValueTypeNames->TexCoord2fArray
            && uv.GetInterpolation() == UsdGeomTokens->faceVarying
            && uv.GetAttr().GetCustomDataByKey(TfToken("fbxSourceName")) == VtValue(std::string(sourceName))
            && uv.Get(&values) && values == expectedValues && uv.GetIndices(&indices)
            && indices == expectedIndices,
        name);
}

void CheckStaticScene(const UsdStageRefPtr& stage, const SdfPath& root, const GfVec3d& offset)
{
    const auto meshPath = root.AppendPath(SdfPath("Scene/Surface/Geometry/Mesh"));
    const auto mesh = UsdGeomMesh::Get(stage, meshPath);
    VtVec3fArray points, normals;
    VtIntArray counts, indices;
    Check(mesh && mesh.GetPointsAttr().Get(&points)
            && points == VtVec3fArray({{0, 0, 0}, {0, 1, 0}, {0, 1, 1}, {0, 0, 1}, {-1, 1, 0}}),
        "mesh points after the local X reflection");
    Check(mesh.GetFaceVertexCountsAttr().Get(&counts) && counts == VtIntArray({4, 3}), "quad and triangle");
    Check(mesh.GetFaceVertexIndicesAttr().Get(&indices) && indices == VtIntArray({0, 3, 2, 1, 1, 4, 0}),
        "winding after handedness conversion");
    Check(mesh.GetNormalsInterpolation() == UsdGeomTokens->faceVarying && mesh.GetNormalsAttr().Get(&normals)
            && normals
                == VtVec3fArray({{-1, 0, 0}, {-0.6f, 0, -0.8f}, {-0.6f, 0, 0.8f}, {-0.6f, 0.8f, 0}, {0, 0, 1},
                    {0, 0, 1}, {0, 0, 1}}),
        "normals follow the reordered corners");

    CheckUVSet(mesh, "st", "Main UV", {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0.25f, 0.25f}, {0.75f, 0.75f}},
        {0, 3, 2, 1, 4, 5, 0});
    CheckUVSet(
        mesh, "Detail_Map", "Detail-Map", {{0, 0}, {2, 0}, {2, 2}, {0, 2}, {1, 1}}, {0, 3, 2, 1, 1, 4, 0});
    CheckUVSet(mesh, "Detail_Map_1", "Detail Map", {{-1, 2}}, {0, 0, 0, 0, 0, 0, 0});

    // Source units are half meters. The overall conversion reflects source Z.
    const auto meshWorld = UsdGeomXformCache().GetLocalToWorldTransform(mesh.GetPrim());
    Check(GfIsClose(meshWorld.Transform(GfVec3d(points[2])), offset + GfVec3d(0, 0.5, -0.5), 1e-9),
        "world vertex after basis and unit normalization");
    const auto normalWorld = meshWorld.GetInverse().GetTranspose();
    Check(GfIsClose(normalWorld.TransformDir(GfVec3d(normals[0])).GetNormalized(), {1, 0, 0}, 1e-9)
            && GfIsClose(normalWorld.TransformDir(GfVec3d(normals[4])).GetNormalized(), {0, 0, -1}, 1e-9),
        "world normals on both sides of the shared edge");

    // The parent's scale maps child translation (1,1,1) to (-2,3,4).
    // Rz(90) sends the source +X probe to +Y. Each inherit mode scales it differently.
    const auto scaled = root.AppendPath(SdfPath("Scene/Scaled"));
    const auto ignored = scaled.AppendChild(TfToken("IgnoreScale"));
    const auto component = scaled.AppendChild(TfToken("ComponentScale"));
    const auto ordinary = scaled.AppendChild(TfToken("OrdinaryScale"));
    Check(
        GfIsClose(WorldPosition(stage, ignored), offset + GfVec3d(3, 1.5, -1), 1e-9), "scaled child origin");
    Check(GfIsClose(WorldPosition(stage, ignored, {-1, 0, 0}), offset + GfVec3d(3, 2, -1), 1e-9),
        "ignoring parent scale");
    Check(GfIsClose(WorldPosition(stage, component, {-1, 0, 0}), offset + GfVec3d(3, 0.5, -1), 1e-9),
        "componentwise parent scale");
    Check(GfIsClose(WorldPosition(stage, ordinary, {-1, 0, 0}), offset + GfVec3d(3, 3, -1), 1e-9),
        "ordinary parent scale");

    // Applying the source pivots, offsets and Pre * Rx * Ry * inverse(Post)
    // to a point (x,y,z) gives (x+2, 2y+6, 7-z) in source world space.
    const auto pivots = root.AppendPath(SdfPath("Scene/Pivots"));
    Check(GfIsClose(WorldPosition(stage, pivots), offset + GfVec3d(1, 3, -3.5), 1e-9), "pivoted origin");
    Check(GfIsClose(WorldPosition(stage, pivots, {-1, 2, 3}), offset + GfVec3d(1.5, 5, -2), 1e-9),
        "Euler order, pre-rotation, inverse post-rotation and pivots");
}

void CheckStaticFixture(const std::string& fixture)
{
    const auto imported = UsdStage::Open(fixture);
    Check(imported && imported->GetDefaultPrim().GetPath() == SdfPath("/Root"), "static FBX opens");
    CheckStaticScene(imported, SdfPath("/Root"), GfVec3d(0));

    const auto stage = UsdStage::CreateInMemory();
    UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y);
    UsdGeomSetStageMetersPerUnit(stage, 1.0);
    const GfVec3d offset(10, 0, 0);
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/Parent"));
    Check(parent.AddTranslateOp().Set(offset), "static scene host translation");
    const auto reference = stage->OverridePrim(SdfPath("/Parent/Reference"));
    Check(reference.GetReferences().AddReference(fixture), "static scene reference");
    CheckStaticScene(stage, reference.GetPath(), offset);
    const auto payload = stage->OverridePrim(SdfPath("/Parent/Payload"));
    Check(payload.GetPayloads().AddPayload(fixture), "static scene payload");
    CheckStaticScene(stage, payload.GetPath(), offset);
}

void CheckUnmappedUVs(const fs::path& scratch, std::string fixture)
{
    const std::string originalIndices = "0,1,2,3,4,0,5";
    const auto marker = fixture.find(originalIndices);
    Check(marker != std::string::npos, "unmapped UV fixture marker");
    fixture.replace(marker, originalIndices.size(), "0,1,2,3,4,0,-1");
    const auto path = scratch / "unmapped-uv.fbx";
    WriteFile(path, fixture);
    const auto stage = UsdStage::Open(path.string());
    Check(static_cast<bool>(stage), "unmapped UV corners preserve the mesh");
    const auto mesh = UsdGeomMesh::Get(stage, SdfPath("/Root/Scene/Surface/Geometry/Mesh"));
    CheckUVSet(mesh, "st", "Main UV",
        {{0, 0}, {1, 0}, {1, 1}, {0, 1}, {0.25f, 0.25f}, {0.75f, 0.75f}, {0, 0}}, {0, 3, 2, 1, 4, 6, 0});
    const auto uv = UsdGeomPrimvarsAPI(mesh).GetPrimvar(TfToken("st"));
    Check(uv.GetUnauthoredValuesIndex() == 6, "unmapped UV corner uses its own unauthored value");
    fs::remove(path);
}

} // namespace

void CheckTriangle(const UsdStageRefPtr& stage)
{
    Check(static_cast<bool>(stage), "could not open the FBX stage");
    Check(stage->GetDefaultPrim().GetPath() == SdfPath("/Root"), "default prim");
    const auto scene = UsdGeomXform::Get(stage, SdfPath("/Root/Scene"));
    bool resetsXformStack = false;
    Check(stage->GetDefaultPrim().GetAllChildrenNames() == TfTokenVector{TfToken("Scene")} && scene
            && scene.GetOrderedXformOps(&resetsXformStack).empty() && !resetsXformStack,
        "Scene is the only child without resources and inherits the root transform");
    Check(UsdGeomGetStageUpAxis(stage) == UsdGeomTokens->y, "Y-up");
    Check(UsdGeomGetStageMetersPerUnit(stage) == 1.0, "meter units");
    const auto base = SdfPath("/Root/Scene/Triangle");
    const auto meshPath = base.AppendPath(SdfPath("Geometry/Mesh"));
    const auto mesh = UsdGeomMesh::Get(stage, meshPath);
    VtVec3fArray points;
    VtIntArray counts, indices;
    Check(mesh && mesh.GetPointsAttr().Get(&points)
            && points == VtVec3fArray({{0, 0, 0}, {100, 0, 0}, {0, 100, 0}}),
        "mesh points");
    Check(mesh.GetFaceVertexCountsAttr().Get(&counts) && counts == VtIntArray({3}), "polygon size");
    Check(
        mesh.GetFaceVertexIndicesAttr().Get(&indices) && indices == VtIntArray({0, 1, 2}), "polygon winding");
    Check(!mesh.GetNormalsAttr().HasAuthoredValue() && !UsdGeomPrimvarsAPI(mesh).HasPrimvar(TfToken("st")),
        "absent normals and UVs");

    // The fixture uses centimeters and Z-up. +90 degrees around source Z
    // sends source X to source Y, which maps to negative USD Z.
    Check(GfIsClose(WorldPosition(stage, base), {1, 0, 0}, 1e-9), "model translation in meters");
    Check(GfIsClose(WorldPosition(stage, meshPath), {1, 0, -0.5}, 1e-9), "geometric translation");
    Check(GfIsClose(WorldPosition(stage, meshPath, {100, 0, 0}), {1, 0, -1.5}, 1e-9), "world vertex");
    const auto child = base.AppendChild(TfToken("Geometry_1"));
    Check(GfIsClose(WorldPosition(stage, child), {1, 1, 0}, 1e-9), "child excludes geometric transform");
    const auto colliding = stage->GetPrimAtPath(base.AppendChild(TfToken("Geo_m_1")));
    Check(colliding && colliding.GetDisplayName() == "Geo m"
            && colliding.GetCustomDataByKey(TfToken("fbxSourceName")) == VtValue(std::string("Geo m")),
        "duplicate sanitized names retain their source names");
}

void CheckGeometry(const fs::path& fixtures, const fs::path& scratch)
{
    const auto staticScene = fixtures / "static-scene.fbx";
    CheckStaticFixture(staticScene.string());
    CheckStaticFixture((fixtures / "static-scene-binary.fbx").string());
    const auto contents = ReadFile(staticScene);
    CheckUnmappedUVs(scratch, contents);
    CheckInvalidScene(scratch, contents, "0,1,2,-4,1,0,-5", "0,1,7,-4,1,0,-5", "Could not read FBX");
    CheckInvalidScene(scratch, contents, "0,1,2,3,4,4,4", "0,1,2,3,7,4,4", "invalid normal index");
    CheckInvalidScene(scratch, contents, "0,1,2,3,4,0,5", "0,1,2,3,4,0,7", "invalid UV index");
    CheckInvalidScene(
        scratch, contents, "0.75,0.75", "1e50,0.75", "UV outside the finite USD texCoord2f range");
    CheckInvalidScene(
        scratch, contents, "-2,3,4", "0,3,4", "could not represent the evaluated FBX transform");
}

} // namespace fbx::test
