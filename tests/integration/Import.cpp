// SPDX-License-Identifier: Apache-2.0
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
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/metrics.h>
#include <pxr/usd/usdGeom/primvarsAPI.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/nodeGraph.h>
#include <pxr/usd/usdShade/shader.h>

#ifdef FBX_TEST_HIO
#include <pxr/imaging/hio/image.h>
#endif

#include <algorithm>
#include <array>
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

GfVec3d WorldPosition(const UsdStageRefPtr& stage, const SdfPath& path, const GfVec3d& local = GfVec3d(0))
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
    const auto meshPath = root.AppendPath(SdfPath("Surface/Geometry/Mesh"));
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
    const auto scaled = root.AppendChild(TfToken("Scaled"));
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
    const auto pivots = root.AppendChild(TfToken("Pivots"));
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
    const std::string& replacement, const std::string& diagnostic)
{
    auto invalid = fixture;
    const auto marker = invalid.find(original);
    Check(marker != std::string::npos, "invalid-scene fixture marker");
    invalid.replace(marker, original.size(), replacement);
    const auto path = scratch / "invalid-scene.fbx";
    WriteFile(path, invalid);
    const TfErrorMark mark;
    const auto layer = SdfLayer::FindOrOpen(path.string());
    const bool diagnosed = std::any_of(mark.begin(), mark.end(),
        [&](const TfError& error) { return error.GetCommentary().find(diagnostic) != std::string::npos; });
    mark.Clear();
    fs::remove(path);
    Check(!layer && diagnosed, diagnostic.c_str());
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

void CheckMaterialBinding(const UsdStageRefPtr& stage, const SdfPath& primPath, const SdfPath& materialPath)
{
    const auto prim = stage->GetPrimAtPath(primPath);
    const auto material = UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial();
    Check(prim.HasAPI<UsdShadeMaterialBindingAPI>() && material && material.GetPath() == materialPath,
        primPath.GetText());
}

void CheckLookBindings(const UsdStageRefPtr& stage, const SdfPath& root)
{
    Check(static_cast<bool>(stage), "open the look fixture");
    const auto paint = root.AppendPath(SdfPath("Materials/Material_0"));
    const auto coat = root.AppendPath(SdfPath("Materials/Material_1"));
    const auto panel = root.AppendPath(SdfPath("Panel/Geometry/Mesh"));
    const auto shared = root.AppendPath(SdfPath("SharedPanel/Geometry/Mesh"));
    const auto panelMesh = UsdGeomMesh::Get(stage, panel);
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
    CheckMaterialBinding(stage, root.AppendPath(SdfPath("Triangle/Geometry/Mesh")),
        root.AppendPath(SdfPath("Materials/Material_0_1")));
    const auto metal = root.AppendPath(SdfPath("Materials/Material_2"));
    CheckMaterialBinding(stage, root.AppendPath(SdfPath("Metal/Geometry/Mesh")), metal);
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
            && movedStage->GetPrimAtPath(SdfPath("/Root/Materials")).GetTypeName() == TfToken("Xform"),
        "material scope does not rename a colliding FBX model");
    const SdfPath paint("/Root/Materials_1/Material_0");
    CheckMaterialBinding(movedStage, SdfPath("/Root/Panel/Geometry/Mesh/Material_0"), paint);
    Check(!movedStage->GetPrimAtPath(paint.AppendPath(SdfPath("preview/diffuseColorTexture"))),
        "asset path outside the layer directory is omitted");
    fs::remove_all(moveDir);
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
                && format->GetTarget() == TfToken("usd"),
            "plugin discovery");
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
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"sampleRate", "60"}}) && !mark.IsClean(),
                "unimplemented argument is diagnosed");
            mark.Clear();
        }
        const auto explicitTarget = SdfLayer::FindOrOpen(fixture.string(), {{"target", "usd"}});
        Check(explicitTarget && get_pointer(explicitTarget) == get_pointer(stage->GetRootLayer()),
            "OpenUSD target selector");
        std::string usda;
        Check(
            stage->GetRootLayer()->ExportToString(&usda) && usda.starts_with("#usda"), "USDA serialization");
        const auto exported = scratch / "triangle-export.usda";
        Check(stage->GetRootLayer()->Export(exported.string()), "USDA export");
        CheckTriangle(UsdStage::Open(exported.string()));
        fs::remove(exported);

        const auto metadata = SdfLayer::OpenAsAnonymous(fixture.string(), true);
        Check(metadata && metadata->GetDefaultPrim() == TfToken("Root") && metadata->GetRootPrims().empty(),
            "metadata-only read");
        CheckComposition(fixture.string());
        CheckReload(fixture, scratch);
        CheckLookDevelopment(fixtures, scratch);
        const auto staticScene = fixtures / "static-scene.fbx";
        CheckStaticFixture(staticScene.string());
        CheckStaticFixture((fixtures / "static-scene-binary.fbx").string());
        const auto contents = ReadFile(staticScene);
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
