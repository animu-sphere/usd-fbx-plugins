// SPDX-License-Identifier: Apache-2.0
#include "AuthorMaterialX.h"

#include "fbxUsdAuthoring/AuthorScene.h"
#include "LayerShading.h"

#include <pxr/base/gf/matrix3d.h>
#include <pxr/base/gf/vec3f.h>

#include <cmath>
#include <numbers>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

SdfAttributeSpecHandle AuthorUVs(
    const SdfPrimSpecHandle& graph, const Channel& channel, std::string_view uvName)
{
    const std::string name(channel.name);
    const auto reader = MakeShader(graph, name + "Primvar", "ND_geompropvalue_vector2");
    if (!reader
        || !SetAttribute(reader, TfToken("inputs:geomprop"), SdfValueTypeNames->String,
            VtValue(std::string(uvName)), SdfVariabilityUniform)) {
        return {};
    }
    const auto uv = SdfAttributeSpec::New(reader, "outputs:out", SdfValueTypeNames->Float2);
    if (!channel.source.uvTransform) {
        return uv;
    }
    const auto& t = *channel.source.uvTransform;
    const double angle = t.rotation * (std::numbers::pi / 180.0);
    const double c = std::cos(angle);
    const double s = std::sin(angle);
    // USD stores the affine transform with row vectors. MaterialX uploads the same values by column.
    const GfMatrix3d matrix(t.scale[0] * c, t.scale[0] * s, 0, -t.scale[1] * s, t.scale[1] * c, 0,
        t.translation[0], t.translation[1], 1);
    const auto transform = MakeShader(graph, name + "Transform", "ND_transformmatrix_vector2M3");
    if (!transform || !Connect(SdfAttributeSpec::New(transform, "inputs:in", SdfValueTypeNames->Float2), uv)
        || !SetAttribute(transform, TfToken("inputs:mat"), SdfValueTypeNames->Matrix3d, VtValue(matrix))) {
        return {};
    }
    return SdfAttributeSpec::New(transform, "outputs:out", SdfValueTypeNames->Float2);
}

SdfAttributeSpecHandle AuthorTexture(
    const SdfPrimSpecHandle& graph, const Channel& channel, std::string_view uvName, bool widenOpacity)
{
    const std::string name(channel.name);
    const bool scalar = channel.type == SdfValueTypeNames->Float;
    const bool normal = channel.type == SdfValueTypeNames->Normal3f;
    const auto type = normal ? SdfValueTypeNames->Float3 : channel.type;
    const auto texture = MakeShader(graph, name + "Texture",
        scalar       ? "ND_image_float"
            : normal ? "ND_image_vector3"
                     : "ND_image_color3");
    if (!texture) {
        return {};
    }
    // The Sdf string-to-asset cast constructs the value with the runtime's type identity.
    const auto file = SetAttribute(texture, TfToken("inputs:file"), SdfValueTypeNames->Asset,
        VtValue(channel.source.assetPath), SdfVariabilityUniform);
    if (file && !scalar && !normal) {
        file->SetColorSpace(TfToken("srgb_texture"));
    }
    const auto& fallback = channel.fallback;
    const auto address = [&](const char* input, bool clamp) {
        return SetAttribute(texture, TfToken(input), SdfValueTypeNames->String,
            VtValue(std::string(clamp ? "clamp" : "periodic")), SdfVariabilityUniform);
    };
    if (!file || !address("inputs:uaddressmode", channel.source.clampU)
        || !address("inputs:vaddressmode", channel.source.clampV)
        || !SetAttribute(texture, TfToken("inputs:default"), type,
            scalar ? VtValue(fallback[0]) : VtValue(GfVec3f(fallback[0], fallback[1], fallback[2])))
        || !Connect(SdfAttributeSpec::New(texture, "inputs:texcoord", SdfValueTypeNames->Float2),
            AuthorUVs(graph, channel, uvName))) {
        return {};
    }
    auto output = SdfAttributeSpec::New(texture, "outputs:out", type);
    if (normal) {
        const auto decode = MakeShader(graph, name + "Map", "ND_normalmap_float");
        if (!decode || !Connect(SdfAttributeSpec::New(decode, "inputs:in", type), output)) {
            return {};
        }
        return SdfAttributeSpec::New(decode, "outputs:out", type);
    }
    if (!scalar && channel.scale != GfVec4f(1)) {
        const auto tint = MakeShader(graph, name + "Tint", "ND_multiply_color3");
        const auto& scale = channel.scale;
        if (!tint || !Connect(SdfAttributeSpec::New(tint, "inputs:in1", type), output)
            || !SetAttribute(
                tint, TfToken("inputs:in2"), type, VtValue(GfVec3f(scale[0], scale[1], scale[2])))) {
            return {};
        }
        output = SdfAttributeSpec::New(tint, "outputs:out", type);
    }
    if (widenOpacity) {
        const auto convert = MakeShader(graph, name + "Convert", "ND_convert_float_color3");
        if (!convert
            || !Connect(SdfAttributeSpec::New(convert, "inputs:in", SdfValueTypeNames->Float), output)) {
            return {};
        }
        output = SdfAttributeSpec::New(convert, "outputs:out", SdfValueTypeNames->Color3f);
    }
    return output;
}

} // namespace

bool AuthorMaterialX(const SdfPrimSpecHandle& material, MaterialMode mode, std::span<const Channel> channels,
    std::span<const std::string_view> uvNames)
{
    const auto graph = SdfPrimSpec::New(material, "mtlx", SdfSpecifierDef, "NodeGraph");
    if (!graph) {
        return false;
    }
    const auto surface = MakeShader(graph, "surface",
        mode == MaterialMode::OpenPBR ? "ND_open_pbr_surface_surfaceshader"
                                      : "ND_standard_surface_surfaceshader");
    const auto graphOutput = SdfAttributeSpec::New(graph, "outputs:surface", SdfValueTypeNames->Token);
    if (!surface
        || !Connect(graphOutput, SdfAttributeSpec::New(surface, "outputs:out", SdfValueTypeNames->Token))
        || !Connect(
            SdfAttributeSpec::New(material, "outputs:mtlx:surface", SdfValueTypeNames->Token), graphOutput)) {
        return false;
    }
    for (std::size_t i = 0; i < channels.size(); ++i) {
        const auto& channel = channels[i];
        const bool hasUV = !uvNames[i].empty();
        if (channel.value.IsEmpty() && !hasUV) {
            continue;
        }
        const std::string name = "inputs:" + std::string(channel.name);
        const bool widenOpacity = mode == MaterialMode::StandardSurface && channel.name == "opacity";
        auto type = channel.type;
        auto value = channel.value;
        if (widenOpacity) {
            type = SdfValueTypeNames->Color3f;
            value = VtValue(GfVec3f(value.UncheckedGet<float>()));
        } else if (type == SdfValueTypeNames->Normal3f) {
            type = SdfValueTypeNames->Float3;
        }
        const auto variability =
            type == SdfValueTypeNames->Bool ? SdfVariabilityUniform : SdfVariabilityVarying;
        const auto input = value.IsEmpty() ? SdfAttributeSpec::New(surface, name, type, variability)
                                           : SetAttribute(surface, TfToken(name), type, value, variability);
        if (!input || (hasUV && !Connect(input, AuthorTexture(graph, channel, uvNames[i], widenOpacity)))) {
            return false;
        }
    }
    return true;
}

} // namespace fbx
