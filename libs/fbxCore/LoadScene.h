// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <memory>
#include <span>
#include <string>

struct ufbx_scene;

namespace fbx {

inline constexpr std::size_t MaxInputBytes = 128 * 1024 * 1024;

struct SceneDeleter {
    void operator()(ufbx_scene* scene) const;
};

using Scene = std::unique_ptr<ufbx_scene, SceneDeleter>;

Scene LoadScene(std::span<const char> bytes, bool metadataOnly, std::string& error);

} // namespace fbx
