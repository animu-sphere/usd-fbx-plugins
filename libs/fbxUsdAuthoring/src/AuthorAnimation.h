// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/base/gf/matrix4d.h>
#include <pxr/usd/sdf/layer.h>

#include <string>
#include <vector>

struct ufbx_matrix;
struct ufbx_node;
struct ufbx_scene;

namespace fbx {

struct Animation;
struct BlendShapeTrack;
struct SkeletonTrack;

struct TransformSamples {
    PXR_NS::SdfPath path;
    PXR_NS::GfMatrix4d defaultValue;
    bool hasSamples = false;
};

struct NodeSamples {
    TransformSamples local;
    TransformSamples geometry;
};

struct OpticsTrack {
    std::size_t nodeId;
    ufbx_matrix (*getTransform)(const ufbx_node&);
    TransformSamples samples;
};

struct NodeTracks {
    std::vector<NodeSamples> samples;
    std::vector<OpticsTrack> optics;
};

bool AuthorAnimation(const PXR_NS::SdfLayerRefPtr& layer, const ufbx_scene& scene, const Animation& animation,
    const std::vector<double>& seconds, NodeTracks& tracks, std::vector<SkeletonTrack>& skeletons,
    std::vector<BlendShapeTrack>& blendShapes, std::string& error);

} // namespace fbx
