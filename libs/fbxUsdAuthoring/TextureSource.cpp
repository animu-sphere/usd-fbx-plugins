// SPDX-License-Identifier: Apache-2.0
#include "TextureSource.h"

#include "EmbeddedImage.h"
#include "ufbx.h"

#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/ar/packageUtils.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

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
    std::string path(filename.data, filename.length);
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

} // namespace

TextureSource GetTextureSource(const ufbx_texture& texture, const std::string& source)
{
    TextureSource result;
    result.assetPath = TexturePath(texture, source);
    if (texture.has_uv_transform) {
        result.uvTransform = GetUVTransform(texture);
        if (!result.uvTransform) {
            result.assetPath.clear();
        }
    }
    result.clampU = texture.wrap_u == UFBX_WRAP_CLAMP;
    result.clampV = texture.wrap_v == UFBX_WRAP_CLAMP;
    return result;
}

} // namespace fbx
