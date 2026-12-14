// SPDX-License-Identifier: Apache-2.0
#include "AuthorAnimation.h"

#include "fbxCore/Animation.h"
#include "AuthorBlendShapes.h"
#include "AuthorSkin.h"
#include "SceneTransform.h"

#include <pxr/usd/sdf/changeBlock.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

bool AuthorTransformSample(const SdfLayerRefPtr& layer, TransformSamples& samples, const ufbx_matrix& matrix,
    const std::vector<double>& timeCodes, std::size_t index, std::size_t& budget, std::string& error)
{
    const auto value = ToUsdMatrix(matrix);
    if (!samples.hasSamples) {
        if (value == samples.defaultValue) {
            return true;
        }
        // A varying track needs its earlier samples too, even if they match the default.
        if (timeCodes.size() > budget) {
            error = "animation transform sample budget exceeded at " + samples.path.GetString();
            return false;
        }
        budget -= timeCodes.size();
        const VtValue initial(samples.defaultValue);
        for (std::size_t i = 0; i < index; ++i) {
            layer->SetTimeSample(samples.path, timeCodes[i], initial);
        }
        samples.hasSamples = true;
    }
    layer->SetTimeSample(samples.path, timeCodes[index], VtValue(value));
    return true;
}

} // namespace

bool AuthorAnimation(const SdfLayerRefPtr& layer, const ufbx_scene& scene, const Animation& animation,
    const std::vector<double>& seconds, NodeTracks& tracks, std::vector<SkeletonTrack>& skeletons,
    std::vector<BlendShapeTrack>& blendShapes, std::string& error)
{
    std::vector<double> timeCodes;
    timeCodes.reserve(seconds.size());
    for (const auto time : seconds) {
        const double code = time * animation.framesPerSecond;
        if (!timeCodes.empty() && code <= timeCodes.back()) {
            error = "animation sample times exceed USD time-code precision";
            return false;
        }
        timeCodes.push_back(code);
    }

    const SdfChangeBlock changeBlock;
    std::size_t budget = 1'000'000;
    for (std::size_t i = 0; i < seconds.size(); ++i) {
        const auto evaluated = EvaluateAnimation(scene, animation, seconds[i], error);
        if (!evaluated) {
            return false;
        }
        for (auto& skeleton : skeletons) {
            if (!AuthorSkeletonSample(*evaluated, skeleton, timeCodes, i, budget, error)) {
                return false;
            }
        }
        for (auto& blendShape : blendShapes) {
            if (!AuthorBlendShapeSample(layer, *evaluated, blendShape, timeCodes, i, budget, error)) {
                return false;
            }
        }
        for (auto& track : tracks.optics) {
            const auto transform = track.getTransform(*evaluated->nodes.data[track.nodeId]);
            if (!IsFinite(transform)) {
                error = "non-finite FBX optical transform at " + track.samples.path.GetString();
                return false;
            }
            if (!AuthorTransformSample(layer, track.samples, transform, timeCodes, i, budget, error)) {
                return false;
            }
        }
        for (const auto* node : evaluated->nodes) {
            auto& paths = tracks.samples[node->typed_id];
            if (paths.local.path.IsEmpty()) {
                continue;
            }
            ufbx_matrix local;
            if (!GetLocalTransform(*node, local)) {
                error = "could not represent the evaluated FBX transform at "
                    + paths.local.path.GetPrimPath().GetString() + " at time code "
                    + std::to_string(timeCodes[i]);
                return false;
            }
            if (!AuthorTransformSample(layer, paths.local, local, timeCodes, i, budget, error)) {
                return false;
            }
            if (!paths.geometry.path.IsEmpty()) {
                if (!IsFinite(node->geometry_to_node)) {
                    error = "non-finite FBX geometry transform at "
                        + paths.geometry.path.GetPrimPath().GetString() + " at time code "
                        + std::to_string(timeCodes[i]);
                    return false;
                }
                if (!AuthorTransformSample(
                        layer, paths.geometry, node->geometry_to_node, timeCodes, i, budget, error)) {
                    return false;
                }
            }
        }
    }
    return true;
}

} // namespace fbx
