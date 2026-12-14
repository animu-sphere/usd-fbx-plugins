// SPDX-License-Identifier: Apache-2.0
#include "fbxUsdAuthoring/AuthorScene.h"

#include "AuthorAnimation.h"
#include "AuthorBlendShapes.h"
#include "AuthorInstances.h"
#include "AuthorMesh.h"
#include "AuthorNode.h"
#include "AuthorSkin.h"
#include "SceneBindings.h"
#include "SceneDiagnostics.h"
#include "SceneTransform.h"

#include "fbxCore/StringView.h"

#include <pxr/base/tf/errorMark.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/dictionary.h>
#include <pxr/usd/usdGeom/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

const TfToken RootName("Root");

} // namespace

SdfLayerRefPtr AuthorScene(const ufbx_scene& scene, const ImportOptions& options, const std::string& source,
    bool metadataOnly, std::string& error)
{
    const TfErrorMark mark;
    Animation animation;
    if (!SelectAnimation(scene, options.animation, animation, error)) {
        return {};
    }
    // OpenUSD can invoke Read inside an SdfChangeBlock during Reload.
    // Sdf specs can be authored without a stage consuming change notices.
    const auto layer = SdfLayer::CreateAnonymous("fbx-import.usda");
    if (!layer) {
        error = "could not create the temporary USD layer";
        return {};
    }
    const auto rootPath = SdfPath::AbsoluteRootPath();
    layer->SetField(rootPath, UsdGeomTokens->upAxis, UsdGeomTokens->y);
    layer->SetField(rootPath, UsdGeomTokens->metersPerUnit, 1.0);
    layer->SetDefaultPrim(RootName);
    if (animation.stack) {
        VtStringArray names(scene.anim_stacks.count);
        for (const auto* stack : scene.anim_stacks) {
            names[stack->typed_id] = ToStringView(stack->name);
        }
        VtDictionary data;
        data["fbxAnimationStacks"] = VtValue(names);
        data["fbxAnimationStackIndex"] = VtValue(animation.stack->typed_id);
        layer->SetCustomLayerData(data);
        layer->SetFramesPerSecond(animation.framesPerSecond);
        layer->SetTimeCodesPerSecond(animation.framesPerSecond);
        layer->SetStartTimeCode(animation.start * animation.framesPerSecond);
        layer->SetEndTimeCode(animation.stop * animation.framesPerSecond);
    }
    if (!metadataOnly) {
        if (scene.nodes.count > 100'000) {
            error = "scene exceeds the 100,000 node authoring budget";
            return {};
        }
        MeshBudget budget;
        SceneBindings bindings;
        MeshInstanceGroups instances;
        if (options.instancing) {
            FindInstances(scene, instances);
        }
        if (options.skinning && scene.skin_deformers.count) {
            bindings.nodePaths.resize(scene.nodes.count);
        }
        std::vector<SkeletonTrack> skeletons;
        std::vector<BlendShapeTrack> blendShapes;
        std::vector<double> seconds;
        if (animation.stack && !GetSampleTimes(scene, animation, seconds, error)) {
            return {};
        }
        NodeTracks tracks;
        tracks.samples.resize(seconds.empty() ? 0 : scene.nodes.count);
        const auto root = SdfPrimSpec::New(layer, RootName.GetString(), SdfSpecifierDef, "Xform");
        if (!root) {
            error = "could not author /Root";
            return {};
        }
        const auto& sourceRoot = *scene.root_node;
        auto* rootSamples = tracks.samples.empty() ? nullptr : &tracks.samples[sourceRoot.typed_id].local;
        ufbx_matrix rootTransform;
        if (!GetLocalTransform(sourceRoot, rootTransform)
            || !SetTransform(root, rootTransform, rootSamples)) {
            error = "could not represent the evaluated FBX transform at /Root";
            return {};
        }
        const auto scenePrim = SdfPrimSpec::New(root, "Scene", SdfSpecifierDef, "Xform");
        if (!scenePrim) {
            error = "could not author /Root/Scene";
            return {};
        }
        if (!AuthorChildren(scenePrim, sourceRoot, budget, options, bindings, instances, tracks, error)
            || !AuthorInstances(root, scene, instances, budget, error)
            || !AuthorMaterials(root, bindings.materials, options.materialMode, source, error)
            || (!bindings.nodePaths.empty()
                && !AuthorSkins(root, scenePrim->GetPath(), scene, bindings.deformations, bindings.nodePaths,
                    source, seconds.size(), skeletons, error))
            || (options.blendShapes
                && !AuthorBlendShapes(root, bindings.deformations, seconds.size(), blendShapes, error))
            || (animation.stack
                && !AuthorAnimation(
                    layer, scene, animation, seconds, tracks, skeletons, blendShapes, error))) {
            return {};
        }
    }
    if (!mark.IsClean()) {
        error = "OpenUSD reported an error while authoring the scene";
        return {};
    }
    if (!metadataOnly) {
        WarnAboutOmissions(scene, options, source);
    }
    return layer;
}

} // namespace fbx
