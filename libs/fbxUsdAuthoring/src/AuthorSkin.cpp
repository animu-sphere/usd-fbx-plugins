// SPDX-License-Identifier: Apache-2.0
#include "AuthorSkin.h"

#include "LayerAttribute.h"
#include "SceneTransform.h"
#include "fbxCore/StringView.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdSkel/tokens.h>

#include <algorithm>
#include <cmath>
#include <unordered_map>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

struct SkinBudget {
    std::size_t joints = 100'000;
    std::size_t influences = 16'000'000;
    std::size_t jointEvaluations = 10'000'000;
};

struct Influences {
    VtIntArray indices;
    VtFloatArray weights;
    int width = 0;
    bool hasUnweightedPoints = false;
};

bool CanInvert(const ufbx_matrix& matrix)
{
    const auto determinant = ufbx_matrix_determinant(&matrix);
    return IsFinite(matrix) && std::isfinite(determinant) && determinant != 0.0;
}

const char* UnsupportedSkin(const ufbx_mesh& mesh)
{
    if (mesh.skin_deformers.count != 1) {
        return "multiple skin deformers";
    }
    const auto& skin = *mesh.skin_deformers.data[0];
    if (!skin.clusters.count) {
        return "no connected skin clusters";
    }
    if (skin.skinning_method != UFBX_SKINNING_METHOD_LINEAR
        && skin.skinning_method != UFBX_SKINNING_METHOD_RIGID) {
        return "dual-quaternion or blended skinning";
    }
    for (const auto* cluster : skin.clusters) {
        const auto* dom = cluster->element.dom_node;
        const auto* mode = dom ? ufbx_dom_find(dom, "Mode") : nullptr;
        if (mode) {
            if (!mode->values.count || mode->values.data[0].type != UFBX_DOM_VALUE_STRING) {
                return "invalid skin cluster link mode";
            }
            const auto& linkMode = mode->values.data[0].value_str;
            if (ToStringView(linkMode) != "Normalize") {
                return "skin cluster link mode other than Normalize";
            }
        }
    }
    return nullptr;
}

bool ReadInfluences(
    const ufbx_skin_deformer& skin, std::size_t pointCount, SkinBudget& budget, Influences& result)
{
    if (pointCount == 0 || skin.vertices.count < pointCount) {
        return false;
    }
    const auto width = std::max<std::size_t>(1, skin.max_weights_per_vertex);
    if (width > budget.influences / pointCount) {
        return false;
    }
    budget.influences -= width * pointCount;
    result.width = static_cast<int>(width);
    result.indices.resize(pointCount * width);
    result.weights.resize(pointCount * width);
    for (std::size_t i = 0; i < pointCount; ++i) {
        const auto& vertex = skin.vertices.data[i];
        if (vertex.num_weights > width || vertex.weight_begin > skin.weights.count
            || vertex.num_weights > skin.weights.count - vertex.weight_begin) {
            return false;
        }
        const std::size_t offset = i * width;
        double total = 0.0;
        for (std::size_t j = 0; j < vertex.num_weights; ++j) {
            const auto& influence = skin.weights.data[vertex.weight_begin + j];
            if (influence.cluster_index >= skin.clusters.count || !std::isfinite(influence.weight)
                || influence.weight < 0.0) {
                return false;
            }
            total += influence.weight;
        }
        if (!std::isfinite(total)) {
            return false;
        }
        if (total == 0.0) {
            result.indices[offset] = -1;
            result.weights[offset] = 1.0f;
            result.hasUnweightedPoints = true;
            continue;
        }
        for (std::size_t j = 0; j < vertex.num_weights; ++j) {
            const auto& influence = skin.weights.data[vertex.weight_begin + j];
            result.indices[offset + j] = static_cast<int>(influence.cluster_index);
            result.weights[offset + j] = static_cast<float>(influence.weight / total);
        }
    }
    return true;
}

bool SetInfluencePrimvar(const SdfAttributeSpecHandle& attr, int width)
{
    if (!attr) {
        return false;
    }
    attr->GetLayer()->SetField(attr->GetPath(), UsdGeomTokens->interpolation, UsdGeomTokens->vertex);
    attr->GetLayer()->SetField(attr->GetPath(), UsdGeomTokens->elementSize, width);
    return true;
}

const ufbx_matrix& GetAncestorBind(const ufbx_node& node)
{
    if (node.bind_pose) {
        const auto& poses = node.bind_pose->bone_poses;
        const auto found = std::lower_bound(poses.begin(), poses.end(), node.typed_id,
            [](const ufbx_bone_pose& pose, uint32_t id) { return pose.bone_node->typed_id < id; });
        if (found != poses.end() && found->bone_node == &node) {
            return found->bone_to_world;
        }
    }
    return node.node_to_world;
}

bool AuthorSkin(const SdfPrimSpecHandle& scope, const SdfPath& scenePath, const MeshDeformBinding& binding,
    const ufbx_matrix& worldToRoot, const std::vector<SdfPath>& nodePaths, std::size_t sampleCount,
    SkinBudget& budget, SkeletonTrack& track, std::string& error)
{
    const auto& mesh = *binding.node->mesh;
    const auto& skin = *mesh.skin_deformers.data[0];
    const auto& path = binding.mesh->GetPath();
    std::unordered_map<const ufbx_node*, const ufbx_matrix*> jointBinds;
    ufbx_matrix geomBind;
    for (std::size_t i = 0; i < skin.clusters.count; ++i) {
        const auto& cluster = *skin.clusters.data[i];
        const auto* node = cluster.bone_node;
        if (!node || node->is_root || !CanInvert(cluster.bind_to_world)
            || !CanInvert(cluster.geometry_to_bone)) {
            error = "invalid or singular skin cluster bind transform at " + path.GetString();
            return false;
        }
        if (std::any_of(cluster.vertices.begin(), cluster.vertices.end(),
                [&](uint32_t vertex) { return vertex >= skin.vertices.count; })) {
            error = "invalid skin control point index at " + path.GetString();
            return false;
        }
        // In column-vector order, each cluster maps mesh-local points to its bone.
        // Reconstruct the common geometry bind from that map and the bone bind.
        const auto meshBindWorld = ufbx_matrix_mul(&cluster.bind_to_world, &cluster.geometry_to_bone);
        const auto meshBind = ufbx_matrix_mul(&worldToRoot, &meshBindWorld);
        const auto [it, inserted] = jointBinds.emplace(node, &cluster.bind_to_world);
        if (!CanInvert(meshBind) || (i && !MatricesMatch(geomBind, meshBind))
            || (!inserted && !MatricesMatch(*it->second, cluster.bind_to_world))) {
            error = "skin clusters do not share a consistent geometry and joint bind at " + path.GetString();
            return false;
        }
        geomBind = meshBind;
    }

    Influences influences;
    if (!ReadInfluences(skin, mesh.vertices.count, budget, influences)) {
        error = "invalid skin weights or skin influence budget exceeded at " + path.GetString();
        return false;
    }
    if (influences.hasUnweightedPoints) {
        jointBinds.try_emplace(binding.node, nullptr);
    }
    // Include the FBX ancestors so joint locals preserve pivots and scale inheritance.
    for (const auto* cluster : skin.clusters) {
        for (auto* node = cluster->bone_node->parent; !node->is_root; node = node->parent) {
            jointBinds.try_emplace(node, nullptr);
        }
    }
    if (influences.hasUnweightedPoints) {
        for (auto* node = binding.node->parent; node && !node->is_root; node = node->parent) {
            jointBinds.try_emplace(node, nullptr);
        }
    }
    const auto jointCount = jointBinds.size() + influences.hasUnweightedPoints;
    if (jointCount > budget.joints || (sampleCount && jointCount > budget.jointEvaluations / sampleCount)) {
        error = "skeleton joint or evaluation budget exceeded at " + path.GetString();
        return false;
    }
    budget.joints -= jointCount;
    budget.jointEvaluations -= jointCount * sampleCount;

    track.nodes.reserve(jointBinds.size());
    for (const auto& joint : jointBinds) {
        track.nodes.push_back(joint.first);
    }
    std::sort(track.nodes.begin(), track.nodes.end(), [&](const auto* lhs, const auto* rhs) {
        return nodePaths[lhs->typed_id] < nodePaths[rhs->typed_id];
    });

    VtMatrix4dArray binds;
    binds.reserve(jointCount);
    track.rest.reserve(jointCount);
    track.joints.reserve(jointCount);
    // The Scene wrapper adds no FBX joint. Keep tokens relative to the model hierarchy.
    std::unordered_map<const ufbx_node*, int> jointIndices;
    for (const auto* node : track.nodes) {
        jointIndices.emplace(node, static_cast<int>(track.joints.size()));
        const auto* bind = jointBinds.at(node);
        const auto bindInRoot = ufbx_matrix_mul(&worldToRoot, bind ? bind : &GetAncestorBind(*node));
        ufbx_matrix local;
        if (!CanInvert(bindInRoot) || !GetLocalTransform(*node, local)) {
            error = "could not represent skeleton bind or rest transform at "
                + nodePaths[node->typed_id].GetString();
            return false;
        }
        track.rest.push_back(ToUsdMatrix(local));
        binds.push_back(ToUsdMatrix(bindInRoot));
        track.joints.push_back(nodePaths[node->typed_id].MakeRelativePath(scenePath).GetToken());
    }

    const int geometryJointIndex = static_cast<int>(track.joints.size());
    if (influences.hasUnweightedPoints) {
        // UsdSkel expects normalized weights. A geometry joint reproduces the FBX
        // geometry transform for control points with no positive weights.
        track.hasGeometryJoint = true;
        track.nodes.push_back(binding.node);
        track.rest.push_back(ToUsdMatrix(binding.node->geometry_to_node));
        binds.push_back(ToUsdMatrix(geomBind));
        track.joints.push_back(path.GetParentPath().MakeRelativePath(scenePath).GetToken());
    }

    std::vector<int> clusterToJoint;
    clusterToJoint.reserve(skin.clusters.count);
    for (const auto* cluster : skin.clusters) {
        clusterToJoint.push_back(jointIndices.at(cluster->bone_node));
    }
    for (std::size_t i = 0; i < influences.indices.size(); ++i) {
        const auto index = influences.indices[i];
        influences.indices[i] = index < 0 ? geometryJointIndex : clusterToJoint[index];
    }

    const auto name = "Skeleton_" + std::to_string(binding.node->typed_id);
    track.skeleton = SdfPrimSpec::New(scope, name, SdfSpecifierDef, "Skeleton");
    if (!track.skeleton
        || !SetAttribute(track.skeleton, UsdSkelTokens->joints, SdfValueTypeNames->TokenArray,
            VtValue(track.joints), SdfVariabilityUniform)
        || !SetAttribute(track.skeleton, UsdSkelTokens->bindTransforms, SdfValueTypeNames->Matrix4dArray,
            VtValue(binds), SdfVariabilityUniform)
        || !SetAttribute(track.skeleton, UsdSkelTokens->restTransforms, SdfValueTypeNames->Matrix4dArray,
            VtValue(track.rest), SdfVariabilityUniform)
        || !ApplySkelBinding(binding.mesh)
        || !SetRelationship(binding.mesh, UsdSkelTokens->skelSkeleton, {track.skeleton->GetPath()})
        || !SetAttribute(binding.mesh, UsdSkelTokens->primvarsSkelGeomBindTransform,
            SdfValueTypeNames->Matrix4d, VtValue(ToUsdMatrix(geomBind)))
        || !SetInfluencePrimvar(SetAttribute(binding.mesh, UsdSkelTokens->primvarsSkelJointIndices,
                                    SdfValueTypeNames->IntArray, VtValue(influences.indices)),
            influences.width)
        || !SetInfluencePrimvar(SetAttribute(binding.mesh, UsdSkelTokens->primvarsSkelJointWeights,
                                    SdfValueTypeNames->FloatArray, VtValue(influences.weights)),
            influences.width)) {
        error = "could not author skeleton or skin binding at " + path.GetString();
        return false;
    }
    return true;
}

} // namespace

bool AuthorSkins(const SdfPrimSpecHandle& root, const SdfPath& scenePath, const ufbx_scene& scene,
    std::vector<MeshDeformBinding>& bindings, const std::vector<SdfPath>& nodePaths,
    const std::string& source, std::size_t sampleCount, std::vector<SkeletonTrack>& tracks,
    std::string& error)
{
    SdfPrimSpecHandle scope;
    SkinBudget budget;
    for (auto& binding : bindings) {
        if (!binding.node->mesh->skin_deformers.count) {
            continue;
        }
        const char* unsupported = UnsupportedSkin(*binding.node->mesh);
        if (unsupported) {
            TF_WARN("FBX '%s' mesh '%s' imported without skinning: %s", source.c_str(),
                binding.mesh->GetPath().GetText(), unsupported);
            continue;
        }
        const auto& rootWorld = scene.root_node->node_to_world;
        if (!scope) {
            if (!CanInvert(rootWorld)) {
                error = "singular FBX root transform for skinning";
                return false;
            }
            scope = SdfPrimSpec::New(root, "Skeletons", SdfSpecifierDef, "Scope");
            if (!scope) {
                error = "could not author the skeleton scope";
                return false;
            }
            root->SetTypeName("SkelRoot");
        }
        const auto worldToRoot = ufbx_matrix_invert(&rootWorld);
        SkeletonTrack track;
        if (!AuthorSkin(
                scope, scenePath, binding, worldToRoot, nodePaths, sampleCount, budget, track, error)) {
            return false;
        }
        binding.skeleton = track.skeleton;
        if (sampleCount) {
            tracks.push_back(std::move(track));
        }
    }
    return true;
}

} // namespace fbx
