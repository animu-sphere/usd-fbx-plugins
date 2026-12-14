// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "MaterialChannels.h"

#include <pxr/usd/sdf/primSpec.h>

#include <span>

namespace fbx {

bool AuthorMaterialX(const PXR_NS::SdfPrimSpecHandle& material, MaterialMode mode,
    std::span<const Channel> channels, std::span<const std::string_view> uvNames);

} // namespace fbx
