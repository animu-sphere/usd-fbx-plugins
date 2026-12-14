// SPDX-License-Identifier: Apache-2.0
#include "fbxCore/EmbeddedImage.h"
#include "ReadAssetScene.h"

#include "ufbx.h"

#include <pxr/usd/ar/definePackageResolver.h>
#include <pxr/usd/ar/inMemoryAsset.h>
#include <pxr/usd/ar/threadLocalScopedCache.h>

#include <charconv>
#include <mutex>
#include <optional>
#include <string_view>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

std::optional<std::size_t> TextureIndex(std::string_view path)
{
    constexpr std::string_view directory = "images/";
    const auto dot = path.find('.', directory.size());
    if (!path.starts_with(directory) || dot == std::string_view::npos
        || (path.substr(dot) != ".png" && path.substr(dot) != ".jpg")) {
        return {};
    }
    std::size_t index = 0;
    const auto [end, error] = std::from_chars(path.data() + directory.size(), path.data() + dot, index);
    if (error != std::errc{} || end != path.data() + dot) {
        return {};
    }
    return index;
}

struct MediaCache {
    std::mutex mutex;
    std::string path;
    std::shared_ptr<const ufbx_scene> scene;
};

} // namespace

class UsdFbxPackageResolver final : public ArPackageResolver {
public:
    std::string Resolve(const std::string& package, const std::string& entry) override
    {
        return FindImage(package, entry) ? entry : std::string{};
    }

    std::shared_ptr<ArAsset> OpenAsset(const std::string& package, const std::string& entry) override
    {
        const auto texture = FindImage(package, entry);
        if (!texture) {
            return {};
        }
        const std::shared_ptr<const char> bytes(texture, static_cast<const char*>(texture->content.data));
        return ArInMemoryAsset::FromBuffer(bytes, texture->content.size);
    }

    void BeginCacheScope(VtValue* data) override
    {
        _cache.BeginCacheScope(data);
    }
    void EndCacheScope(VtValue* data) override
    {
        _cache.EndCacheScope(data);
    }

private:
    std::shared_ptr<const ufbx_texture> FindImage(const std::string& package, const std::string& entry)
    {
        const auto index = TextureIndex(entry);
        if (!index) {
            return {};
        }
        const auto scene = ReadMedia(package);
        if (!scene || *index >= scene->textures.count) {
            return {};
        }
        const auto* texture = scene->textures.data[*index];
        if (texture->type != UFBX_TEXTURE_FILE || fbx::EmbeddedImagePath(*texture) != entry) {
            return {};
        }
        return {scene, texture};
    }

    std::shared_ptr<const ufbx_scene> ReadMedia(const std::string& package)
    {
        const auto cache = _cache.GetCurrentCache();
        if (cache) {
            const std::lock_guard lock(cache->mutex);
            if (cache->path == package) {
                return cache->scene;
            }
        }
        std::string error;
        std::shared_ptr<const ufbx_scene> scene =
            fbx::ReadAssetScene(ArResolvedPath(package), fbx::SceneContent::Media, error);
        // Keep only one package per scope. Returned assets retain their own backing scene.
        if (cache) {
            const std::lock_guard lock(cache->mutex);
            if (cache->path == package) {
                return cache->scene;
            }
            cache->path = package;
            cache->scene = scene;
        }
        return scene;
    }

    ArThreadLocalScopedCache<MediaCache> _cache;
};

AR_DEFINE_PACKAGE_RESOLVER(UsdFbxPackageResolver, ArPackageResolver);

PXR_NAMESPACE_CLOSE_SCOPE
