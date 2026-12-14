// SPDX-License-Identifier: Apache-2.0
#include "AuthorNode.h"

#include "AuthorAnimation.h"
#include "AuthorMesh.h"
#include "AuthorOptics.h"
#include "fbxUsdAuthoring/AuthorScene.h"
#include "LayerAttribute.h"
#include "PrimNaming.h"
#include "SceneBindings.h"
#include "SceneTransform.h"
#include "fbxCore/StringView.h"

#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdGeom/tokens.h>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

const TfToken TransformName("xformOp:transform");

bool AuthorNode(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    const ImportOptions& options, SceneBindings& bindings, MeshInstanceGroups& instances, NodeTracks& tracks,
    std::string& error)
{
    const auto& path = prim->GetPath();
    if (!bindings.nodePaths.empty()) {
        bindings.nodePaths[node.typed_id] = path;
    }
    auto* nodeSamples = tracks.samples.empty() ? nullptr : &tracks.samples[node.typed_id];
    ufbx_matrix local;
    if (!GetLocalTransform(node, local)
        || !SetTransform(prim, local, nodeSamples ? &nodeSamples->local : nullptr)) {
        error = "could not represent the evaluated FBX transform at " + path.GetString();
        return false;
    }
    const std::string sourceName(ToStringView(node.name));
    prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
    prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    if (node.mesh) {
        const auto geometry = SdfPrimSpec::New(prim, "Geometry", SdfSpecifierDef, "Xform");
        if (!SetTransform(geometry, node.geometry_to_node, nodeSamples ? &nodeSamples->geometry : nullptr)) {
            error = "could not author the geometry transform at " + path.GetString();
            return false;
        }
        if (!AuthorMesh(geometry, node, budget, bindings, instances, options.blendShapes, error)) {
            return false;
        }
    }

    if (options.cameras && node.camera) {
        const auto camera = AuthorCamera(prim, node, error);
        if (!camera) {
            return false;
        }
        auto* track = nodeSamples
            ? &tracks.optics.emplace_back(OpticsTrack{node.typed_id, GetCameraTransform, {}}).samples
            : nullptr;
        if (!SetTransform(camera, GetCameraTransform(node), track)) {
            error = "could not author the camera transform at " + path.GetString();
            return false;
        }
    }
    if (options.lights && node.light && node.light->type != UFBX_LIGHT_VOLUME) {
        const auto light = AuthorLight(prim, node, error);
        if (!light) {
            return false;
        }
        auto* track = nodeSamples
            ? &tracks.optics.emplace_back(OpticsTrack{node.typed_id, GetLightTransform, {}}).samples
            : nullptr;
        if (!SetTransform(light, GetLightTransform(node), track)) {
            error = "could not author the light transform at " + path.GetString();
            return false;
        }
    }
    return true;
}

} // namespace

bool SetTransform(const SdfPrimSpecHandle& prim, const ufbx_matrix& matrix, TransformSamples* samples)
{
    if (!prim || !IsFinite(matrix)) {
        return false;
    }
    const auto usdMatrix = ToUsdMatrix(matrix);
    const auto transform = SetAttribute(prim, TransformName, SdfValueTypeNames->Matrix4d, VtValue(usdMatrix));
    if (transform && samples) {
        samples->path = transform->GetPath();
        samples->defaultValue = usdMatrix;
    }
    return transform
        && SetAttribute(prim, UsdGeomTokens->xformOpOrder, SdfValueTypeNames->TokenArray,
            VtValue(VtTokenArray({TransformName})), SdfVariabilityUniform);
}

bool AuthorChildren(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    const ImportOptions& options, SceneBindings& bindings, MeshInstanceGroups& instances, NodeTracks& tracks,
    std::string& error)
{
    const auto& path = prim->GetPath();
    std::unordered_set<std::string> usedNames;
    std::unordered_map<std::string, unsigned> suffixes;
    if (node.mesh) {
        usedNames.insert("Geometry");
    }
    // Reserve supported attachments even when disabled so model paths stay stable.
    if (node.camera) {
        usedNames.insert("Camera");
    }
    if (node.light && node.light->type != UFBX_LIGHT_VOLUME) {
        usedNames.insert("Light");
    }
    for (const auto* child : node.children) {
        if (child->name.length > 1024) {
            error = "node name exceeds 1024 bytes below " + path.GetString();
            return false;
        }
        const std::string rawName(ToStringView(child->name));
        const std::string stem = rawName.empty() ? "Node" : TfMakeValidIdentifier(rawName);
        const auto name = MakeUniqueName(stem, usedNames, suffixes);
        const auto childPrim = SdfPrimSpec::New(prim, name, SdfSpecifierDef, "Xform");
        if (!childPrim) {
            error = "could not author node " + name + " below " + path.GetString();
            return false;
        }
        if (!AuthorNode(childPrim, *child, budget, options, bindings, instances, tracks, error)
            || !AuthorChildren(childPrim, *child, budget, options, bindings, instances, tracks, error)) {
            return false;
        }
    }
    return true;
}

} // namespace fbx
