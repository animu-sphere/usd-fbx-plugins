// SPDX-License-Identifier: Apache-2.0
#include "AuthorMaterials.h"

#include "EmbeddedImage.h"
#include "LayerAttribute.h"
#include "ufbx.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/gf/vec4f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/pathUtils.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/ar/packageUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/primDefinition.h>
#include <pxr/usd/usd/schemaRegistry.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <optional>
#include <string_view>
#include <unordered_map>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

constexpr std::size_t MaxMaterialPrims = 20'000;
constexpr std::size_t MaxMaterialSubsets = 100'000;

std::string_view View(ufbx_string value)
{
    return {value.data, value.length};
}

std::string TexturePath(const ufbx_texture& texture, const std::string& source)
{
    if (texture.type != UFBX_TEXTURE_FILE) {
        return {};
    }
    if (texture.content.size) {
        // OpenUSD 26.08 dispatches nested package requests to the outer resolver.
        if (ArIsPackageRelativePath(source)) {
            return {};
        }
        const auto entry = EmbeddedImagePath(texture);
        const std::string basename = TfGetBaseName(source);
        return entry.empty() || basename.empty() ? std::string{}
                                                 : ArJoinPackageRelativePath("./" + basename, entry);
    }
    const auto filename =
        texture.relative_filename.length ? texture.relative_filename : texture.absolute_filename;
    if (!filename.length || filename.length > 1024) {
        return {};
    }
    std::string path(View(filename));
    std::replace(path.begin(), path.end(), '\\', '/');
    if (path.front() == '/' || path.find_first_of(":[]") != std::string::npos) {
        return {};
    }
    for (const auto& component : TfStringSplit(path, "/")) {
        if (component == ".." || std::any_of(component.begin(), component.end(), [](unsigned char c) {
                return c < 32 || c == 127;
            })) {
            return {};
        }
    }
    return path.starts_with("./") ? path : "./" + path;
}

struct UVTransform {
    GfVec2f scale{1};
    float rotation = 0.0f;
    GfVec2f translation{0};
};

std::optional<UVTransform> GetUVTransform(const ufbx_texture& texture)
{
    const auto& m = texture.uv_to_texture;
    const double sx = std::hypot(m.m00, m.m10);
    const double sy = std::hypot(m.m01, m.m11);
    constexpr auto limit = std::numeric_limits<float>::max();
    if (!(sx > 0.0 && sx <= limit && sy > 0.0 && sy <= limit && std::abs(m.m03) <= limit
            && std::abs(m.m13) <= limit)) {
        return {};
    }
    const double cos = m.m00 / sx;
    const double sin = m.m10 / sx;
    // UsdTransform2d can express an orthogonal basis, including a reflection.
    if (std::abs(cos * (m.m01 / sy) + sin * (m.m11 / sy)) > 1e-8) {
        return {};
    }
    const double signedY = std::copysign(sy, cos * m.m11 - sin * m.m01);
    const auto degrees = std::atan2(sin, cos) * 180.0 / std::numbers::pi;
    return UVTransform{{float(sx), float(signedY)}, float(degrees), {float(m.m03), float(m.m13)}};
}

const ufbx_texture* EnabledTexture(const ufbx_material_map& map)
{
    return map.texture_enabled && !map.feature_disabled ? map.texture : nullptr;
}

double Mean(const ufbx_vec3& value)
{
    return value.x / 3.0 + value.y / 3.0 + value.z / 3.0;
}

float FiniteFloat(double value)
{
    return std::abs(value) <= std::numeric_limits<float>::max() ? float(value)
                                                                : std::numeric_limits<float>::quiet_NaN();
}

double Scalar(const ufbx_material_map& map, double fallback)
{
    return map.has_value ? map.value_real : fallback;
}

struct Channel {
    std::string_view name;
    SdfValueTypeName type;
    VtValue value;
    const ufbx_texture* texture;
    GfVec4f fallback;
    GfVec4f scale{1};
    GfVec4f bias{0};
    std::string assetPath;
    std::optional<UVTransform> uvTransform;
};

using Channels = std::array<Channel, 6>;
using UVNames = std::array<std::string_view, std::tuple_size_v<Channels>>;

Channel ColorChannel(
    std::string_view name, const ufbx_material_map& map, const ufbx_material_map& factor, float fallback)
{
    const double f = Scalar(factor, 1.0);
    const auto color = map.has_value ? map.value_vec3 : ufbx_vec3{fallback, fallback, fallback};
    const GfVec3f value(FiniteFloat(color.x * f), FiniteFloat(color.y * f), FiniteFloat(color.z * f));
    const auto tint = map.has_value ? value : GfVec3f(FiniteFloat(f));
    return {name, SdfValueTypeNames->Color3f, VtValue(value), EnabledTexture(map),
        GfVec4f(map.has_value ? 1.0f : fallback), GfVec4f(tint[0], tint[1], tint[2], 1.0f)};
}

Channel ScalarChannel(std::string_view name, double value, const ufbx_texture* texture)
{
    // Check finiteness before clamping so infinity cannot become an authored value.
    const float scalar =
        std::isfinite(value) ? float(std::clamp(value, 0.0, 1.0)) : std::numeric_limits<float>::quiet_NaN();
    return {name, SdfValueTypeNames->Float, VtValue(scalar), texture, GfVec4f(scalar)};
}

Channels MakeChannels(const ufbx_material& material)
{
    const auto& pbr = material.pbr;
    const bool lambert = material.shader_type == UFBX_SHADER_FBX_LAMBERT;
    const bool phong = material.shader_type == UFBX_SHADER_FBX_PHONG;
    double opacity = pbr.opacity.has_value ? Mean(pbr.opacity.value_vec3) : 1.0;
    if (!pbr.opacity.has_value && (lambert || phong)) {
        const double transparency = Scalar(material.fbx.transparency_factor, 0.0);
        const auto& color = material.fbx.transparency_color;
        opacity = 1.0 - transparency * (color.has_value ? Mean(color.value_vec3) : 1.0);
    }
    return Channels{
        ColorChannel("diffuseColor", pbr.base_color, pbr.base_factor, 0.18f),
        ColorChannel("emissiveColor", pbr.emission_color, pbr.emission_factor, 0.0f),
        ScalarChannel("metallic", Scalar(pbr.metalness, 0.0), EnabledTexture(pbr.metalness)),
        ScalarChannel("roughness", Scalar(pbr.roughness, lambert ? 1.0 : 0.5),
            phong ? nullptr : EnabledTexture(pbr.roughness)),
        ScalarChannel("opacity", opacity, EnabledTexture(pbr.opacity)),
        Channel{"normal", SdfValueTypeNames->Normal3f, VtValue(), EnabledTexture(pbr.normal_map),
            GfVec4f(0.5f, 0.5f, 1.0f, 1.0f), GfVec4f(2), GfVec4f(-1)},
    };
}

struct MaterialNetworks {
    Channels channels;
    std::map<UVNames, SdfPath> paths;
};

bool IsFinite(const Channel& channel)
{
    const auto finite = [](float value) { return std::isfinite(value); };
    if (channel.value.IsHolding<float>() && !finite(channel.value.UncheckedGet<float>())) {
        return false;
    }
    if (channel.value.IsHolding<GfVec3f>()) {
        const auto& value = channel.value.UncheckedGet<GfVec3f>();
        if (!std::all_of(value.data(), value.data() + 3, finite)) {
            return false;
        }
    }
    return std::all_of(channel.scale.data(), channel.scale.data() + 4, finite);
}

SdfPrimSpecHandle MakeShader(const SdfPrimSpecHandle& parent, const std::string& name, const char* id)
{
    const auto shader = SdfPrimSpec::New(parent, name, SdfSpecifierDef, "Shader");
    if (shader
        && SetAttribute(shader, TfToken("info:id"), SdfValueTypeNames->Token, VtValue(TfToken(id)),
            SdfVariabilityUniform)) {
        return shader;
    }
    return {};
}

bool Connect(const SdfAttributeSpecHandle& destination, const SdfAttributeSpecHandle& source)
{
    if (!destination || !source) {
        return false;
    }
    destination->GetConnectionPathList().GetExplicitItems().push_back(source->GetPath());
    return true;
}

bool AuthorTexture(const SdfPrimSpecHandle& graph, const SdfAttributeSpecHandle& input,
    const Channel& channel, std::string_view uvName)
{
    const std::string name(channel.name);
    const auto reader = MakeShader(graph, name + "Primvar", "UsdPrimvarReader_float2");
    if (!reader
        || !SetAttribute(
            reader, TfToken("inputs:varname"), SdfValueTypeNames->String, VtValue(std::string(uvName)))) {
        return false;
    }
    auto uv = SdfAttributeSpec::New(reader, "outputs:result", SdfValueTypeNames->Float2);
    if (channel.uvTransform) {
        const auto& t = *channel.uvTransform;
        const auto transform = MakeShader(graph, name + "Transform", "UsdTransform2d");
        if (!transform
            || !Connect(SdfAttributeSpec::New(transform, "inputs:in", SdfValueTypeNames->Float2), uv)
            || !SetAttribute(transform, TfToken("inputs:scale"), SdfValueTypeNames->Float2, VtValue(t.scale))
            || !SetAttribute(
                transform, TfToken("inputs:rotation"), SdfValueTypeNames->Float, VtValue(t.rotation))
            || !SetAttribute(transform, TfToken("inputs:translation"), SdfValueTypeNames->Float2,
                VtValue(t.translation))) {
            return false;
        }
        uv = SdfAttributeSpec::New(transform, "outputs:result", SdfValueTypeNames->Float2);
    }
    const auto texture = MakeShader(graph, name + "Texture", "UsdUVTexture");
    const auto wrap = [](ufbx_wrap_mode mode) {
        return TfToken(mode == UFBX_WRAP_CLAMP ? "clamp" : "repeat");
    };
    const bool color = channel.type == SdfValueTypeNames->Color3f;
    const bool scalar = channel.type == SdfValueTypeNames->Float;
    // The Sdf string-to-asset cast constructs the value with the runtime's type identity.
    return texture
        && SetAttribute(texture, TfToken("inputs:file"), SdfValueTypeNames->Asset, VtValue(channel.assetPath))
        && Connect(SdfAttributeSpec::New(texture, "inputs:st", SdfValueTypeNames->Float2), uv)
        && SetAttribute(texture, TfToken("inputs:sourceColorSpace"), SdfValueTypeNames->Token,
            VtValue(TfToken(color ? "sRGB" : "raw")))
        && SetAttribute(texture, TfToken("inputs:wrapS"), SdfValueTypeNames->Token,
            VtValue(wrap(channel.texture->wrap_u)))
        && SetAttribute(texture, TfToken("inputs:wrapT"), SdfValueTypeNames->Token,
            VtValue(wrap(channel.texture->wrap_v)))
        && SetAttribute(
            texture, TfToken("inputs:fallback"), SdfValueTypeNames->Float4, VtValue(channel.fallback))
        && SetAttribute(texture, TfToken("inputs:scale"), SdfValueTypeNames->Float4, VtValue(channel.scale))
        && SetAttribute(texture, TfToken("inputs:bias"), SdfValueTypeNames->Float4, VtValue(channel.bias))
        && Connect(input,
            SdfAttributeSpec::New(texture, scalar ? "outputs:r" : "outputs:rgb",
                scalar ? SdfValueTypeNames->Float : SdfValueTypeNames->Float3));
}

bool AuthorNetwork(const SdfPrimSpecHandle& material, const Channels& channels, const UVNames& uvNames)
{
    const auto graph = SdfPrimSpec::New(material, "preview", SdfSpecifierDef, "NodeGraph");
    if (!graph) {
        return false;
    }
    const auto surface = MakeShader(graph, "surface", "UsdPreviewSurface");
    const auto graphOutput = SdfAttributeSpec::New(graph, "outputs:surface", SdfValueTypeNames->Token);
    if (!surface
        || !Connect(graphOutput, SdfAttributeSpec::New(surface, "outputs:surface", SdfValueTypeNames->Token))
        || !Connect(
            SdfAttributeSpec::New(material, "outputs:surface", SdfValueTypeNames->Token), graphOutput)) {
        return false;
    }
    for (std::size_t i = 0; i < channels.size(); ++i) {
        const auto& channel = channels[i];
        const std::string name = "inputs:" + std::string(channel.name);
        if (channel.value.IsEmpty() && uvNames[i].empty()) {
            continue;
        }
        const auto input = channel.value.IsEmpty()
            ? SdfAttributeSpec::New(surface, name, channel.type)
            : SetAttribute(surface, TfToken(name), channel.type, channel.value);
        if (!input || (!uvNames[i].empty() && !AuthorTexture(graph, input, channel, uvNames[i]))) {
            return false;
        }
    }
    return true;
}

using UVLookup = std::unordered_map<std::string_view, std::string_view>;

SdfPath GetMaterial(const SdfPrimSpecHandle& scope, const ufbx_material& material, const UVLookup& uvLookup,
    std::string_view defaultUV, const std::string& source, std::map<uint32_t, MaterialNetworks>& materials,
    std::size_t& remaining, std::string& error)
{
    if (material.name.length > 1024) {
        error = "material name exceeds 1024 bytes";
        return {};
    }
    const auto [it, inserted] = materials.try_emplace(material.typed_id);
    auto& networks = it->second;
    if (inserted) {
        networks.channels = MakeChannels(material);
        for (auto& channel : networks.channels) {
            if (!IsFinite(channel)) {
                error = "invalid Preview Surface value on FBX material '" + std::string(View(material.name))
                    + "'";
                return {};
            }
            if (!channel.texture) {
                continue;
            }
            channel.assetPath = TexturePath(*channel.texture, source);
            if (channel.texture->has_uv_transform) {
                channel.uvTransform = GetUVTransform(*channel.texture);
                if (!channel.uvTransform) {
                    channel.assetPath.clear();
                }
            }
            if (channel.assetPath.empty()) {
                TF_WARN("FBX '%s' material '%s' uses an unsupported %s texture", source.c_str(),
                    material.name.data, channel.name.data());
            }
        }
    }

    UVNames uvNames{};
    for (std::size_t i = 0; i < networks.channels.size(); ++i) {
        const auto& channel = networks.channels[i];
        if (!channel.assetPath.empty()) {
            const auto requested = View(channel.texture->uv_set);
            const auto uv = uvLookup.find(requested);
            if (uv != uvLookup.end()) {
                uvNames[i] = uv->second;
            } else if (requested.empty() || requested == "default") {
                uvNames[i] = defaultUV;
            }
        }
    }
    const auto existing = networks.paths.find(uvNames);
    if (existing != networks.paths.end()) {
        return existing->second;
    }
    if (remaining == 0) {
        error = "material authoring budget exceeded";
        return {};
    }
    --remaining;
    for (std::size_t i = 0; i < networks.channels.size(); ++i) {
        const auto& channel = networks.channels[i];
        if (!channel.assetPath.empty() && uvNames[i].empty()) {
            TF_WARN("FBX '%s' material '%s' has no matching UV set for its %s texture", source.c_str(),
                material.name.data, channel.name.data());
        }
    }
    std::string name = "Material_" + std::to_string(material.typed_id);
    if (!networks.paths.empty()) {
        name += "_" + std::to_string(networks.paths.size());
    }
    const auto prim = SdfPrimSpec::New(scope, name, SdfSpecifierDef, "Material");
    if (!prim || !AuthorNetwork(prim, networks.channels, uvNames)) {
        error = "could not author FBX material at " + scope->GetPath().GetString() + "/" + name;
        return {};
    }
    const auto sourceName = std::string(View(material.name));
    prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
    prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    return networks.paths.emplace(uvNames, prim->GetPath()).first->second;
}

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

bool AuthorMaterials(const SdfPrimSpecHandle& root, const std::vector<MeshMaterialBinding>& bindings,
    const std::string& source, std::string& error)
{
    SdfPrimSpecHandle scope;
    VtValue bindingMetadata;
    std::map<uint32_t, MaterialNetworks> materials;
    std::unordered_map<const std::vector<std::string>*, UVLookup> sharedUVLookups;
    std::size_t remainingMaterials = MaxMaterialPrims;
    std::size_t remainingSubsets = MaxMaterialSubsets;
    for (const auto& binding : bindings) {
        const auto& node = *binding.node;
        const auto& mesh = *node.mesh;
        const auto& meshPath = binding.prim->GetPath();
        if (mesh.face_material.count && mesh.face_material.count != mesh.faces.count) {
            error = "invalid face material count at " + meshPath.GetString();
            return false;
        }
        std::map<uint32_t, VtIntArray> facesByMaterial;
        std::size_t assigned = 0;
        if (binding.uniformSlot) {
            const auto slot = *binding.uniformSlot;
            if (mesh.faces.count && slot < node.materials.count && node.materials.data[slot]) {
                facesByMaterial.try_emplace(slot);
                assigned = mesh.faces.count;
            }
        } else {
            for (std::size_t i = 0; i < mesh.faces.count; ++i) {
                const uint32_t slot = mesh.face_material.count ? mesh.face_material.data[i] : 0;
                if (slot < node.materials.count && node.materials.data[slot]) {
                    facesByMaterial[slot].push_back(static_cast<int>(i));
                    ++assigned;
                }
            }
        }
        if (assigned != mesh.faces.count) {
            TF_WARN("FBX '%s' mesh '%s' has faces without valid material slots", source.c_str(),
                meshPath.GetText());
        }
        if (facesByMaterial.empty()) {
            continue;
        }
        if (!scope) {
            bindingMetadata = MakeBindingMetadata();
            if (bindingMetadata.IsEmpty()) {
                error = "could not obtain the MaterialBindingAPI schema";
                return false;
            }
            std::string name = "Materials";
            for (std::size_t suffix = 1;
                 root->GetLayer()->GetPrimAtPath(root->GetPath().AppendChild(TfToken(name))); ++suffix) {
                name = "Materials_" + std::to_string(suffix);
            }
            scope = SdfPrimSpec::New(root, name, SdfSpecifierDef, "Scope");
            if (!scope) {
                error = "could not author the material scope";
                return false;
            }
        }

        const bool direct = facesByMaterial.size() == 1 && assigned == mesh.faces.count;
        if (!direct) {
            if (facesByMaterial.size() > remainingSubsets) {
                error = "material subset authoring budget exceeded at " + meshPath.GetString();
                return false;
            }
            remainingSubsets -= facesByMaterial.size();
            const auto& family =
                assigned == mesh.faces.count ? UsdGeomTokens->partition : UsdGeomTokens->nonOverlapping;
            if (!SetAttribute(binding.prim, TfToken("subsetFamily:materialBind:familyType"),
                    SdfValueTypeNames->Token, VtValue(family), SdfVariabilityUniform)) {
                error = "could not author the material subset family at " + meshPath.GetString();
                return false;
            }
        }
        const auto& uvNames = *binding.uvNames;
        UVLookup meshUVLookup;
        auto& uvLookup = binding.uniformSlot ? sharedUVLookups[binding.uvNames.get()] : meshUVLookup;
        if (uvLookup.empty()) {
            for (std::size_t i = 0; i < uvNames.size(); ++i) {
                uvLookup.try_emplace(View(mesh.uv_sets.data[i].name), uvNames[i]);
            }
        }
        const auto defaultUV = uvNames.empty() ? std::string_view{} : uvNames.front();
        for (const auto& [slot, faces] : facesByMaterial) {
            const auto material = GetMaterial(scope, *node.materials.data[slot], uvLookup, defaultUV, source,
                materials, remainingMaterials, error);
            if (material.IsEmpty()) {
                return false;
            }
            auto target = binding.prim;
            if (!direct) {
                target = SdfPrimSpec::New(
                    binding.prim, "Material_" + std::to_string(slot), SdfSpecifierDef, "GeomSubset");
                if (!target
                    || !SetAttribute(target, UsdGeomTokens->elementType, SdfValueTypeNames->Token,
                        VtValue(UsdGeomTokens->face), SdfVariabilityUniform)
                    || !SetAttribute(target, UsdGeomTokens->familyName, SdfValueTypeNames->Token,
                        VtValue(TfToken("materialBind")), SdfVariabilityUniform)
                    || !SetAttribute(
                        target, UsdGeomTokens->indices, SdfValueTypeNames->IntArray, VtValue(faces))) {
                    error = "could not author a material subset at " + meshPath.GetString();
                    return false;
                }
            }
            if (!Bind(target, material, bindingMetadata)) {
                error = "could not bind the material at " + target->GetPath().GetString();
                return false;
            }
        }
    }
    return true;
}

} // namespace fbx
