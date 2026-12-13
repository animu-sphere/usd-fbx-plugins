// SPDX-License-Identifier: Apache-2.0
#include <pxr/base/gf/frustum.h>
#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverScopedCache.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/sdf/zipFile.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/camera.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdLux/distantLight.h>
#include <pxr/usd/usdLux/lightAPI.h>
#include <pxr/usd/usdLux/rectLight.h>
#include <pxr/usd/usdLux/shadowAPI.h>
#include <pxr/usd/usdLux/shapingAPI.h>
#include <pxr/usd/usdLux/sphereLight.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/nodeGraph.h>
#include <pxr/usd/usdShade/shader.h>
#include <pxr/usd/usdSkel/bindingAPI.h>
#include <pxr/usd/usdSkel/blendShapeQuery.h>
#include <pxr/usd/usdSkel/cache.h>
#include <pxr/usd/usdSkel/root.h>
#include <pxr/usd/usdSkel/skeletonQuery.h>
#include <pxr/usd/usdSkel/skinningQuery.h>

#ifdef FBX_TEST_HIO
#include <pxr/imaging/hio/image.h>
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace {

void Check(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::string ReadFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    Check(input.is_open(), "could not read test fixture");
    return std::string(std::istreambuf_iterator<char>(input), {});
}

void WriteFile(const fs::path& path, const std::string& contents)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << contents;
    Check(static_cast<bool>(output), "could not write test input");
}

GfVec3d WorldPosition(const UsdStageRefPtr& stage, const SdfPath& path, const GfVec3d& local = GfVec3d(0),
    UsdTimeCode time = UsdTimeCode::Default())
{
    const auto prim = stage->GetPrimAtPath(path);
    Check(static_cast<bool>(prim), path.GetText());
    return UsdGeomXformCache(time).GetLocalToWorldTransform(prim).Transform(local);
}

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

void CheckInvalidScene(const fs::path& scratch, const std::string& fixture, const std::string& original,
    const std::string& replacement, const std::string& diagnostic,
    const SdfLayer::FileFormatArguments& args = {})
{
    auto invalid = fixture;
    const auto marker = invalid.find(original);
    Check(marker != std::string::npos, "invalid-scene fixture marker");
    invalid.replace(marker, original.size(), replacement);
    const auto path = scratch / "invalid-scene.fbx";
    WriteFile(path, invalid);
    const TfErrorMark mark;
    const auto layer = SdfLayer::FindOrOpen(path.string(), args);
    const bool diagnosed = std::any_of(mark.begin(), mark.end(),
        [&](const TfError& error) { return error.GetCommentary().find(diagnostic) != std::string::npos; });
    mark.Clear();
    fs::remove(path);
    Check(!layer && diagnosed, diagnostic.c_str());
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

void CheckAnimationSamples(
    const UsdStageRefPtr& stage, const SdfPath& path, const std::vector<double>& expected)
{
    const auto prim = stage->GetPrimAtPath(path);
    std::vector<double> samples;
    Check(prim && prim.GetAttribute(TfToken("xformOp:transform")).GetTimeSamples(&samples)
            && std::equal(samples.begin(), samples.end(), expected.begin(), expected.end(),
                [](double actual, double wanted) { return GfIsClose(actual, wanted, 1e-9); }),
        "transform sample times");
}

void CheckTravelAnimation(const UsdStageRefPtr& stage)
{
    Check(stage && stage->HasAuthoredTimeCodeRange() && stage->GetStartTimeCode() == 7.5
            && stage->GetEndTimeCode() == 11.25 && stage->GetFramesPerSecond() == 30
            && stage->GetTimeCodesPerSecond() == 30,
        "source frame rate and nonzero fractional playback range");
    const SdfPath mover("/Root/Scene/Mover");
    const auto geometry = mover.AppendChild(TfToken("Geometry"));
    const auto compensated = mover.AppendChild(TfToken("Compensated"));
    const auto regular = mover.AppendChild(TfToken("Regular"));
    const std::vector<double> expected{7.5, 8.5, 9.5, 10.5, 11.25};
    CheckAnimationSamples(stage, mover, expected);
    CheckAnimationSamples(stage, geometry, expected);
    CheckAnimationSamples(stage, compensated, expected);
    CheckAnimationSamples(stage, regular, {});
    CheckAnimationSamples(stage, SdfPath("/Root"), {});
    Check(GfIsClose(WorldPosition(stage, mover), {1, 0, 0}, 1e-9), "static default transform");
    Check(GfIsClose(WorldPosition(stage, mover, {0, 0, 0}, 8.5), {1.4, 0, 0}, 1e-9),
        "source centimeters and animated translation");
    // At the stop time the parent has scale 2.5 along X and translates by 250 cm.
    // The 80 cm geometry offset inherits scale, while the compensated child's own X basis does not.
    Check(GfIsClose(WorldPosition(stage, geometry, {0, 0, 0}, 11.25), {4.5, 0, 0}, 1e-9),
        "animated geometric translation");
    Check(GfIsClose(WorldPosition(stage, compensated, {100, 0, 0}, 11.25), {6, 1, 0}, 1e-9),
        "animated scale compensation and geometric transform isolation");
    Check(GfIsClose(WorldPosition(stage, regular, {100, 0, 0}, 11.25), {7.5, 1, 0}, 1e-9),
        "standard animated parent composition");
}

void CheckAnimation(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const auto stage = UsdStage::Open(file);
    CheckTravelAnimation(stage);
    const auto metadata = SdfLayer::OpenAsAnonymous(file, true);
    Check(metadata && metadata->GetRootPrims().empty() && metadata->GetDefaultPrim() == TfToken("Root")
            && metadata->GetStartTimeCode() == 7.5 && metadata->GetEndTimeCode() == 11.25
            && metadata->GetTimeCodesPerSecond() == 30 && metadata->GetFramesPerSecond() == 30,
        "metadata-only animation timing");

    const SdfPath mover("/Root/Scene/Mover");
    const auto travel = UsdStage::Open(
        SdfLayer::CreateIdentifier(file, {{"sampleRate", "20"}, {"animationStack", "Travel"}}));
    Check(travel && travel->GetTimeCodesPerSecond() == 30 && travel->GetStartTimeCode() == 7.5
            && travel->GetEndTimeCode() == 11.25 && travel->GetRootLayer() != stage->GetRootLayer(),
        "custom sampling preserves timing and has distinct layer identity");
    CheckAnimationSamples(travel, mover, {7.5, 9, 10.5, 11.25});
    Check(GfIsClose(WorldPosition(travel, mover, {0, 0, 0}, 9), {1.6, 0, 0}, 1e-9),
        "custom sample evaluates the corresponding source time");

    const auto turnId =
        SdfLayer::CreateIdentifier(file, {{"animationStack", "Turn Left"}, {"sampleRate", "16"}});
    const auto turn = UsdStage::Open(turnId);
    Check(turn && turn->GetStartTimeCode() == -3.75 && turn->GetEndTimeCode() == 0
            && turn->GetRootLayer() != travel->GetRootLayer(),
        "named take with negative start");
    CheckAnimationSamples(turn, mover, {-3.75, -1.875, 0});
    const double diagonal = std::sqrt(0.5);
    Check(GfIsClose(WorldPosition(turn, mover, {100, 0, 0}, -1.875), {1 + diagonal, 0, -diagonal}, 1e-9),
        "rotation evaluated at subframe");

    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"animation", "false"}}));
    Check(disabled && !disabled->HasAuthoredTimeCodeRange()
            && !disabled->GetRootLayer()->HasTimeCodesPerSecond(),
        "static import of an animated asset");
    CheckAnimationSamples(disabled, mover, {});
    Check(GfIsClose(WorldPosition(disabled, mover, {100, 0, 0}, 11.25), {2, 0, 0}, 1e-9),
        "animation opt-out keeps the source pose");

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(24);
    const auto reference = host->OverridePrim(SdfPath("/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Payload"));
    Check(reference.GetReferences().AddReference(turnId, SdfPath(), SdfLayerOffset(10, 2)),
        "named animation reference with offset and scale");
    Check(payload.GetPayloads().AddPayload(file), "default animation payload");
    CheckAnimationSamples(host, SdfPath("/Reference/Scene/Mover"), {4, 7, 10});
    Check(GfIsClose(WorldPosition(host, SdfPath("/Reference/Scene/Mover"), {100, 0, 0}, 7),
              {1 + diagonal, 0, -diagonal}, 1e-9),
        "referenced samples follow USD time-code units and layer offset");
    Check(GfIsClose(WorldPosition(host, SdfPath("/Payload/Scene/Mover"), {0, 0, 0}, 9), {2.5, 0, 0}, 1e-9)
            && !host->HasAuthoredTimeCodeRange(),
        "payload samples retime into the host with its own playback range");

    const auto exported = scratch / "animation-export.usda";
    Check(stage->GetRootLayer()->Export(exported.string()), "animated USDA export");
    CheckTravelAnimation(UsdStage::Open(exported.string()));
    fs::remove(exported);

    const std::array<SdfLayer::FileFormatArguments, 5> invalidArgs{
        {{{"animation", "yes"}}, {{"animationStack", "Missing"}}, {{"sampleRate", "0"}},
            {{"sampleRate", "30fps"}}, {{"sampleRate", "1000000"}}}};
    for (const auto& args : invalidArgs) {
        const TfErrorMark mark;
        Check(!SdfLayer::FindOrOpen(file, args) && !mark.IsClean(), "invalid animation option is diagnosed");
        mark.Clear();
    }

    const auto contents = ReadFile(fixture);
    CheckInvalidScene(scratch, contents, "AnimStack::Turn Left", "AnimStack::Travel",
        "ambiguous animation stack", {{"animationStack", "Travel"}});
    CheckInvalidScene(scratch, contents, "17319809250", "0", "invalid animation stack time range");
    CheckInvalidScene(scratch, contents, "a: 1,2.5", "a: 1,0", "at time code 11.250000");

    const auto path = scratch / "animation-reload.fbx";
    WriteFile(path, contents);
    const auto reloaded =
        UsdStage::Open(SdfLayer::CreateIdentifier(path.string(), {{"animationStack", "Travel"}}));
    CheckTravelAnimation(reloaded);
    auto unbounded = contents;
    const auto stop = unbounded.find("17319809250");
    const auto start = unbounded.find("11546539500");
    const auto values = unbounded.find("a: 100,250");
    Check(start != std::string::npos && stop != std::string::npos && values != std::string::npos,
        "animation reload fixture markers");
    unbounded.replace(values, 10, "a: 100,280");
    unbounded.replace(stop, 11, "0");
    unbounded.replace(start, 11, "0");
    WriteFile(path, unbounded);
    Check(reloaded->GetRootLayer()->Reload(true), "animation reload with key-derived range");
    Check(reloaded->GetStartTimeCode() == 7.5 && reloaded->GetEndTimeCode() == 11.25
            && GfIsClose(WorldPosition(reloaded, mover, {0, 0, 0}, 11.25), {2.8, 0, 0}, 1e-9),
        "key-derived range and reevaluated transform after reload");
    WriteFile(path, "truncated input");
    const TfErrorMark mark;
    Check(!reloaded->GetRootLayer()->Reload(true) && !mark.IsClean(),
        "invalid animated reload reports failure");
    mark.Clear();
    Check(GfIsClose(WorldPosition(reloaded, mover, {0, 0, 0}, 11.25), {2.8, 0, 0}, 1e-9),
        "failed reload preserves previous animation");
    fs::remove(path);
}

void CheckMaterialBinding(const UsdStageRefPtr& stage, const SdfPath& primPath, const SdfPath& materialPath)
{
    const auto prim = stage->GetPrimAtPath(primPath);
    UsdRelationship binding;
    const auto material = UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial({}, &binding, false);
    Check(binding && binding.GetPrim().HasAPI<UsdShadeMaterialBindingAPI>() && material
            && material.GetPath() == materialPath,
        primPath.GetText());
}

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

void CheckSceneElements(const UsdStageRefPtr& stage, const SdfPath& root, const GfVec3d& offset = GfVec3d(0))
{
    Check(stage, "open the scene fixture");
    const auto perspectivePath = root.AppendPath(SdfPath("Scene/Perspective/Camera"));
    const auto perspective = UsdGeomCamera::Get(stage, perspectivePath);
    Check(static_cast<bool>(perspective), "perspective camera schema");
    const auto camera = perspective.GetCamera(UsdTimeCode::Default());
    const auto frustum = camera.GetFrustum();
    Check(camera.GetProjection() == GfCamera::Perspective && std::abs(camera.GetFocalLength() - 0.5) < 1e-6
            && std::abs(camera.GetHorizontalAperture() - 0.381) < 1e-6
            && std::abs(camera.GetVerticalAperture() - 0.1905) < 1e-6
            && camera.GetClippingRange() == GfRange1f(0.25f, 40.0f)
            && std::abs(frustum.GetWindow().GetMax()[0] - 0.381) < 1e-6,
        "perspective camera focal length, field of view and meter clipping range");
    Check(GfIsClose(frustum.GetPosition(), GfVec3d(1.5, 3, -2) + offset, 1e-8)
            && GfIsClose(frustum.ComputeViewDirection(), GfVec3d(1, 0, 0), 1e-8)
            && GfIsClose(frustum.ComputeUpVector(), GfVec3d(0, 0, -1), 1e-8),
        "perspective camera position and optical axes");
    Check(GfIsClose(
              WorldPosition(stage, perspectivePath, GfVec3d(0), 11.25), GfVec3d(1.8, 3, -2) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, root.AppendPath(SdfPath("Scene/Perspective/Camera_1"))),
                GfVec3d(1, 4, -2) + offset, 1e-8),
        "animated camera geometry and independent FBX child");

    const auto ortho = UsdGeomCamera::Get(stage, root.AppendPath(SdfPath("Scene/Scene/Ortho/Camera")));
    Check(static_cast<bool>(ortho), "orthographic camera schema");
    const auto orthoCamera = ortho.GetCamera(UsdTimeCode::Default());
    Check(orthoCamera.GetProjection() == GfCamera::Orthographic
            && GfIsClose(orthoCamera.GetFrustum().GetWindow().GetSize(), GfVec2d(2.4, 1.2), 1e-8)
            && orthoCamera.GetClippingRange() == GfRange1f(0.1f, 50.0f),
        "orthographic meter view size and clipping range");

    const auto sunPath = root.AppendPath(SdfPath("Scene/Sun/Light"));
    const auto sun = UsdLuxDistantLight::Get(stage, sunPath);
    const UsdLuxLightAPI sunInputs(sun.GetPrim());
    GfVec3f color;
    float intensity = 0, angle = 0, softness = 0;
    bool enabled = false;
    Check(sun && sunInputs.GetColorAttr().Get(&color) && color == GfVec3f(0.25f, 0.5f, 1.0f)
            && sunInputs.GetIntensityAttr().Get(&intensity) && intensity == 2.5f
            && sun.GetAngleAttr().Get(&angle) && angle == 0.0f
            && UsdLuxShadowAPI(sun.GetPrim()).GetShadowEnableAttr().Get(&enabled) && enabled,
        "directional light parameters and shadow API");
    Check(GfIsClose(WorldPosition(stage, sunPath, GfVec3d(0, 0, -100)) - offset, GfVec3d(0, 0, 1), 1e-8),
        "directional light emission axis");

    const auto spotPath = root.AppendPath(SdfPath("Scene/Scene/Spot/Light"));
    const auto spot = UsdLuxSphereLight::Get(stage, spotPath);
    const UsdLuxShapingAPI shaping(spot.GetPrim());
    Check(spot && shaping && spot.GetTreatAsPointAttr().Get(&enabled) && enabled
            && shaping.GetShapingConeAngleAttr().Get(&angle) && angle == 30.0f
            && shaping.GetShapingConeSoftnessAttr().Get(&softness) && std::abs(softness - 0.6f) < 1e-6f,
        "spot light cone and point emitter");
    Check(GfIsClose(WorldPosition(stage, spotPath, GfVec3d(0, 0, -100)) - offset, GfVec3d(1, 0, 0), 1e-8),
        "rotated spot emission axis");
    const auto lightChild = spotPath.GetParentPath().AppendChild(TfToken("Light_1"));
    Check(static_cast<bool>(UsdGeomXform::Get(stage, lightChild)),
        "the light attachment and a colliding source child stay under their FBX model");
    const auto point = UsdLuxSphereLight::Get(stage, root.AppendPath(SdfPath("Scene/Point/Light")));
    Check(point && point.GetTreatAsPointAttr().Get(&enabled) && enabled
            && UsdLuxLightAPI(point.GetPrim()).GetIntensityAttr().Get(&intensity) && intensity == 0.0f,
        "disabled point light");
    const auto globe = UsdLuxSphereLight::Get(stage, root.AppendPath(SdfPath("Scene/Globe/Light")));
    Check(UsdLuxRectLight::Get(stage, root.AppendPath(SdfPath("Scene/Panel/Light"))) && globe
            && globe.GetTreatAsPointAttr().Get(&enabled) && !enabled
            && stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Volume")))
            && !stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Volume/Light"))),
        "rectangular and spherical area lights and skipped volume emitter");
}

void CheckSceneInstances(
    const UsdStageRefPtr& stage, const SdfPath& root, bool instanced, const GfVec3d& offset = GfVec3d(0))
{
    const auto first = stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/First/Geometry")));
    const auto second = stage->GetPrimAtPath(root.AppendPath(SdfPath("Scene/Second/Geometry")));
    const auto firstMesh = UsdGeomMesh(first.GetChild(TfToken("Mesh")));
    const auto secondMesh = UsdGeomMesh(second.GetChild(TfToken("Mesh")));
    Check(first && second && firstMesh && secondMesh && first.IsInstance() == instanced
            && second.IsInstance() == instanced && firstMesh.GetPrim().IsInstanceProxy() == instanced,
        "shared mesh instance and proxy");
    const auto sourceScope = UsdGeomScope::Get(stage, root.AppendChild(TfToken("__Prototypes")));
    if (instanced) {
        Check(first.GetPrototype() == second.GetPrototype() && first.GetPrototype(),
            "both meshes use a single native prototype");
        Check(sourceScope && sourceScope.GetPrim().IsAbstract(), "fixed mesh source scope stays abstract");
    } else {
        Check(!sourceScope, "expanded meshes do not need a prototype scope");
    }
    Check(static_cast<bool>(UsdGeomXform::Get(stage, root.AppendPath(SdfPath("Scene/__Prototypes")))),
        "prototype scope name collision preserves the source model");
    VtVec3fArray points;
    VtIntArray indices;
    Check(firstMesh.GetPointsAttr().Get(&points)
            && points == VtVec3fArray({{0, 0, 0}, {100, 0, 0}, {0, 100, 0}})
            && secondMesh.GetFaceVertexIndicesAttr().Get(&indices) && indices == VtIntArray({0, 1, 2}),
        "instanced mesh points and topology");
    Check(GfIsClose(WorldPosition(stage, firstMesh.GetPath(), GfVec3d(100, 0, 0)),
              GfVec3d(2, 0.5, 0) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, secondMesh.GetPath(), GfVec3d(100, 0, 0)),
                GfVec3d(1, 1, -2) + offset, 1e-8)
            && GfIsClose(WorldPosition(stage, root.AppendPath(SdfPath("Scene/First/Child"))),
                GfVec3d(1, 0, 0) + offset, 1e-8),
        "instance model and geometry transforms remain independent");
    CheckMaterialBinding(stage, firstMesh.GetPath(), root.AppendPath(SdfPath("Materials/Material_0")));
    CheckMaterialBinding(stage, secondMesh.GetPath(), root.AppendPath(SdfPath("Materials/Material_1")));
}

void CheckScene(const fs::path& fixture, const fs::path& scratch)
{
    const auto file = fixture.string();
    const SdfPath root("/Root");
    const auto stage = UsdStage::Open(file);
    CheckSceneElements(stage, root);
    CheckSceneInstances(stage, root, true);

    const auto host = UsdStage::CreateInMemory();
    host->SetTimeCodesPerSecond(30);
    const auto parent = UsdGeomXform::Define(host, SdfPath("/Parent"));
    const GfVec3d offset(3, 4, 5);
    Check(parent.AddTranslateOp().Set(offset), "scene composition host transform");
    const auto reference = host->OverridePrim(SdfPath("/Parent/Reference"));
    const auto payload = host->OverridePrim(SdfPath("/Parent/Payload"));
    Check(reference.GetReferences().AddReference(file) && payload.GetPayloads().AddPayload(file),
        "compose scene reference and payload");
    for (const auto& composedRoot : {reference.GetPath(), payload.GetPath()}) {
        CheckSceneElements(host, composedRoot, offset);
        CheckSceneInstances(host, composedRoot, true, offset);
    }
    const auto firstGeometry = reference.GetPath().AppendPath(SdfPath("Scene/First/Geometry"));
    const auto firstInstance = host->GetPrimAtPath(firstGeometry);
    const auto secondInstance =
        host->GetPrimAtPath(reference.GetPath().AppendPath(SdfPath("Scene/Second/Geometry")));
    Check(firstInstance.SetInstanceable(false) && !firstInstance.IsInstance() && secondInstance.IsInstance()
            && !firstInstance.GetChild(TfToken("Mesh")).IsInstanceProxy(),
        "USD override makes one shared mesh editable");

    const auto opticPaths = {SdfPath("Scene/Perspective/Camera"), SdfPath("Scene/Scene/Spot/Light")};
    for (const auto& relativePath : opticPaths) {
        const auto attachment = reference.GetPath().AppendPath(relativePath);
        const auto modelPath = attachment.GetParentPath();
        const auto position = WorldPosition(host, attachment);
        const UsdGeomXform model(host->GetPrimAtPath(modelPath));
        GfMatrix4d matrix;
        bool resetsXformStack = false;
        Check(model.GetLocalTransformation(&matrix, &resetsXformStack) && !resetsXformStack,
            "read composed optic model transform");
        matrix.SetTranslateOnly(matrix.ExtractTranslation() + GfVec3d(100, 0, 0));
        Check(model.MakeMatrixXform().Set(matrix)
                && GfIsClose(WorldPosition(host, attachment), position + GfVec3d(1, 0, 0), 1e-8),
            "camera and light attachments follow USD overrides on their models");
    }

    const auto disabled = UsdStage::Open(SdfLayer::CreateIdentifier(
        file, {{"cameras", "false"}, {"lights", "false"}, {"instancing", "false"}}));
    Check(disabled && !disabled->GetPrimAtPath(SdfPath("/Root/Scene/Perspective/Camera"))
            && !disabled->GetPrimAtPath(SdfPath("/Root/Scene/Scene/Spot/Light"))
            && UsdGeomXform::Get(disabled, SdfPath("/Root/Scene/Perspective/Camera_1"))
            && UsdGeomXform::Get(disabled, SdfPath("/Root/Scene/Scene/Spot/Light_1")),
        "disabling optics only removes the generated attachments, preserving source child paths");
    CheckSceneInstances(disabled, root, false);

    const auto exported = scratch / "scene.usdc";
    Check(stage->GetRootLayer()->Export(exported.string()), "export scene to USDC");
    const auto reopened = UsdStage::Open(exported.string());
    CheckSceneElements(reopened, root);
    CheckSceneInstances(reopened, root, true);
    const auto contents = ReadFile(fixture);
    auto leftHandedFov = contents;
    const std::string frontSign = R"("FrontAxisSign", "int", "Integer", "", -1)";
    const std::string apertureMode = R"("ApertureMode", "enum", "", "", 3)";
    leftHandedFov.replace(
        leftHandedFov.find(frontSign), frontSign.size(), R"("FrontAxisSign", "int", "Integer", "", 1)");
    leftHandedFov.replace(leftHandedFov.find(apertureMode), apertureMode.size(),
        R"("ApertureMode", "enum", "", "", 1
            P: "FieldOfView", "double", "Number", "A", 60)");
    const auto alternate = scratch / "scene-field-of-view.fbx";
    WriteFile(alternate, leftHandedFov);
    const auto alternateStage = UsdStage::Open(alternate.string());
    Check(alternateStage, "open a left-handed scene with a field-of-view camera");
    const auto alternateCamera =
        UsdGeomCamera::Get(alternateStage, SdfPath("/Root/Scene/Perspective/Camera"));
    Check(static_cast<bool>(alternateCamera), "read the field-of-view camera");
    const auto frustum = alternateCamera.GetCamera(UsdTimeCode::Default()).GetFrustum();
    Check(std::abs(frustum.GetWindow().GetMax()[0] - std::sqrt(1.0 / 3.0)) < 1e-6
            && std::abs(frustum.GetWindow().GetMax()[1] - std::sqrt(1.0 / 12.0)) < 1e-6
            && GfIsClose(frustum.GetPosition(), GfVec3d(1.5, 3, 2), 1e-8)
            && GfIsClose(frustum.ComputeViewDirection(), GfVec3d(1, 0, 0), 1e-8)
            && GfIsClose(frustum.ComputeUpVector(), GfVec3d(0, 0, 1), 1e-8),
        "horizontal field of view, aspect ratio, and left-handed camera basis");
    CheckInvalidScene(scratch, contents, R"("FarPlane", "double", "Number", "", 4000)",
        R"("FarPlane", "double", "Number", "", 10)", "invalid FBX camera");
    CheckInvalidScene(scratch, contents, R"("InnerAngle", "double", "Number", "A", 24)",
        R"("InnerAngle", "double", "Number", "A", 70)", "invalid FBX light");
}

void CheckLookBindings(const UsdStageRefPtr& stage, const SdfPath& root)
{
    Check(static_cast<bool>(stage), "open the look fixture");
    const auto paint = root.AppendPath(SdfPath("Materials/Material_0"));
    const auto coat = root.AppendPath(SdfPath("Materials/Material_1"));
    const auto panel = root.AppendPath(SdfPath("Scene/Panel/Geometry/Mesh"));
    const auto shared = root.AppendPath(SdfPath("Scene/SharedPanel/Geometry/Mesh"));
    const auto panelMesh = UsdGeomMesh::Get(stage, panel);
    Check(!panelMesh.GetPrim().IsInstanceProxy() && !stage->GetPrimAtPath(shared).IsInstanceProxy(),
        "face material partitions stay editable on both FBX models");
    auto partition = UsdShadeMaterialBindingAPI(panelMesh.GetPrim());
    Check(partition.GetMaterialBindSubsetsFamilyType() == UsdGeomTokens->partition
            && partition.GetMaterialBindSubsets().size() == 2
            && UsdGeomSubset::ValidateFamily(
                panelMesh, UsdGeomTokens->face, TfToken("materialBind"), nullptr),
        "material subsets partition the mesh");
    for (int slot = 0; slot < 2; ++slot) {
        const TfToken name("Material_" + std::to_string(slot));
        const auto subset = UsdGeomSubset::Get(stage, panel.AppendChild(name));
        VtIntArray faces;
        Check(subset.GetIndicesAttr().Get(&faces) && faces == VtIntArray({1 - slot}), "subset indices");
        CheckMaterialBinding(stage, subset.GetPath(), slot == 0 ? paint : coat);
        CheckMaterialBinding(stage, shared.AppendChild(name), slot == 0 ? coat : paint);
    }
    CheckMaterialBinding(stage, root.AppendPath(SdfPath("Scene/Triangle/Geometry/Mesh")),
        root.AppendPath(SdfPath("Materials/Material_0_1")));
    const auto metal = root.AppendPath(SdfPath("Materials/Material_2"));
    CheckMaterialBinding(stage, root.AppendPath(SdfPath("Scene/Metal/Geometry/Mesh")), metal);
    const auto surface = UsdShadeMaterial::Get(stage, coat).ComputeSurfaceSource();
    TfToken id;
    float roughness = 0.0f;
    float opacity = 0.0f;
    Check(surface && surface.GetIdAttr().Get(&id) && id == TfToken("UsdPreviewSurface")
            && surface.GetInput(TfToken("roughness")).Get(&roughness) && roughness == 0.5f
            && surface.GetInput(TfToken("opacity")).Get(&opacity) && opacity == 0.75f,
        "Phong surface output, roughness and opacity");
    const auto metalSurface = UsdShadeMaterial::Get(stage, metal).ComputeSurfaceSource();
    float metallic = 0.0f;
    Check(metalSurface.GetInput(TfToken("metallic")).Get(&metallic) && metallic == 0.75f
            && metalSurface.GetInput(TfToken("roughness")).Get(&roughness) && roughness == 0.125f,
        "explicit PBR metallic and roughness");

    const auto paintMaterial = UsdShadeMaterial::Get(stage, paint);
    const auto graphPath = paint.AppendChild(TfToken("preview"));
    const auto graph = UsdShadeNodeGraph::Get(stage, graphPath);
    SdfPathVector surfaceConnections;
    Check(graph && paintMaterial.GetSurfaceOutput().GetAttr().GetConnections(&surfaceConnections)
            && surfaceConnections == SdfPathVector{graphPath.AppendProperty(TfToken("outputs:surface"))},
        "universal surface connects to the preview NodeGraph");
    const auto paintSurface = paintMaterial.ComputeSurfaceSource();
    Check(paintSurface && paintSurface.GetPath() == graphPath.AppendChild(TfToken("surface")),
        "preview NodeGraph contains the terminal shader");
    GfVec3f color, emission;
    SdfPathVector connections;
    const auto diffuse = paintSurface.GetInput(TfToken("diffuseColor"));
    Check(diffuse.Get(&color) && color == GfVec3f(0.25f, 0.375f, 0.5f)
            && paintSurface.GetInput(TfToken("emissiveColor")).Get(&emission)
            && emission == GfVec3f(0.5f, 1, 2) && diffuse.GetAttr().GetConnections(&connections)
            && connections == SdfPathVector{graphPath.AppendPath(SdfPath("diffuseColorTexture.outputs:rgb"))},
        "Lambert factors and composed shader connection");

    const auto transform =
        UsdShadeShader::Get(stage, graphPath.AppendChild(TfToken("diffuseColorTransform")));
    GfVec2f scale, offset;
    Check(transform.GetInput(TfToken("scale")).Get(&scale) && scale == GfVec2f(0.5f, 0.25f)
            && transform.GetInput(TfToken("translation")).Get(&offset) && offset == GfVec2f(-0.125f),
        "inverse UV transform");
    const auto reader = graphPath.AppendPath(SdfPath("diffuseColorPrimvar.inputs:varname"));
    std::string uvName;
    Check(stage->GetAttributeAtPath(reader).Get(&uvName) && uvName == "Detail_Map"
            && stage
                   ->GetAttributeAtPath(root.AppendPath(
                       SdfPath("Materials/Material_0_1/preview/diffuseColorPrimvar.inputs:varname")))
                   .Get(&uvName)
            && uvName == "st",
        "named UV set follows its primvar on each mesh");
}

SdfAssetPath GetTexture(
    const UsdStageRefPtr& stage, const SdfPath& root, const char* shaderPath, const char* colorSpace)
{
    const auto shader = UsdShadeShader::Get(stage, root.AppendPath(SdfPath(shaderPath)));
    TfToken mode;
    SdfAssetPath file;
    Check(shader && shader.GetInput(TfToken("file")).Get(&file)
            && shader.GetInput(TfToken("sourceColorSpace")).Get(&mode) && mode == TfToken(colorSpace),
        shaderPath);
    return file;
}

void CheckImage(const std::string& path, const std::array<unsigned char, 3>& expected)
{
    Check(!path.empty(), "texture has a resolved asset path");
#ifdef FBX_TEST_HIO
    const auto image = HioImage::OpenForReading(path, 0, 0, HioImage::Raw);
    Check(image && image->GetWidth() == 1 && image->GetHeight() == 1, "Hio opens the 1x1 image");
    HioImage::StorageSpec storage;
    storage.width = storage.height = 1;
    storage.format = HioFormatUNorm8Vec3;
    std::array<unsigned char, 3> pixel{};
    storage.data = pixel.data();
    Check(image->Read(storage) && pixel == expected, "decoded texture pixel");
#else
    const auto asset = ArGetResolver().OpenAsset(ArResolvedPath(path));
    Check(asset && asset->GetSize() > 8, "texture is readable through ArAsset");
#endif
}

SdfAssetPath CheckEmbeddedTexture(const UsdStageRefPtr& stage, const SdfPath& root)
{
    const auto texture = GetTexture(stage, root, "Materials/Material_1/preview/normalTexture", "raw");
    Check(texture.GetAssetPath() == "./look.fbx[images/1.png]", "embedded image path uses the PNG signature");
    CheckImage(texture.GetResolvedPath(), {128, 128, 255});
    return texture;
}

void CheckLookDevelopment(const fs::path& fixtures, const fs::path& scratch)
{
    const auto fixture = fixtures / "look.fbx";
    const auto image = fixtures / "textures" / "swatch.png";
    const SdfPath root("/Root");
    const auto stage = UsdStage::Open(fixture.string());
    CheckLookBindings(stage, root);
    const auto external = GetTexture(stage, root, "Materials/Material_0/preview/diffuseColorTexture", "sRGB");
    Check(external.GetAssetPath() == "./textures/swatch.png", "relative external texture path");
    CheckImage(external.GetResolvedPath(), {64, 128, 192});
    const auto embedded = CheckEmbeddedTexture(stage, root);
    const auto jpeg = GetTexture(stage, root, "Materials/Material_2/preview/roughnessTexture", "raw");
    Check(jpeg.GetAssetPath() == "./look.fbx[images/2.jpg]", "JPEG package entry");
    CheckImage(jpeg.GetResolvedPath(), {96, 96, 96});

    const auto host = UsdStage::CreateInMemory();
    const auto ref = host->OverridePrim(SdfPath("/Referenced"));
    const auto payload = host->OverridePrim(SdfPath("/Payload"));
    Check(ref.GetReferences().AddReference(fixture.string())
            && payload.GetPayloads().AddPayload(fixture.string()),
        "compose textured FBX");
    for (const auto& prim : {ref, payload}) {
        CheckLookBindings(host, prim.GetPath());
        CheckEmbeddedTexture(host, prim.GetPath());
        Check(GetTexture(host, prim.GetPath(), "Materials/Material_0/preview/diffuseColorTexture", "sRGB")
                == external,
            "external texture still anchors to source when composed");
    }

    const auto moveDir = scratch / "look-relocation";
    fs::create_directories(moveDir / "textures");
    const auto moved = moveDir / fixture.filename();
    const auto movedImage = moveDir / "textures" / image.filename();
    fs::copy_file(fixture, moved, fs::copy_options::overwrite_existing);
    fs::copy_file(image, movedImage, fs::copy_options::overwrite_existing);
    const auto movedStage = UsdStage::Open(moved.string());
    const auto movedEmbedded = CheckEmbeddedTexture(movedStage, root);
    Check(movedEmbedded.GetResolvedPath() != embedded.GetResolvedPath(), "embedded image follows the FBX");
    CheckImage(GetTexture(movedStage, root, "Materials/Material_0/preview/diffuseColorTexture", "sRGB")
                   .GetResolvedPath(),
        {64, 128, 192});
    Check(!fs::exists(moveDir / "look.fbm"), "import never creates an FBM directory");

    std::shared_ptr<ArAsset> retained;
    {
        const ArResolverScopedCache cache;
        auto& resolver = ArGetResolver();
        Check(resolver.Resolve(moved.string() + "[images/1.png]").GetPathString()
                == movedEmbedded.GetResolvedPath(),
            "resolve embedded entry through Ar");
        Check(resolver.Resolve(moved.string() + "[images/1.jpg]").empty()
                && resolver.Resolve(moved.string() + "[images/99.png]").empty(),
            "reject wrong extensions and out-of-range entries");
        retained = resolver.OpenAsset(ArResolvedPath(movedEmbedded.GetResolvedPath()));
    }
    const auto contents = ReadFile(fixture);
    auto changed = contents;
    changed.replace(changed.find("Content: , \""), sizeof("Content: , \"") - 1, "Content: , \"QUJD");
    WriteFile(moved, changed);
    Check(movedStage->GetRootLayer()->Reload(true), "reload with unsupported embedded media");
    Check(!movedStage->GetAttributeAtPath(
              SdfPath("/Root/Materials/Material_1/preview/normalTexture.inputs:file"))
            && ArGetResolver().Resolve(movedEmbedded.GetResolvedPath()).empty(),
        "reload drops invalidated image paths and the package resolver sees new content");
    std::array<unsigned char, 8> signature{};
    Check(retained && retained->Read(signature.data(), signature.size(), 0) == signature.size()
            && signature == std::array<unsigned char, 8>{137, 80, 78, 71, 13, 10, 26, 10},
        "previous image buffer survives cache scope and source changes");

    auto archive = SdfZipFileWriter::CreateNew((moveDir / "nested.usdz").string());
    Check(archive && !archive.AddFile(fixture.string(), "scene/look.fbx").empty()
            && !archive.AddFile(image.string(), "scene/textures/swatch.png").empty() && archive.Save(),
        "create a package with adjacent FBX and texture entries");
    const auto nested = UsdStage::Open((moveDir / "nested.usdz").string() + "[scene/look.fbx]");
    CheckLookBindings(nested, root);
    CheckImage(GetTexture(nested, root, "Materials/Material_0/preview/diffuseColorTexture", "sRGB")
                   .GetResolvedPath(),
        {64, 128, 192});
    Check(!nested->GetPrimAtPath(SdfPath("/Root/Materials/Material_1/preview/normalTexture")),
        "nested package omits embedded images on OpenUSD 26.08");

    const auto memory = UsdStage::Open("fbxtest://fixtures/look.fbx");
    CheckLookBindings(memory, root);
    CheckEmbeddedTexture(memory, root);

    fs::remove(movedImage);
    Check(GetTexture(movedStage, root, "Materials/Material_0/preview/diffuseColorTexture", "sRGB")
              .GetResolvedPath()
              .empty(),
        "missing external image keeps an unresolved authored asset path");
    changed = contents;
    const std::string relative = R"(textures\swatch.png)";
    changed.replace(changed.find(relative), relative.size(), "../swatch.png");
    changed.insert(changed.find("    Material: 300"), "    Model: 104, \"Model::Materials\", \"Null\" {}\n");
    changed.insert(changed.find("    C: \"OO\",300,100"), "    C: \"OO\",104,0\n");
    WriteFile(moved, changed);
    Check(movedStage->GetRootLayer()->Reload(true)
            && UsdGeomScope::Get(movedStage, SdfPath("/Root/Materials"))
            && UsdGeomXform::Get(movedStage, SdfPath("/Root/Scene/Materials")),
        "fixed material scope and colliding source model both exist");
    const SdfPath paint("/Root/Materials/Material_0");
    CheckMaterialBinding(movedStage, SdfPath("/Root/Scene/Panel/Geometry/Mesh/Material_0"), paint);
    Check(!movedStage->GetPrimAtPath(paint.AppendPath(SdfPath("preview/diffuseColorTexture"))),
        "asset path outside the layer directory is omitted");
    fs::remove_all(moveDir);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        Check(argc == 5, "expected fixtures, resolver and scratch directories and the plugin library");
        const fs::path fixtures(argv[1]);
        const fs::path scratch(argv[3]);
        const auto fixture = fixtures / "triangle.fbx";
        const auto invalid = (fixtures / "invalid.fbx").string();

        PlugRegistry::GetInstance().RegisterPlugins(argv[2]);
        const auto format = SdfFileFormat::FindByExtension("fbx");
        Check(format && format->GetFormatId() == TfToken("openstrata-fbx")
                && format->GetTarget() == TfToken("usd"),
            "plugin discovery");
        const auto plugin = PlugRegistry::GetInstance().GetPluginWithName("usdFbxFileFormat");
        Check(plugin && fs::equivalent(plugin->GetPath(), argv[4]), "plugin library path");
        Check(format->SupportsReading() && !format->SupportsWriting() && !format->SupportsEditing(),
            "read-only registry capabilities");
        Check(format->CanRead(fixture.string()) && !format->CanRead(invalid), "CanRead");

        const auto stage = UsdStage::Open(fixture.string());
        CheckTriangle(stage);
        Check(!stage->GetRootLayer()->PermissionToEdit() && !stage->GetRootLayer()->PermissionToSave(),
            "read-only layer permissions");
        const auto rejected = scratch / "rejected.fbx";
        {
            const TfErrorMark mark;
            Check(!stage->GetRootLayer()->Export(rejected.string()) && !fs::exists(rejected),
                "FBX export is refused");
            Check(!SdfLayer::FindOrOpen(invalid) && !mark.IsClean(), "invalid FBX is diagnosed");
            mark.Clear();
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"skinning", "invalid"}}) && !mark.IsClean(),
                "invalid skinning argument is diagnosed");
            mark.Clear();
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"blendShapes", "invalid"}}) && !mark.IsClean(),
                "invalid blend shape argument is diagnosed");
            mark.Clear();
        }
        const auto explicitTarget = SdfLayer::FindOrOpen(fixture.string(), {{"target", "usd"}});
        Check(explicitTarget && get_pointer(explicitTarget) == get_pointer(stage->GetRootLayer()),
            "OpenUSD target selector");
        std::string usda;
        Check(
            stage->GetRootLayer()->ExportToString(&usda) && usda.starts_with("#usda"), "USDA serialization");
        for (const auto* basename : {"triangle-export.usda", "triangle-export.usdc"}) {
            const auto exported = scratch / basename;
            Check(stage->GetRootLayer()->Export(exported.string()), basename);
            CheckTriangle(UsdStage::Open(exported.string()));
            fs::remove(exported);
        }

        const auto metadata = SdfLayer::OpenAsAnonymous(fixture.string(), true);
        Check(metadata && metadata->GetDefaultPrim() == TfToken("Root") && metadata->GetRootPrims().empty(),
            "metadata-only read");
        CheckComposition(fixture.string());
        CheckReload(fixture, scratch);
        CheckAnimation(fixtures / "animation.fbx", scratch);
        CheckSkinning(fixtures / "skinning.fbx", scratch);
        CheckBlendShapes(fixtures / "blend-shapes.fbx", scratch);
        CheckScene(fixtures / "scene.fbx", scratch);
        CheckLookDevelopment(fixtures, scratch);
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

        CheckTriangle(UsdStage::Open("fbxtest://memory.fbx"));
        std::vector<std::future<void>> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back(std::async(std::launch::async,
                [i] { CheckTriangle(UsdStage::Open("fbxtest://parallel" + std::to_string(i) + ".fbx")); }));
        }
        for (auto& worker : workers) {
            worker.get();
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
