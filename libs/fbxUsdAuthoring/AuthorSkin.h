// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/primSpec.h>

#include <string>
#include <vector>

struct ufbx_node;
struct ufbx_scene;

namespace fbx {

struct MeshSkinBinding {
    PXR_NS::SdfPrimSpecHandle mesh;
    const ufbx_node* node;
};

struct SkeletonTrack {
    PXR_NS::SdfPrimSpecHandle skeleton;
    PXR_NS::VtTokenArray joints;
    PXR_NS::VtMatrix4dArray rest;
    std::vector<const ufbx_node*> nodes;
    bool hasGeometryJoint = false;
    PXR_NS::SdfPath translations;
    PXR_NS::SdfPath rotations;
    PXR_NS::SdfPath scales;
};

bool AuthorSkins(const PXR_NS::SdfPrimSpecHandle& root, const ufbx_scene& scene,
    const std::vector<MeshSkinBinding>& bindings, const std::vector<PXR_NS::SdfPath>& nodePaths,
    const std::string& source, std::size_t sampleCount, std::vector<SkeletonTrack>& tracks,
    std::string& error);
bool AuthorSkeletonSample(const ufbx_scene& evaluated, SkeletonTrack& track,
    const std::vector<double>& timeCodes, std::size_t index, std::size_t& budget, std::string& error);

} // namespace fbx
