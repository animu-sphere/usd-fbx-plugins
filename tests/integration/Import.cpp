// SPDX-License-Identifier: Apache-2.0
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>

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

GfVec3d WorldPosition(const UsdStageRefPtr& stage, const SdfPath& path,
    const GfVec3d& local = GfVec3d(0))
{
    const auto prim = stage->GetPrimAtPath(path);
    Check(static_cast<bool>(prim), path.GetText());
    return UsdGeomXformCache().GetLocalToWorldTransform(prim).Transform(local);
}

void CheckTriangle(const UsdStageRefPtr& stage)
{
    Check(static_cast<bool>(stage), "could not open the FBX stage");
    Check(stage->GetDefaultPrim().GetPath() == SdfPath("/Root"), "default prim");
    Check(UsdGeomGetStageUpAxis(stage) == UsdGeomTokens->y, "Y-up");
    Check(UsdGeomGetStageMetersPerUnit(stage) == 1.0, "meter units");
    const auto base = SdfPath("/Root/Triangle");
    const auto meshPath = base.AppendPath(SdfPath("Geometry/Mesh"));
    const auto mesh = UsdGeomMesh::Get(stage, meshPath);
    VtVec3fArray points;
    VtIntArray counts, indices;
    Check(mesh && mesh.GetPointsAttr().Get(&points)
        && points == VtVec3fArray({{0, 0, 0}, {100, 0, 0}, {0, 100, 0}}), "mesh points");
    Check(mesh.GetFaceVertexCountsAttr().Get(&counts) && counts == VtIntArray({3}), "polygon size");
    Check(mesh.GetFaceVertexIndicesAttr().Get(&indices)
        && indices == VtIntArray({0, 1, 2}), "polygon winding");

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

void CheckComposition(const std::string& fixture)
{
    const auto stage = UsdStage::CreateInMemory();
    UsdGeomSetStageUpAxis(stage, UsdGeomTokens->y);
    UsdGeomSetStageMetersPerUnit(stage, 1.0);
    const auto parent = UsdGeomXform::Define(stage, SdfPath("/Parent"));
    Check(parent.AddTranslateOp().Set(GfVec3d(10, 0, 0)), "parent translation");
    const auto reference = stage->OverridePrim(SdfPath("/Parent/Referenced"));
    Check(reference.GetReferences().AddReference(fixture), "default-prim reference");
    const auto meshPath = SdfPath("/Parent/Referenced/Triangle/Geometry/Mesh");
    Check(GfIsClose(WorldPosition(stage, meshPath), {11, 0, -0.5}, 1e-9), "reference transform");
    const auto over = stage->OverridePrim(meshPath);
    Check(UsdGeomImageable(over).CreateVisibilityAttr().Set(UsdGeomTokens->invisible), "USD override");

    const auto payload = stage->OverridePrim(SdfPath("/Payload"));
    stage->Unload(payload.GetPath());
    Check(payload.GetPayloads().AddPayload(fixture), "default-prim payload");
    const auto payloadMesh = SdfPath("/Payload/Triangle/Geometry/Mesh");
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
    Check(GfIsClose(WorldPosition(stage, SdfPath("/Root/Triangle")), {2, 0, 0}, 1e-9), "reloaded values");

    WriteFile(path, "truncated input");
    const TfErrorMark mark;
    Check(!layer->Reload(true) && !mark.IsClean(), "invalid reload reports failure");
    mark.Clear();
    Check(GfIsClose(WorldPosition(stage, SdfPath("/Root/Triangle")), {2, 0, 0}, 1e-9),
        "invalid reload keeps the previous layer");
    fs::remove(path);
}

} // namespace

int main(int argc, char** argv)
{
    try {
        Check(argc == 4, "expected fixtures, resolver and scratch directories");
        const fs::path fixtures(argv[1]);
        const fs::path scratch(argv[3]);
        const auto fixture = fixtures / "triangle.fbx";
        const auto invalid = (fixtures / "invalid.fbx").string();

        PlugRegistry::GetInstance().RegisterPlugins(argv[2]);
        const auto format = SdfFileFormat::FindByExtension("fbx");
        Check(format && format->GetFormatId() == TfToken("openstrata-fbx")
            && format->GetTarget() == TfToken("usd"), "plugin discovery");
        Check(format->SupportsReading() && !format->SupportsWriting()
            && !format->SupportsEditing(), "read-only registry capabilities");
        Check(format->CanRead(fixture.string()) && !format->CanRead(invalid), "CanRead");

        const auto stage = UsdStage::Open(fixture.string());
        CheckTriangle(stage);
        Check(!stage->GetRootLayer()->PermissionToEdit()
            && !stage->GetRootLayer()->PermissionToSave(), "read-only layer permissions");
        const auto rejected = scratch / "rejected.fbx";
        {
            const TfErrorMark mark;
            Check(!stage->GetRootLayer()->Export(rejected.string()) && !fs::exists(rejected),
                "FBX export is refused");
            Check(!SdfLayer::FindOrOpen(invalid) && !mark.IsClean(), "invalid FBX is diagnosed");
            mark.Clear();
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"sampleRate", "60"}})
                && !mark.IsClean(), "unimplemented argument is diagnosed");
            mark.Clear();
        }
        const auto explicitTarget = SdfLayer::FindOrOpen(fixture.string(), {{"target", "usd"}});
        Check(explicitTarget && get_pointer(explicitTarget) == get_pointer(stage->GetRootLayer()),
            "OpenUSD target selector");
        std::string usda;
        Check(stage->GetRootLayer()->ExportToString(&usda) && usda.starts_with("#usda"), "USDA serialization");
        const auto exported = scratch / "triangle-export.usda";
        Check(stage->GetRootLayer()->Export(exported.string()), "USDA export");
        CheckTriangle(UsdStage::Open(exported.string()));
        fs::remove(exported);

        const auto metadata = SdfLayer::OpenAsAnonymous(fixture.string(), true);
        Check(metadata && metadata->GetDefaultPrim() == TfToken("Root")
            && metadata->GetRootPrims().empty(), "metadata-only read");
        CheckComposition(fixture.string());
        CheckReload(fixture, scratch);

        CheckTriangle(UsdStage::Open("fbxtest://memory.fbx"));
        std::vector<std::future<void>> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back(std::async(std::launch::async, [i] {
                CheckTriangle(UsdStage::Open("fbxtest://parallel" + std::to_string(i) + ".fbx"));
            }));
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
