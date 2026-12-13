// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/layer.h>

#include <string>

struct ufbx_scene;

namespace fbx {

PXR_NS::SdfLayerRefPtr AuthorScene(
    const ufbx_scene& scene, const std::string& source, bool metadataOnly, std::string& error);

} // namespace fbx
