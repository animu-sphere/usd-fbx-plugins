// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "SkelBinding.h"

#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>

#include <cstdint>
#include <string>
#include <vector>

struct ufbx_scene;

namespace fbx {

struct BlendShapeTrack {
    struct Channel {
        uint32_t id;
        double primaryWeight;
    };

    std::vector<Channel> channels;
    PXR_NS::VtFloatArray defaults;
    PXR_NS::SdfPath weights;
    bool hasSamples = false;
};

bool AuthorBlendShapes(const PXR_NS::SdfPrimSpecHandle& root, const std::vector<MeshDeformBinding>& bindings,
    std::size_t sampleCount, std::vector<BlendShapeTrack>& tracks, std::string& error);
bool AuthorBlendShapeSample(const PXR_NS::SdfLayerRefPtr& layer, const ufbx_scene& evaluated,
    BlendShapeTrack& track, const std::vector<double>& timeCodes, std::size_t index, std::size_t& budget,
    std::string& error);

} // namespace fbx
