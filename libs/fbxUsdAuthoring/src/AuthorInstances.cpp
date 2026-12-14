// SPDX-License-Identifier: Apache-2.0
#include "AuthorInstances.h"

#include "AuthorMesh.h"
#include "ufbx.h"

#include <pxr/usd/sdf/reference.h>

#include <algorithm>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

void FindInstances(const ufbx_scene& scene, MeshInstanceGroups& instances)
{
    for (const auto* mesh : scene.meshes) {
        if (mesh->instances.count < 2 || mesh->skin_deformers.count || mesh->blend_deformers.count
            || mesh->cache_deformers.count) {
            continue;
        }
        if (std::count_if(mesh->instances.begin(), mesh->instances.end(),
                [mesh](const ufbx_node* node) { return node->mesh == mesh; })
            < 2) {
            continue;
        }
        const auto& slots = mesh->face_material;
        const std::uint32_t slot = slots.count ? slots.data[0] : 0;
        if (slots.count
            && (slots.count != mesh->faces.count
                || !std::all_of(slots.begin(), slots.end(), [slot](auto value) { return value == slot; }))) {
            continue;
        }
        instances.emplace(mesh->typed_id, MeshInstances{slot, {}, {}});
    }
}

bool AuthorInstances(const SdfPrimSpecHandle& root, const ufbx_scene& scene,
    const MeshInstanceGroups& instances, MeshBudget& budget, std::string& error)
{
    if (instances.empty()) {
        return true;
    }
    const auto scope = SdfPrimSpec::New(root, "__Prototypes", SdfSpecifierClass, "Scope");
    if (!scope) {
        error = "could not author the mesh prototype scope";
        return false;
    }
    for (const auto& [id, group] : instances) {
        if (group.geometries.empty()) {
            continue;
        }
        const auto prototype =
            SdfPrimSpec::New(scope, "Mesh_" + std::to_string(id), SdfSpecifierDef, "Xform");
        const auto mesh =
            prototype ? SdfPrimSpec::New(prototype, "Mesh", SdfSpecifierDef, "Mesh") : SdfPrimSpecHandle{};
        if (!mesh) {
            error = "could not author the shared mesh at " + group.geometries.front()->GetPath().GetString();
            return false;
        }
        if (!AuthorMeshData(mesh, *scene.meshes.data[id], budget, group.uvNames.get(), error)) {
            return false;
        }
        for (const auto& geometry : group.geometries) {
            geometry->GetReferenceList().GetExplicitItems().push_back(SdfReference({}, prototype->GetPath()));
            geometry->SetInstanceable(true);
        }
    }
    return true;
}

} // namespace fbx
