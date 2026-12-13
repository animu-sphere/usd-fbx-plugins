// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/base/gf/vec2f.h>

#include <optional>
#include <string>

struct ufbx_texture;

namespace fbx {

struct UVTransform {
    PXR_NS::GfVec2f scale{1};
    float rotation = 0.0f;
    PXR_NS::GfVec2f translation{0};
};

struct TextureSource {
    std::string assetPath;
    std::optional<UVTransform> uvTransform;
    bool clampU = false;
    bool clampV = false;
};

TextureSource GetTextureSource(const ufbx_texture& texture, const std::string& source);

} // namespace fbx
