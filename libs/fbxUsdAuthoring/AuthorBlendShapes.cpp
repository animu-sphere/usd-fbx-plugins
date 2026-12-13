// SPDX-License-Identifier: Apache-2.0
#include "AuthorBlendShapes.h"

#include "LayerAttribute.h"
#include "ufbx.h"

#include <pxr/base/tf/stringUtils.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdSkel/tokens.h>

#include <algorithm>
#include <cmath>
#include <limits>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

struct BlendShapeBudget {
    std::size_t targets = 100'000;
    std::size_t sparseOffsets = 16'000'000;
    std::size_t attributeBytes = 256 * 1024 * 1024;
    std::size_t evaluations = 10'000'000;
};

bool FitsFloat(double value)
{
    return std::abs(value) <= std::numeric_limits<float>::max();
}

bool ReadWeight(const ufbx_blend_channel& channel, double primaryWeight, float& result)
{
    const double weight = channel.weight / primaryWeight;
    if (!FitsFloat(weight)) {
        return false;
    }
    result = static_cast<float>(weight);
    return true;
}

bool GetPointIndices(const ufbx_blend_channel& channel, std::size_t pointCount, BlendShapeBudget& budget,
    VtIntArray& indices, std::string& error)
{
    std::vector<int> points;
    for (const auto& key : channel.keyframes) {
        const auto& shape = *key.shape;
        if (shape.num_offsets > budget.sparseOffsets) {
            error = "blend shape sparse offset budget exceeded";
            return false;
        }
        budget.sparseOffsets -= shape.num_offsets;
        uint32_t previous = 0;
        for (std::size_t i = 0; i < shape.num_offsets; ++i) {
            const auto point = shape.offset_vertices.data[i];
            if (point >= pointCount || (i && point <= previous)) {
                error = "invalid or duplicate blend shape control point index";
                return false;
            }
            points.push_back(static_cast<int>(point));
            previous = point;
        }
    }
    // USD in-betweens share the primary target's pointIndices.
    if (channel.keyframes.count > 1) {
        std::sort(points.begin(), points.end());
    }
    const auto end = std::unique(points.begin(), points.end());
    const auto bytes = (end - points.begin()) * sizeof(int);
    if (bytes > budget.attributeBytes) {
        error = "blend shape attribute budget exceeded";
        return false;
    }
    budget.attributeBytes -= bytes;
    indices.assign(points.begin(), end);
    return true;
}

bool ReadOffsets(const ufbx_blend_shape& shape, const ufbx_vec3_list& source, const VtIntArray& indices,
    BlendShapeBudget& budget, VtVec3fArray& offsets, std::string& error)
{
    const auto bytes = indices.size() * sizeof(GfVec3f);
    if (bytes > budget.attributeBytes) {
        error = "blend shape attribute budget exceeded";
        return false;
    }
    budget.attributeBytes -= bytes;
    offsets.assign(indices.size(), GfVec3f(0.0f));
    std::size_t current = 0;
    for (std::size_t i = 0; i < source.count; ++i) {
        const auto point = static_cast<int>(shape.offset_vertices.data[i]);
        while (indices[current] < point) {
            ++current;
        }
        const auto& offset = source.data[i];
        const double weight = i < shape.offset_weights.count ? shape.offset_weights.data[i] : 1.0;
        const double x = offset.x * weight, y = offset.y * weight, z = offset.z * weight;
        if (!FitsFloat(x) || !FitsFloat(y) || !FitsFloat(z)) {
            error = "blend shape offset outside the finite USD vector3f range";
            return false;
        }
        offsets[current] = GfVec3f(x, y, z);
    }
    return true;
}

bool AuthorTarget(const SdfPrimSpecHandle& prim, const ufbx_blend_keyframe& key, const VtIntArray& indices,
    const std::string& inbetween, float weight, BlendShapeBudget& budget, std::string& error)
{
    const auto& shape = *key.shape;
    VtVec3fArray offsets, normals;
    if (!ReadOffsets(shape, shape.position_offsets, indices, budget, offsets, error)
        || (shape.normal_offsets.count
            && !ReadOffsets(shape, shape.normal_offsets, indices, budget, normals, error))) {
        return false;
    }
    const auto attr = SetAttribute(prim, inbetween.empty() ? UsdSkelTokens->offsets : TfToken(inbetween),
        inbetween.empty() ? SdfValueTypeNames->Vector3fArray : SdfValueTypeNames->Point3fArray,
        VtValue(offsets), SdfVariabilityUniform);
    if (!attr
        || (!normals.empty()
            && !SetAttribute(prim,
                inbetween.empty() ? UsdSkelTokens->normalOffsets : TfToken(inbetween + ":normalOffsets"),
                SdfValueTypeNames->Vector3fArray, VtValue(normals), SdfVariabilityUniform))) {
        error = "could not author blend shape offsets";
        return false;
    }
    if (!inbetween.empty()) {
        attr->SetInfo(UsdSkelTokens->weight, VtValue(weight));
    }
    return true;
}

bool AuthorChannel(const ufbx_blend_channel& channel, const MeshDeformBinding& binding,
    BlendShapeBudget& budget, VtTokenArray& names, SdfPathVector& targets, BlendShapeTrack& track,
    std::string& error)
{
    if (channel.keyframes.count > budget.targets) {
        error = "blend shape target budget exceeded";
        return false;
    }
    budget.targets -= channel.keyframes.count;
    const auto* first = channel.keyframes.begin();
    const auto* last = channel.keyframes.end() - 1;
    const auto* primary = std::abs(first->target_weight) > std::abs(last->target_weight) ? first : last;
    const double scale = primary->target_weight;
    float defaultWeight;
    if (!std::isfinite(scale) || scale == 0.0 || !ReadWeight(channel, scale, defaultWeight)) {
        error = "invalid blend shape channel weight";
        return false;
    }
    // ufbx sorts keys by target weight. UsdSkel skips values within 1e-6 of
    // its implicit neutral and cannot interpolate across intervals that small.
    constexpr float weightTolerance = 1e-6f;
    float previous = 0.0f;
    for (const auto& key : channel.keyframes) {
        const auto weight = static_cast<float>(key.target_weight / scale);
        if (!std::isfinite(weight) || std::abs(weight) <= weightTolerance
            || (&key != first && std::abs(weight - previous) <= weightTolerance)) {
            error = "blend shape target weights are invalid or too close for UsdSkel";
            return false;
        }
        previous = weight;
    }

    VtIntArray indices;
    if (!GetPointIndices(channel, binding.node->mesh->vertices.count, budget, indices, error)) {
        return false;
    }
    const auto& name = channel.name.length ? channel.name : primary->shape->name;
    if (name.length > 1024) {
        error = "blend shape name exceeds 1024 bytes";
        return false;
    }
    const std::string sourceName(name.data, name.length);
    const auto stem = sourceName.empty() ? "BlendShape" : TfMakeValidIdentifier(sourceName);
    const auto targetName = stem + "_" + std::to_string(names.size());
    const auto prim = SdfPrimSpec::New(binding.mesh, targetName, SdfSpecifierDef, "BlendShape");
    if (!prim
        || !SetAttribute(prim, UsdSkelTokens->pointIndices, SdfValueTypeNames->IntArray, VtValue(indices),
            SdfVariabilityUniform)) {
        error = "could not author the blend shape target";
        return false;
    }
    if (!sourceName.empty()) {
        prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
        prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    }
    for (const auto& key : channel.keyframes) {
        const auto inbetween =
            &key == primary ? std::string{} : "inbetweens:target_" + std::to_string(&key - first);
        if (!AuthorTarget(prim, key, indices, inbetween, static_cast<float>(key.target_weight / scale),
                budget, error)) {
            return false;
        }
    }
    names.emplace_back(targetName);
    targets.push_back(prim->GetPath());
    track.channels.push_back({channel.typed_id, scale});
    track.defaults.push_back(defaultWeight);
    return true;
}

SdfPrimSpecHandle BindBlendShapeSkeleton(const MeshDeformBinding& binding)
{
    if (binding.skeleton) {
        return binding.skeleton;
    }
    // UsdSkel resolves blend weights through a Skeleton even with no joints.
    const auto skeleton =
        SdfPrimSpec::New(binding.mesh->GetNameParent(), "Skeleton", SdfSpecifierDef, "Skeleton");
    if (skeleton && ApplySkelBinding(binding.mesh)
        && SetRelationship(binding.mesh, UsdSkelTokens->skelSkeleton, {skeleton->GetPath()})) {
        return skeleton;
    }
    return {};
}

} // namespace

bool AuthorBlendShapes(const SdfPrimSpecHandle& root, const std::vector<MeshDeformBinding>& bindings,
    std::size_t sampleCount, std::vector<BlendShapeTrack>& tracks, std::string& error)
{
    BlendShapeBudget budget;
    for (const auto& binding : bindings) {
        BlendShapeTrack track;
        VtTokenArray names;
        SdfPathVector targets;
        for (const auto* deformer : binding.node->mesh->blend_deformers) {
            for (const auto* channel : deformer->channels) {
                if (channel->keyframes.count
                    && !AuthorChannel(*channel, binding, budget, names, targets, track, error)) {
                    error += " at " + binding.mesh->GetPath().GetString();
                    return false;
                }
            }
        }
        if (targets.empty()) {
            continue;
        }
        if (sampleCount && targets.size() > budget.evaluations / sampleCount) {
            error = "blend shape evaluation budget exceeded at " + binding.mesh->GetPath().GetString();
            return false;
        }
        budget.evaluations -= targets.size() * sampleCount;
        const auto skeleton = BindBlendShapeSkeleton(binding);
        const auto animation = skeleton ? GetOrCreateSkelAnimation(skeleton) : SdfPrimSpecHandle{};
        if (!animation
            || !SetAttribute(binding.mesh, UsdSkelTokens->skelBlendShapes, SdfValueTypeNames->TokenArray,
                VtValue(names), SdfVariabilityUniform)
            || !SetRelationship(binding.mesh, UsdSkelTokens->skelBlendShapeTargets, targets)
            || !SetAttribute(animation, UsdSkelTokens->blendShapes, SdfValueTypeNames->TokenArray,
                VtValue(names), SdfVariabilityUniform)) {
            error = "could not author blend shape bindings at " + binding.mesh->GetPath().GetString();
            return false;
        }
        const auto weights = SetAttribute(animation, UsdSkelTokens->blendShapeWeights,
            SdfValueTypeNames->FloatArray, VtValue(track.defaults));
        if (!weights) {
            error = "could not author blend shape weights at " + binding.mesh->GetPath().GetString();
            return false;
        }
        root->SetTypeName("SkelRoot");
        if (sampleCount) {
            track.weights = weights->GetPath();
            tracks.push_back(std::move(track));
        }
    }
    return true;
}

bool AuthorBlendShapeSample(const SdfLayerRefPtr& layer, const ufbx_scene& evaluated, BlendShapeTrack& track,
    const std::vector<double>& timeCodes, std::size_t index, std::size_t& budget, std::string& error)
{
    VtFloatArray weights(track.channels.size());
    for (std::size_t i = 0; i < weights.size(); ++i) {
        const auto& channel = track.channels[i];
        if (!ReadWeight(*evaluated.blend_channels.data[channel.id], channel.primaryWeight, weights[i])) {
            error = "invalid blend shape weight at " + track.weights.GetString() + " at time code "
                + std::to_string(timeCodes[index]);
            return false;
        }
    }
    if (!track.hasSamples) {
        if (weights == track.defaults) {
            return true;
        }
        if (weights.size() > budget / timeCodes.size()) {
            error = "blend shape weight sample budget exceeded at " + track.weights.GetString();
            return false;
        }
        budget -= weights.size() * timeCodes.size();
        const VtValue initial(track.defaults);
        for (std::size_t i = 0; i < index; ++i) {
            layer->SetTimeSample(track.weights, timeCodes[i], initial);
        }
        track.hasSamples = true;
    }
    layer->SetTimeSample(track.weights, timeCodes[index], VtValue(weights));
    return true;
}

} // namespace fbx
