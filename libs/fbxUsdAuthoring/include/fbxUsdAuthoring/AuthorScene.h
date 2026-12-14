// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "fbxCore/Animation.h"

#include <pxr/usd/sdf/layer.h>

#include <string>

struct ufbx_scene;

namespace fbx {

enum class MaterialMode { Preview, StandardSurface, OpenPBR };

struct ImportOptions {
    AnimationOptions animation;
    bool skinning = true;
    bool blendShapes = true;
    bool cameras = true;
    bool lights = true;
    bool instancing = true;
    MaterialMode materialMode = MaterialMode::OpenPBR;
};

PXR_NS::SdfLayerRefPtr AuthorScene(const ufbx_scene& scene, const ImportOptions& options,
    const std::string& source, bool metadataOnly, std::string& error);

} // namespace fbx
