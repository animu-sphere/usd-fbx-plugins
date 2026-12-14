// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <span>
#include <string>

struct ufbx_scene;

namespace fbx {

inline constexpr std::size_t MaxInputBytes = 128 * 1024 * 1024;

enum class SceneContent { Full, Metadata, Media };

struct SceneLoadOptions {
    bool animation = false;
    bool skinning = true;
};

struct SceneDeleter {
    void operator()(ufbx_scene* scene) const;
};

using Scene = std::unique_ptr<ufbx_scene, SceneDeleter>;

Scene LoadScene(
    std::span<const char> bytes, SceneContent content, std::string& error, const SceneLoadOptions& load);

} // namespace fbx
