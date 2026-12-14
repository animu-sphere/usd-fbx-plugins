// SPDX-License-Identifier: Apache-2.0
#include "fbxCore/EmbeddedImage.h"

#include "ufbx.h"

#include <cstring>
#include <string_view>

namespace fbx {

std::string EmbeddedImagePath(const ufbx_texture& texture)
{
    constexpr std::string_view png("\x89PNG\r\n\x1a\n", 8);
    constexpr std::string_view jpeg("\xff\xd8\xff", 3);
    const auto startsWith = [&](std::string_view signature) {
        return texture.content.size >= signature.size()
            && std::memcmp(texture.content.data, signature.data(), signature.size()) == 0;
    };
    if (startsWith(png)) {
        return "images/" + std::to_string(texture.typed_id) + ".png";
    }
    if (startsWith(jpeg)) {
        return "images/" + std::to_string(texture.typed_id) + ".jpg";
    }
    return {};
}

} // namespace fbx
