// SPDX-License-Identifier: Apache-2.0
#include "AuthorSkin.h"

#include "LayerAttribute.h"
#include "SceneTransform.h"

#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdSkel/tokens.h>
#include <pxr/usd/usdSkel/utils.h>

#include <algorithm>
#include <cmath>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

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
        const auto anim = GetOrCreateSkelAnimation(track.skeleton);
        if (!anim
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
