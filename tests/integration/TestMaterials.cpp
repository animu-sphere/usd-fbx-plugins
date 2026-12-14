// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/ar/resolverScopedCache.h>
#include <pxr/usd/sdf/assetPath.h>
#include <pxr/usd/sdf/zipFile.h>
#include <pxr/usd/usd/payloads.h>
#include <pxr/usd/usd/references.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/mesh.h>
#include <pxr/usd/usdGeom/scope.h>
#include <pxr/usd/usdGeom/subset.h>
#include <pxr/usd/usdGeom/xform.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>
#include <pxr/usd/usdShade/nodeGraph.h>
#include <pxr/usd/usdShade/shader.h>

#ifdef FBX_TEST_HIO
#include <pxr/imaging/hio/image.h>
#endif

#include <array>
#include <memory>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

namespace {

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

void CheckConnection(const UsdAttribute& destination, const SdfPath& source)
{
    SdfPathVector connections;
    Check(destination.GetConnections(&connections) && connections == SdfPathVector{source},
        destination.GetPath().GetText());
}

UsdShadeShader CheckMaterialXSurface(
    const UsdStageRefPtr& stage, const SdfPath& path, const TfToken& expected)
{
    const TfToken mtlx("mtlx");
    const auto graphPath = path.AppendChild(mtlx);
    const auto graph = UsdShadeNodeGraph::Get(stage, graphPath);
    const auto material = UsdShadeMaterial::Get(stage, path);
    const auto surface = material.ComputeSurfaceSource(mtlx);
    const auto preview = material.ComputeSurfaceSource();
    TfToken id;
    Check(graph && surface && surface.GetPath() == graphPath.AppendChild(TfToken("surface"))
            && surface.GetIdAttr().Get(&id) && id == expected && preview && preview.GetIdAttr().Get(&id)
            && id == TfToken("UsdPreviewSurface"),
        "MaterialX terminal and Preview Surface fallback");
    CheckConnection(
        material.GetSurfaceOutput(mtlx).GetAttr(), graphPath.AppendProperty(TfToken("outputs:surface")));
    CheckConnection(graph.GetOutput(TfToken("surface")).GetAttr(),
        surface.GetPath().AppendProperty(TfToken("outputs:out")));
    return surface;
}

void CheckMaterialXTextures(const UsdStageRefPtr& stage, const SdfPath& root)
{
    const TfToken openPBR("ND_open_pbr_surface_surfaceshader");
    const auto paint =
        CheckMaterialXSurface(stage, root.AppendPath(SdfPath("Materials/Material_0")), openPBR);
    const auto graph = paint.GetPath().GetParentPath();
    const auto tint = UsdShadeShader::Get(stage, graph.AppendChild(TfToken("base_colorTint")));
    const auto image = UsdShadeShader::Get(stage, graph.AppendChild(TfToken("base_colorTexture")));
    const auto uvTransform = UsdShadeShader::Get(stage, graph.AppendChild(TfToken("base_colorTransform")));
    const auto uv = UsdShadeShader::Get(stage, graph.AppendChild(TfToken("base_colorPrimvar")));
    CheckConnection(paint.GetInput(TfToken("base_color")).GetAttr(),
        tint.GetPath().AppendProperty(TfToken("outputs:out")));
    CheckConnection(
        tint.GetInput(TfToken("in1")).GetAttr(), image.GetPath().AppendProperty(TfToken("outputs:out")));
    CheckConnection(image.GetInput(TfToken("texcoord")).GetAttr(),
        uvTransform.GetPath().AppendProperty(TfToken("outputs:out")));
    CheckConnection(
        uvTransform.GetInput(TfToken("in")).GetAttr(), uv.GetPath().AppendProperty(TfToken("outputs:out")));
    GfMatrix3d matrix;
    GfVec3f color;
    std::string wrap, uvName;
    SdfAssetPath path;
    const auto file = image.GetInput(TfToken("file"));
    Check(file.Get(&path) && path.GetAssetPath() == "./textures/swatch.png"
            && file.GetAttr().GetColorSpace() == TfToken("srgb_texture")
            && image.GetInput(TfToken("uaddressmode")).Get(&wrap) && wrap == "clamp"
            && image.GetInput(TfToken("vaddressmode")).Get(&wrap) && wrap == "periodic"
            && uv.GetInput(TfToken("geomprop")).Get(&uvName) && uvName == "Detail_Map"
            && uvTransform.GetInput(TfToken("mat")).Get(&matrix)
            && GfVec3d(0.5, 1, 1) * matrix == GfVec3d(0.125, 0.125, 1)
            && tint.GetInput(TfToken("in2")).Get(&color) && color == GfVec3f(0.25f, 0.375f, 0.5f),
        "MaterialX image, color space, wrapping, UV transform, and tint");
    CheckImage(path.GetResolvedPath(), {64, 128, 192});
    const auto alternateUv =
        root.AppendPath(SdfPath("Materials/Material_0_1/mtlx/base_colorPrimvar.inputs:geomprop"));
    Check(stage->GetAttributeAtPath(alternateUv).Get(&uvName) && uvName == "st",
        "OpenPBR reuses material variants with mesh-specific UV names");

    const auto coat = CheckMaterialXSurface(stage, root.AppendPath(SdfPath("Materials/Material_1")), openPBR);
    const auto coatGraph = coat.GetPath().GetParentPath();
    const auto normalMap = UsdShadeShader::Get(stage, coatGraph.AppendChild(TfToken("geometry_normalMap")));
    TfToken id;
    float opacity = 0;
    Check(normalMap.GetIdAttr().Get(&id) && id == TfToken("ND_normalmap_float")
            && coat.GetInput(TfToken("geometry_opacity")).Get(&opacity) && opacity == 0.75f
            && !coat.GetInput(TfToken("transmission_weight")),
        "Phong transparency maps to opacity, and tangent-space normals use the MaterialX normal map node");
    CheckConnection(coat.GetInput(TfToken("geometry_normal")).GetAttr(),
        normalMap.GetPath().AppendProperty(TfToken("outputs:out")));
    const auto normalImage = coatGraph.AppendChild(TfToken("geometry_normalTexture"));
    CheckConnection(
        normalMap.GetInput(TfToken("in")).GetAttr(), normalImage.AppendProperty(TfToken("outputs:out")));
    const auto normalFile = stage->GetAttributeAtPath(normalImage.AppendProperty(TfToken("inputs:file")));
    Check(normalFile.Get(&path) && path.GetAssetPath() == "./look.fbx[images/1.png]"
            && normalFile.GetColorSpace().IsEmpty(),
        "MaterialX normal image resolves through the FBX package as data");
    CheckImage(path.GetResolvedPath(), {128, 128, 255});
    const auto metal =
        CheckMaterialXSurface(stage, root.AppendPath(SdfPath("Materials/Material_2")), openPBR);
    const auto roughnessImage =
        metal.GetPath().GetParentPath().AppendChild(TfToken("specular_roughnessTexture"));
    CheckConnection(metal.GetInput(TfToken("specular_roughness")).GetAttr(),
        roughnessImage.AppendProperty(TfToken("outputs:out")));
    Check(stage->GetAttributeAtPath(roughnessImage.AppendProperty(TfToken("inputs:file"))).Get(&path)
            && path.GetAssetPath() == "./look.fbx[images/2.jpg]",
        "MaterialX scalar image uses the embedded JPEG path");
    CheckImage(path.GetResolvedPath(), {96, 96, 96});
}

void CheckNativeOpenPBR(const fs::path& fixtures, const fs::path& scratch)
{
    const auto file = (fixtures / "openpbr.fbx").string();
    const auto stage = UsdStage::Open(file);
    const SdfPath path("/Root/Materials/Material_0");
    const TfToken openPBR("ND_open_pbr_surface_surfaceshader");
    Check(stage && stage->GetDefaultPrim(), "open the native OpenPBR fixture");
    CheckMaterialBinding(stage, SdfPath("/Root/Scene/Glass/Geometry/Mesh"), path);
    const auto surface = CheckMaterialXSurface(stage, path, openPBR);
    const std::array inputs{std::pair{"base_weight", 0.5f}, std::pair{"base_metalness", 0.125f},
        std::pair{"specular_roughness", 0.25f}, std::pair{"specular_ior", 1.625f},
        std::pair{"transmission_weight", 0.875f}, std::pair{"coat_weight", 0.25f},
        std::pair{"coat_roughness", 0.125f}, std::pair{"emission_luminance", 8.0f},
        std::pair{"geometry_opacity", 0.625f}};
    for (const auto& [name, expected] : inputs) {
        float value = 0;
        Check(surface.GetInput(TfToken(name)).Get(&value) && value == expected, name);
    }
    GfVec3f color;
    bool thinWalled = false;
    Check(surface.GetInput(TfToken("base_color")).Get(&color) && color == GfVec3f(0.5f, 0.625f, 0.75f)
            && surface.GetInput(TfToken("emission_color")).Get(&color)
            && color == GfVec3f(0.125f, 0.25f, 0.5f)
            && surface.GetInput(TfToken("transmission_color")).Get(&color) && color == GfVec3f(0.25f, 0.5f, 1)
            && surface.GetInput(TfToken("geometry_thin_walled")).Get(&thinWalled) && thinWalled,
        "native FBX color factors, transmission tint, and thin-wall setting");
    CheckConnection(surface.GetInput(TfToken("geometry_opacity")).GetAttr(),
        path.AppendPath(SdfPath("mtlx/geometry_opacityTexture.outputs:out")));
    const auto standard =
        UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"materialMode", "standardSurface"}}));
    Check(
        standard && standard->GetRootLayer() != stage->GetRootLayer(), "material modes have distinct layers");
    const auto standardSurface =
        CheckMaterialXSurface(standard, path, TfToken("ND_standard_surface_surfaceshader"));
    Check(standardSurface.GetInput(TfToken("opacity")).Get(&color) && color == GfVec3f(0.625f),
        "Standard Surface uses a color opacity input");
    CheckConnection(standardSurface.GetInput(TfToken("opacity")).GetAttr(),
        path.AppendPath(SdfPath("mtlx/opacityConvert.outputs:out")));

    const auto preview = UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"materialMode", "preview"}}));
    Check(preview && UsdShadeMaterial::Get(preview, path).GetSurfaceOutput()
            && !preview->GetPrimAtPath(path.AppendChild(TfToken("mtlx"))),
        "preview mode authors only the universal graph");
    const auto explicitOpenPBR =
        UsdStage::Open(SdfLayer::CreateIdentifier(file, {{"materialMode", "openpbr"}}));
    Check(explicitOpenPBR && explicitOpenPBR->GetRootLayer() != stage->GetRootLayer(),
        "explicit OpenPBR mode is accepted as a file format argument");
    CheckMaterialXSurface(explicitOpenPBR, path, openPBR);
    const TfErrorMark mark;
    Check(!SdfLayer::FindOrOpen(file, {{"materialMode", "invalid"}}) && !mark.IsClean(),
        "invalid material mode produces an error");
    mark.Clear();

    const auto exported = scratch / "openpbr.usdc";
    Check(stage->GetRootLayer()->Export(exported.string()), "export OpenPBR to USDC");
    const auto reopened = UsdStage::Open(exported.string());
    Check(reopened && CheckMaterialXSurface(reopened, path, openPBR).GetInput(TfToken("transmission_weight")),
        "reopen the OpenPBR graph from USDC");
    fs::remove(exported);
}

} // namespace

void CheckLookDevelopment(const fs::path& fixtures, const fs::path& scratch)
{
    const auto fixture = fixtures / "look.fbx";
    const auto image = fixtures / "textures" / "swatch.png";
    const SdfPath root("/Root");
    const auto stage = UsdStage::Open(fixture.string());
    CheckLookBindings(stage, root);
    CheckMaterialXTextures(stage, root);
    CheckNativeOpenPBR(fixtures, scratch);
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
        CheckMaterialXTextures(host, prim.GetPath());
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
    Check(!movedStage->GetPrimAtPath(paint.AppendPath(SdfPath("mtlx/base_colorTexture"))),
        "MaterialX uses the same asset path validation");
    fs::remove_all(moveDir);
}

} // namespace fbx::test
