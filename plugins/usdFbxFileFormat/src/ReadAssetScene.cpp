// SPDX-License-Identifier: Apache-2.0
#include "ReadAssetScene.h"

#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolver.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

Scene ReadAssetScene(
    const ArResolvedPath& path, SceneContent content, std::string& error, const SceneLoadOptions& load)
{
    const auto asset = ArGetResolver().OpenAsset(path);
    if (!asset) {
        error = "could not open the asset through ArResolver";
        return {};
    }
    const auto size = asset->GetSize();
    if (size == 0 || size > MaxInputBytes) {
        error = "input is empty or exceeds 128 MiB";
        return {};
    }
    const auto bytes = asset->GetBuffer();
    if (!bytes) {
        error = "could not read the ArAsset buffer";
        return {};
    }
    return LoadScene(std::span<const char>(bytes.get(), size), content, error, load);
}

} // namespace fbx
