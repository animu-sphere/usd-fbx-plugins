// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "TextureSource.h"

#include <pxr/base/gf/vec4f.h>
#include <pxr/base/vt/value.h>
#include <pxr/usd/sdf/valueTypeName.h>

#include <array>
#include <string_view>

struct ufbx_material;

namespace fbx {

struct Channel {
    std::string_view name;
    PXR_NS::SdfValueTypeName type;
    PXR_NS::VtValue value;
    const ufbx_texture* texture;
    PXR_NS::GfVec4f fallback;
    PXR_NS::GfVec4f scale{1};
    PXR_NS::GfVec4f bias{0};
    TextureSource source;
};

using Channels = std::array<Channel, 6>;

Channels MakeChannels(const ufbx_material& material);
bool IsFinite(const Channel& channel);

} // namespace fbx
