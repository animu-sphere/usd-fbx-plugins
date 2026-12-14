// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AuthorInstances.h"

struct ufbx_matrix;
struct ufbx_node;

namespace fbx {

struct ImportOptions;
struct MeshBudget;
struct NodeTracks;
struct SceneBindings;
struct TransformSamples;

bool SetTransform(
    const PXR_NS::SdfPrimSpecHandle& prim, const ufbx_matrix& matrix, TransformSamples* samples);
bool AuthorChildren(const PXR_NS::SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    const ImportOptions& options, SceneBindings& bindings, MeshInstanceGroups& instances, NodeTracks& tracks,
    std::string& error);

} // namespace fbx
