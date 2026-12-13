// SPDX-License-Identifier: Apache-2.0
#include "AuthorOptics.h"

#include "LayerAttribute.h"
#include "ufbx.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdLux/tokens.h>

#include <array>
#include <cmath>
#include <limits>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

double Length(const ufbx_vec3& value)
{
    return std::hypot(value.x, value.y, value.z);
}

bool FitsFloat(double value)
{
    return std::abs(value) <= std::numeric_limits<float>::max();
}

bool PositiveFloat(double value)
{
    return FitsFloat(value) && static_cast<float>(value) > 0;
}

bool SetFloat(const SdfPrimSpecHandle& prim, const TfToken& name, double value)
{
    return static_cast<bool>(
        SetAttribute(prim, name, SdfValueTypeNames->Float, VtValue(static_cast<float>(value))));
}

bool SetBool(const SdfPrimSpecHandle& prim, const TfToken& name, bool value)
{
    return static_cast<bool>(SetAttribute(prim, name, SdfValueTypeNames->Bool, VtValue(value)));
}

bool ApplyLightSchemas(const SdfPrimSpecHandle& prim, bool spot)
{
    // Obtain list-op values from the USD runtime across the plugin boundary.
    static const auto metadata = [] {
        std::array<VtValue, 2> values;
        const auto layer = SdfLayer::CreateAnonymous("fbx-light-binding.usda");
        if (layer && layer->ImportFromString(R"(#usda 1.0
def "Light" (prepend apiSchemas = ["ShadowAPI"]) {}
def "Spot" (prepend apiSchemas = ["ShadowAPI", "ShapingAPI"]) {}
)")) {
            values[0] = layer->GetField(SdfPath("/Light"), UsdTokens->apiSchemas);
            values[1] = layer->GetField(SdfPath("/Spot"), UsdTokens->apiSchemas);
        }
        return values;
    }();
    const auto& schemas = metadata[spot ? 1 : 0];
    if (schemas.IsEmpty()) {
        return false;
    }
    prim->GetLayer()->SetField(prim->GetPath(), UsdTokens->apiSchemas, schemas);
    return true;
}

} // namespace

ufbx_matrix GetCameraTransform(const ufbx_node& node)
{
    ufbx_matrix basis{};
    // USD looks down -Z. FBX cameras look down +X with +Y up. The loader
    // mirrors X for left-handed files, so reverse the camera's forward and right axes there.
    const double sign = node.adjust_mirror_axis == UFBX_MIRROR_AXIS_X ? -1.0 : 1.0;
    basis.m20 = sign;
    basis.m11 = 1;
    basis.m02 = -sign;
    return ufbx_matrix_mul(&node.geometry_to_node, &basis);
}

ufbx_matrix GetLightTransform(const ufbx_node& node)
{
    ufbx_matrix basis{};
    // Rotate USD's -Z emission axis to FBX's -Y.
    basis.m00 = 1;
    basis.m21 = -1;
    basis.m12 = 1;
    return ufbx_matrix_mul(&node.geometry_to_node, &basis);
}

SdfPrimSpecHandle AuthorCamera(const SdfPrimSpecHandle& model, const ufbx_node& node, std::string& error)
{
    const auto& camera = *node.camera;
    const bool ortho = camera.projection_mode == UFBX_PROJECTION_MODE_ORTHOGRAPHIC;
    const auto local = GetCameraTransform(node);
    const auto world = ufbx_matrix_mul(&node.node_to_world, &local);
    const double depthScale = Length(world.cols[2]);
    const double nearClip = camera.near_plane == 0 ? 0.01 : camera.near_plane * depthScale;
    const double farClip = camera.far_plane == 0 ? 1000.0 : camera.far_plane * depthScale;

    // Lens values in USD are in tenths of a scene unit. The stage uses meters.
    const double focal = (camera.focal_length_mm == 0 ? 35.0 : camera.focal_length_mm) * 0.01;
    double width = camera.aperture_size_inch.x * 0.254;
    double height = camera.aperture_size_inch.y * 0.254;
    if (ortho) {
        width = camera.orthographic_size.x * Length(world.cols[0]) * 10;
        height = camera.orthographic_size.y * Length(world.cols[1]) * 10;
    } else if (camera.aperture_mode != UFBX_APERTURE_MODE_FOCAL_LENGTH
        && (camera.field_of_view_deg.x != 0 || camera.field_of_view_deg.y != 0)) {
        if (!(camera.field_of_view_deg.x > 0 && camera.field_of_view_deg.x < 180
                && camera.field_of_view_deg.y > 0 && camera.field_of_view_deg.y < 180)) {
            error = "invalid FBX camera field of view at " + model->GetPath().GetString();
            return {};
        }
        width = 2 * focal * camera.field_of_view_tan.x;
        height = 2 * focal * camera.field_of_view_tan.y;
    }

    if (!PositiveFloat(width) || !PositiveFloat(height) || !PositiveFloat(focal) || !PositiveFloat(nearClip)
        || !PositiveFloat(farClip) || static_cast<float>(nearClip) >= static_cast<float>(farClip)) {
        error =
            "invalid FBX camera aperture, focal length, or clipping range at " + model->GetPath().GetString();
        return {};
    }
    const auto prim = SdfPrimSpec::New(model, "Camera", SdfSpecifierDef, "Camera");
    if (prim
        && SetAttribute(prim, UsdGeomTokens->projection, SdfValueTypeNames->Token,
            VtValue(ortho ? UsdGeomTokens->orthographic : UsdGeomTokens->perspective), SdfVariabilityUniform)
        && SetFloat(prim, UsdGeomTokens->horizontalAperture, width)
        && SetFloat(prim, UsdGeomTokens->verticalAperture, height)
        && SetFloat(prim, UsdGeomTokens->focalLength, focal)
        && SetAttribute(prim, UsdGeomTokens->clippingRange, SdfValueTypeNames->Float2,
            VtValue(GfVec2f(nearClip, farClip)))) {
        return prim;
    }
    error = "could not author camera at " + model->GetPath().GetString();
    return {};
}

SdfPrimSpecHandle AuthorLight(const SdfPrimSpecHandle& model, const ufbx_node& node, std::string& error)
{
    const auto& light = *node.light;
    const bool spot = light.type == UFBX_LIGHT_SPOT;
    const bool pointEmitter = light.type == UFBX_LIGHT_POINT || spot;
    const bool directional = light.type == UFBX_LIGHT_DIRECTIONAL;
    const bool rectangle =
        light.type == UFBX_LIGHT_AREA && light.area_shape == UFBX_LIGHT_AREA_SHAPE_RECTANGLE;
    const auto& type = directional ? UsdLuxTokens->DistantLight
        : rectangle                ? UsdLuxTokens->RectLight
                                   : UsdLuxTokens->SphereLight;
    const double outer = light.outer_angle == 0 && light.inner_angle == 0 ? 45.0 : light.outer_angle;
    const auto& color = light.color;
    if (!FitsFloat(light.intensity) || !FitsFloat(color.x) || !FitsFloat(color.y) || !FitsFloat(color.z)
        || (spot && !(outer > 0 && outer <= 180 && light.inner_angle >= 0 && light.inner_angle <= outer))) {
        error = "invalid FBX light color, intensity, or cone at " + model->GetPath().GetString();
        return {};
    }

    const auto prim = SdfPrimSpec::New(model, "Light", SdfSpecifierDef, type.GetString());
    if (prim && ApplyLightSchemas(prim, spot)
        && SetFloat(prim, UsdLuxTokens->inputsIntensity, light.cast_light ? light.intensity : 0.0)
        && SetAttribute(prim, UsdLuxTokens->inputsColor, SdfValueTypeNames->Color3f,
            VtValue(GfVec3f(color.x, color.y, color.z)))
        && SetBool(prim, UsdLuxTokens->inputsShadowEnable, light.cast_shadows)
        && (!directional || SetFloat(prim, UsdLuxTokens->inputsAngle, 0))
        && (!pointEmitter || SetBool(prim, UsdLuxTokens->treatAsPoint, true))
        && (!spot
            || (SetFloat(prim, UsdLuxTokens->inputsShapingConeAngle, outer * 0.5)
                && SetFloat(prim, UsdLuxTokens->inputsShapingConeSoftness, 1 - light.inner_angle / outer)))) {
        return prim;
    }
    error = "could not author light at " + model->GetPath().GetString();
    return {};
}

} // namespace fbx
