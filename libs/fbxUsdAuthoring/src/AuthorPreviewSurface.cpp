// SPDX-License-Identifier: Apache-2.0
#include "AuthorPreviewSurface.h"

#include "LayerAttribute.h"

#include <pxr/usd/sdf/schema.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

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
    if (channel.source.uvTransform) {
        const auto& t = *channel.source.uvTransform;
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
    const bool color = channel.type == SdfValueTypeNames->Color3f;
    const bool scalar = channel.type == SdfValueTypeNames->Float;
    // The Sdf string-to-asset cast constructs the value with the runtime's type identity.
    return texture
        && SetAttribute(
            texture, TfToken("inputs:file"), SdfValueTypeNames->Asset, VtValue(channel.source.assetPath))
        && Connect(SdfAttributeSpec::New(texture, "inputs:st", SdfValueTypeNames->Float2), uv)
        && SetAttribute(texture, TfToken("inputs:sourceColorSpace"), SdfValueTypeNames->Token,
            VtValue(TfToken(color ? "sRGB" : "raw")))
        && SetAttribute(texture, TfToken("inputs:wrapS"), SdfValueTypeNames->Token,
            VtValue(TfToken(channel.source.clampU ? "clamp" : "repeat")))
        && SetAttribute(texture, TfToken("inputs:wrapT"), SdfValueTypeNames->Token,
            VtValue(TfToken(channel.source.clampV ? "clamp" : "repeat")))
        && SetAttribute(
            texture, TfToken("inputs:fallback"), SdfValueTypeNames->Float4, VtValue(channel.fallback))
        && SetAttribute(texture, TfToken("inputs:scale"), SdfValueTypeNames->Float4, VtValue(channel.scale))
        && SetAttribute(texture, TfToken("inputs:bias"), SdfValueTypeNames->Float4, VtValue(channel.bias))
        && Connect(input,
            SdfAttributeSpec::New(texture, scalar ? "outputs:r" : "outputs:rgb",
                scalar ? SdfValueTypeNames->Float : SdfValueTypeNames->Float3));
}

} // namespace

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

} // namespace fbx
