// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "MaterialChannels.h"

#include <pxr/usd/sdf/primSpec.h>

namespace fbx {

using UVNames = std::array<std::string_view, std::tuple_size_v<Channels>>;

bool AuthorNetwork(
    const PXR_NS::SdfPrimSpecHandle& material, const Channels& channels, const UVNames& uvNames);

} // namespace fbx
