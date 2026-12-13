// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "AuthorInstances.h"

#include <cstddef>

struct ufbx_mesh;
struct ufbx_node;

namespace fbx {

struct SceneBindings;

struct MeshBudget {
    std::size_t points = 3'000'000;
    std::size_t corners = 12'000'000;
    std::size_t attributeBytes = 256 * 1024 * 1024;
    std::size_t uvSets = 100'000;
};

bool AuthorMeshData(const PXR_NS::SdfPrimSpecHandle& prim, const ufbx_mesh& mesh, MeshBudget& budget,
    std::vector<std::string>* uvNames, std::string& error);
bool AuthorMesh(const PXR_NS::SdfPrimSpecHandle& geometry, const ufbx_node& node, MeshBudget& budget,
    SceneBindings& bindings, MeshInstanceGroups& instances, bool blendShapes, std::string& error);

} // namespace fbx
