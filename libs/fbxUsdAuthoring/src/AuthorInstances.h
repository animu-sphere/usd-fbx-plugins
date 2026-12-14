// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/primSpec.h>

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

struct ufbx_scene;

namespace fbx {

struct MeshBudget;

struct MeshInstances {
    std::uint32_t uniformSlot;
    std::vector<PXR_NS::SdfPrimSpecHandle> geometries;
    std::shared_ptr<std::vector<std::string>> uvNames;
};

using MeshInstanceGroups = std::map<std::uint32_t, MeshInstances>;

void FindInstances(const ufbx_scene& scene, MeshInstanceGroups& instances);
bool AuthorInstances(const PXR_NS::SdfPrimSpecHandle& root, const ufbx_scene& scene,
    const MeshInstanceGroups& instances, MeshBudget& budget, std::string& error);

} // namespace fbx
