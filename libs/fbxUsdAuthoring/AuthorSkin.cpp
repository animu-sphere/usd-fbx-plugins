// SPDX-License-Identifier: Apache-2.0
#include "AuthorSkin.h"

#include "LayerAttribute.h"
#include "SceneTransform.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/relationshipSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usd/tokens.h>
#include <pxr/usd/usdGeom/tokens.h>
#include <pxr/usd/usdSkel/tokens.h>
#include <pxr/usd/usdSkel/utils.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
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
            if (std::string_view(linkMode.data, linkMode.length) != "Normalize") {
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

bool SetRelationship(const SdfPrimSpecHandle& prim, const TfToken& name, const SdfPath& target)
{
    const auto rel = SdfRelationshipSpec::New(prim, name.GetString(), false);
    if (!rel) {
        return false;
    }
    rel->GetTargetPathList().GetExplicitItems().push_back(target);
    return true;
}

bool ApplySkelBinding(const SdfPrimSpecHandle& prim)
{
    // Obtain the list-op value from the USD runtime to preserve its VtValue type identity.
    static const auto metadata = [] {
        std::array<VtValue, 2> values;
        const auto layer = SdfLayer::CreateAnonymous("fbx-skel-binding.usda");
        if (layer && layer->ImportFromString(R"(#usda 1.0
def "Skin" (prepend apiSchemas = ["SkelBindingAPI"]) {}
def "SkinAndMaterial" (prepend apiSchemas = ["MaterialBindingAPI", "SkelBindingAPI"]) {}
)")) {
            values[0] = layer->GetField(SdfPath("/Skin"), UsdTokens->apiSchemas);
            values[1] = layer->GetField(SdfPath("/SkinAndMaterial"), UsdTokens->apiSchemas);
        }
        return values;
    }();
    auto layer = prim->GetLayer();
    const auto& value = metadata[layer->HasField(prim->GetPath(), UsdTokens->apiSchemas) ? 1 : 0];
    if (value.IsEmpty()) {
        return false;
    }
    layer->SetField(prim->GetPath(), UsdTokens->apiSchemas, value);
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

bool AuthorSkin(const SdfPrimSpecHandle& scope, const MeshSkinBinding& binding,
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
    const auto rootPath = scope->GetPath().GetParentPath();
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
        track.joints.push_back(nodePaths[node->typed_id].MakeRelativePath(rootPath).GetToken());
    }

    const int geometryJointIndex = static_cast<int>(track.joints.size());
    if (influences.hasUnweightedPoints) {
        // UsdSkel expects normalized weights. A geometry joint reproduces the FBX
        // geometry transform for control points with no positive weights.
        track.hasGeometryJoint = true;
        track.nodes.push_back(binding.node);
        track.rest.push_back(ToUsdMatrix(binding.node->geometry_to_node));
        binds.push_back(ToUsdMatrix(geomBind));
        track.joints.push_back(path.GetParentPath().MakeRelativePath(rootPath).GetToken());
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
        || !SetRelationship(binding.mesh, UsdSkelTokens->skelSkeleton, track.skeleton->GetPath())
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

bool Decompose(const VtMatrix4dArray& matrices, VtVec3fArray& translations, VtQuatfArray& rotations,
    VtVec3hArray& scales)
{
    if (!UsdSkelDecomposeTransforms(TfSpan(matrices.cdata(), matrices.size()),
            TfSpan(translations.data(), translations.size()), TfSpan(rotations.data(), rotations.size()),
            TfSpan(scales.data(), scales.size()))) {
        return false;
    }
    // A matrix with shear cannot be represented by SkelAnimation TRS. Allow
    // rounding from its half-precision scale and float translation/rotation.
    for (std::size_t joint = 0; joint < matrices.size(); ++joint) {
        GfMatrix4d roundTrip;
        UsdSkelMakeTransform(translations[joint], rotations[joint], scales[joint], &roundTrip);
        for (int row = 0; row < 4; ++row) {
            const double tolerance = row == 3 ? 1e-6 : 5e-4;
            const auto originalRow = matrices[joint].GetRow3(row);
            const auto rowScale =
                std::max({std::abs(originalRow[0]), std::abs(originalRow[1]), std::abs(originalRow[2])});
            for (int col = 0; col < 3; ++col) {
                const double value = roundTrip[row][col];
                const double original = originalRow[col];
                const auto scale = row == 3 ? std::abs(original) : rowScale;
                if (!std::isfinite(value) || std::abs(value - original) > tolerance * scale) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace

bool AuthorSkins(const SdfPrimSpecHandle& root, const ufbx_scene& scene,
    const std::vector<MeshSkinBinding>& bindings, const std::vector<SdfPath>& nodePaths,
    const std::string& source, std::size_t sampleCount, std::vector<SkeletonTrack>& tracks,
    std::string& error)
{
    SdfPrimSpecHandle scope;
    SkinBudget budget;
    for (const auto& binding : bindings) {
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
            std::string name = "Skeletons";
            for (std::size_t suffix = 1;
                 root->GetLayer()->GetPrimAtPath(root->GetPath().AppendChild(TfToken(name))); ++suffix) {
                name = "Skeletons_" + std::to_string(suffix);
            }
            scope = SdfPrimSpec::New(root, name, SdfSpecifierDef, "Scope");
            if (!scope) {
                error = "could not author the skeleton scope";
                return false;
            }
            root->SetTypeName("SkelRoot");
        }
        const auto worldToRoot = ufbx_matrix_invert(&rootWorld);
        SkeletonTrack track;
        if (!AuthorSkin(scope, binding, worldToRoot, nodePaths, sampleCount, budget, track, error)) {
            return false;
        }
        if (sampleCount) {
            tracks.push_back(std::move(track));
        }
    }
    return true;
}

bool AuthorSkeletonSample(const ufbx_scene& evaluated, SkeletonTrack& track,
    const std::vector<double>& timeCodes, std::size_t index, std::size_t& budget, std::string& error)
{
    VtMatrix4dArray matrices;
    matrices.reserve(track.nodes.size());
    const auto& skeletonPath = track.skeleton->GetPath();
    const auto location = [&] {
        return skeletonPath.GetString() + " at time code " + std::to_string(timeCodes[index]);
    };
    for (std::size_t joint = 0; joint < track.nodes.size(); ++joint) {
        const auto& node = *evaluated.nodes.data[track.nodes[joint]->typed_id];
        ufbx_matrix local;
        if (track.hasGeometryJoint && joint + 1 == track.nodes.size()) {
            local = node.geometry_to_node;
        } else if (!GetLocalTransform(node, local)) {
            error = "could not represent FBX joint transform at " + location();
            return false;
        }
        if (!IsFinite(local)) {
            error = "non-finite FBX joint transform at " + location();
            return false;
        }
        matrices.push_back(ToUsdMatrix(local));
    }

    const bool firstSample = track.translations.IsEmpty();
    if (firstSample && matrices == track.rest) {
        return true;
    }
    const auto count = matrices.size();
    if (firstSample && count > budget / timeCodes.size()) {
        error = "animation joint sample budget exceeded at " + location();
        return false;
    }
    VtVec3fArray translations(count);
    VtQuatfArray rotations(count);
    VtVec3hArray scales(count);
    if (!Decompose(matrices, translations, rotations, scales)) {
        error = "FBX joint transforms cannot be represented by UsdSkel TRS at " + location();
        return false;
    }
    const auto layer = track.skeleton->GetLayer();
    const auto writeSample = [&](std::size_t i, const VtVec3fArray& translations,
                                 const VtQuatfArray& rotations, const VtVec3hArray& scales) {
        layer->SetTimeSample(track.translations, timeCodes[i], VtValue(translations));
        layer->SetTimeSample(track.rotations, timeCodes[i], VtValue(rotations));
        layer->SetTimeSample(track.scales, timeCodes[i], VtValue(scales));
    };
    if (firstSample) {
        budget -= count * timeCodes.size();
        const auto anim = SdfPrimSpec::New(track.skeleton, "Animation", SdfSpecifierDef, "SkelAnimation");
        if (!anim || !ApplySkelBinding(track.skeleton)
            || !SetRelationship(track.skeleton, UsdSkelTokens->skelAnimationSource, anim->GetPath())
            || !SetAttribute(anim, UsdSkelTokens->joints, SdfValueTypeNames->TokenArray,
                VtValue(track.joints), SdfVariabilityUniform)) {
            error = "could not author skeleton animation at " + location();
            return false;
        }
        const auto t = SdfAttributeSpec::New(
            anim, UsdSkelTokens->translations.GetString(), SdfValueTypeNames->Float3Array);
        const auto r =
            SdfAttributeSpec::New(anim, UsdSkelTokens->rotations.GetString(), SdfValueTypeNames->QuatfArray);
        const auto s =
            SdfAttributeSpec::New(anim, UsdSkelTokens->scales.GetString(), SdfValueTypeNames->Half3Array);
        if (!t || !r || !s) {
            error = "could not author skeleton animation samples at " + location();
            return false;
        }
        track.translations = t->GetPath();
        track.rotations = r->GetPath();
        track.scales = s->GetPath();
        if (index) {
            VtVec3fArray restTranslations(count);
            VtQuatfArray restRotations(count);
            VtVec3hArray restScales(count);
            if (!Decompose(track.rest, restTranslations, restRotations, restScales)) {
                error = "FBX joint rest transforms cannot be represented by UsdSkel TRS at " + location();
                return false;
            }
            for (std::size_t i = 0; i < index; ++i) {
                writeSample(i, restTranslations, restRotations, restScales);
            }
        }
    }
    writeSample(index, translations, rotations, scales);
    return true;
}

} // namespace fbx
