// SPDX-License-Identifier: Apache-2.0
#include "MaterialChannels.h"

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
    return std::abs(value) <= std::numeric_limits<float>::max() ? float(value)
                                                                : std::numeric_limits<float>::quiet_NaN();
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

Channel ScalarChannel(std::string_view name, double value, const ufbx_texture* texture)
{
    // Check finiteness before clamping so infinity cannot become an authored value.
    const float scalar =
        std::isfinite(value) ? float(std::clamp(value, 0.0, 1.0)) : std::numeric_limits<float>::quiet_NaN();
    return {name, SdfValueTypeNames->Float, VtValue(scalar), texture, GfVec4f(scalar)};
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
