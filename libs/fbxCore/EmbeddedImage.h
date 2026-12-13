// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

struct ufbx_texture;

namespace fbx {

// Empty for media outside the supported image formats.
std::string EmbeddedImagePath(const ufbx_texture& texture);

} // namespace fbx
