// SPDX-License-Identifier: Apache-2.0
#include "MaterialChannels.h"

#include "fbxCore/Numeric.h"
#include "fbxUsdAuthoring/AuthorScene.h"
#include "ufbx.h"

#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/sdf/schema.h>

#include <algorithm>
#include <cmath>
#include <limits>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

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
    return FitsFloat(value) ? float(value) : std::numeric_limits<float>::quiet_NaN();
}

double Scalar(const ufbx_material_map& map, double fallback)
{
    return map.has_value ? map.value_real : fallback;
}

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

Channel FloatChannel(std::string_view name, float value, const ufbx_texture* texture = nullptr)
{
    return {name, SdfValueTypeNames->Float, VtValue(value), texture, GfVec4f(value)};
}

Channel ScalarChannel(std::string_view name, double value, const ufbx_texture* texture)
{
    // Check finiteness before clamping so infinity cannot become an authored value.
    const float scalar =
        std::isfinite(value) ? float(std::clamp(value, 0.0, 1.0)) : std::numeric_limits<float>::quiet_NaN();
    return FloatChannel(name, scalar, texture);
}

} // namespace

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

std::vector<Channel> MakeMaterialXChannels(const ufbx_material& material, MaterialMode mode, Channels common)
{
    const auto& pbr = material.pbr;
    const bool openPBR = mode == MaterialMode::OpenPBR;
    const bool nativeOpenPBR = material.shader_type == UFBX_SHADER_OPENPBR_MATERIAL;
    const bool lambert = material.shader_type == UFBX_SHADER_FBX_LAMBERT;
    const bool legacy = lambert || material.shader_type == UFBX_SHADER_FBX_PHONG;
    auto& [base, emission, metalness, roughness, opacity, normal] = common;
    const ufbx_material_map noFactor{};
    base.name = "base_color";
    emission.name = "emission_color";
    metalness.name = openPBR ? "base_metalness" : "metalness";
    roughness.name = "specular_roughness";
    opacity.name = openPBR ? "geometry_opacity" : "opacity";
    normal.name = openPBR ? "geometry_normal" : "normal";
    if (nativeOpenPBR) {
        base = ColorChannel("base_color", pbr.base_color, noFactor, 0.8f);
        emission = ColorChannel("emission_color", pbr.emission_color, noFactor, 1.0f);
        // ufbx maps the native OpenPBR bump slot here, which can contain a height map.
        normal.texture = nullptr;
    }

    std::vector<Channel> channels;
    channels.reserve(19);
    for (auto& channel : common) {
        channels.push_back(std::move(channel));
    }
    const auto addUnit = [&](std::string_view name, const ufbx_material_map& map, double fallback) {
        const auto* texture = EnabledTexture(map);
        if (!map.feature_disabled && (map.has_value || texture)) {
            channels.push_back(ScalarChannel(name, Scalar(map, fallback), texture));
        }
    };
    const auto addColor = [&](std::string_view name, const ufbx_material_map& map) {
        if (!map.feature_disabled && (map.has_value || EnabledTexture(map))) {
            channels.push_back(ColorChannel(name, map, noFactor, 1.0f));
        }
    };

    double emissionStrength = 1.0;
    if (nativeOpenPBR) {
        addUnit(openPBR ? "base_weight" : "base", pbr.base_factor, 1.0);
        emissionStrength = Scalar(pbr.emission_factor, 0.0);
        // ufbx multiplies luminance by the stored weight, which is zero when that property is omitted.
        const auto* luminance = ufbx_find_prop(&material.props, "3dsMax|Parameters|emission_luminance");
        if (luminance && !ufbx_find_prop(&material.props, "3dsMax|Parameters|emission_weight")) {
            emissionStrength = luminance->value_real;
        }
    }
    channels.push_back(
        FloatChannel(openPBR ? "emission_luminance" : "emission", FiniteFloat(emissionStrength)));
    addUnit(openPBR ? "base_diffuse_roughness" : "diffuse_roughness", pbr.diffuse_roughness, 0.0);
    if (lambert) {
        channels.push_back(FloatChannel(openPBR ? "specular_weight" : "specular", 0.0f));
    } else {
        addUnit(openPBR ? "specular_weight" : "specular", pbr.specular_factor, 1.0);
        addColor("specular_color", pbr.specular_color);
    }
    if (pbr.specular_ior.has_value && !pbr.specular_ior.feature_disabled) {
        channels.push_back(FloatChannel(
            openPBR ? "specular_ior" : "specular_IOR", FiniteFloat(pbr.specular_ior.value_real)));
    }
    // ufbx also fills these two fields from legacy transparency, already used as opacity above.
    if (!legacy) {
        addUnit(openPBR ? "transmission_weight" : "transmission", pbr.transmission_factor, 0.0);
        addColor("transmission_color", pbr.transmission_color);
    }
    addUnit(openPBR ? "coat_weight" : "coat", pbr.coat_factor, 0.0);
    addColor("coat_color", pbr.coat_color);
    addUnit("coat_roughness", pbr.coat_roughness, 0.1);
    if (material.features.thin_walled.is_explicit) {
        channels.push_back({openPBR ? "geometry_thin_walled" : "thin_walled", SdfValueTypeNames->Bool,
            VtValue(material.features.thin_walled.enabled), nullptr, GfVec4f(0)});
    }
    return channels;
}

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

} // namespace fbx
