// SPDX-License-Identifier: Apache-2.0
#include "AuthorScene.h"

#include "Animation.h"
#include "AuthorBlendShapes.h"
#include "AuthorMaterials.h"
#include "AuthorOptics.h"
#include "AuthorSkin.h"
#include "LayerAttribute.h"
#include "SceneTransform.h"
#include "ufbx.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/changeBlock.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/reference.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

bool IsFinite(const ufbx_matrix& matrix)
{
    return std::all_of(
        std::begin(matrix.v), std::end(matrix.v), [](double value) { return std::isfinite(value); });
}

bool MatricesMatch(const ufbx_matrix& lhs, const ufbx_matrix& rhs)
{
    if (!IsFinite(lhs) || !IsFinite(rhs)) {
        return false;
    }
    for (std::size_t i = 0; i < std::size(lhs.v); ++i) {
        const double scale = std::max({1.0, std::abs(lhs.v[i]), std::abs(rhs.v[i])});
        if (std::abs(lhs.v[i] - rhs.v[i]) > 1e-10 * scale) {
            return false;
        }
    }
    return true;
}

bool GetLocalTransform(const ufbx_node& node, ufbx_matrix& local)
{
    local = node.node_to_parent;
    if (!IsFinite(local) || !IsFinite(node.node_to_world)) {
        return false;
    }
    if (node.is_root || node.inherit_mode == UFBX_INHERIT_MODE_NORMAL) {
        return true;
    }

    const auto& parentWorld = node.parent->node_to_world;
    if (MatricesMatch(ufbx_matrix_mul(&parentWorld, &local), node.node_to_world)) {
        return true;
    }

    // A normal USD child cannot reproduce a compensating transform below a
    // singular parent. Resetting the xform stack would break composition.
    const double determinant = ufbx_matrix_determinant(&parentWorld);
    if (!std::isfinite(determinant) || determinant == 0.0) {
        return false;
    }
    const auto inverse = ufbx_matrix_invert(&parentWorld);
    local = ufbx_matrix_mul(&inverse, &node.node_to_world);
    return MatricesMatch(ufbx_matrix_mul(&parentWorld, &local), node.node_to_world);
}

GfMatrix4d ToUsdMatrix(const ufbx_matrix& matrix)
{
    // ufbx uses column vectors, while Gf uses row vectors.
    return GfMatrix4d(matrix.m00, matrix.m10, matrix.m20, 0.0, matrix.m01, matrix.m11, matrix.m21, 0.0,
        matrix.m02, matrix.m12, matrix.m22, 0.0, matrix.m03, matrix.m13, matrix.m23, 1.0);
}

namespace {

const TfToken RootName("Root");
const TfToken TransformName("xformOp:transform");

struct MeshBudget {
    std::size_t points = 3'000'000;
    std::size_t corners = 12'000'000;
    std::size_t attributeBytes = 256 * 1024 * 1024;
    std::size_t uvSets = 100'000;
};

struct TransformSamples {
    SdfPath path;
    GfMatrix4d defaultValue;
    bool hasSamples = false;
};

struct NodeSamples {
    TransformSamples local;
    TransformSamples geometry;
};

struct OpticsTrack {
    std::size_t nodeId;
    ufbx_matrix (*getTransform)(const ufbx_node&);
    TransformSamples samples;
};

struct MeshInstances {
    std::uint32_t uniformSlot;
    std::vector<SdfPrimSpecHandle> geometries;
    std::shared_ptr<std::vector<std::string>> uvNames;
};

struct SceneBindings {
    const ImportOptions& options;
    std::vector<MeshMaterialBinding> materials;
    std::vector<MeshDeformBinding> deformations;
    std::vector<SdfPath> nodePaths;
    std::vector<OpticsTrack> optics;
    std::map<std::uint32_t, MeshInstances> instances;
};

void FindInstances(const ufbx_scene& scene, std::map<std::uint32_t, MeshInstances>& instances)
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

std::string MakeUniqueName(const std::string& stem, std::unordered_set<std::string>& usedNames,
    std::unordered_map<std::string, unsigned>& suffixes)
{
    auto name = stem;
    if (!usedNames.insert(name).second) {
        auto& suffix = suffixes[stem];
        do {
            name = stem + "_" + std::to_string(++suffix);
        } while (!usedNames.insert(name).second);
    }
    return name;
}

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

template <typename Vec> bool FitsFloat(const Vec& vector)
{
    return std::all_of(std::begin(vector.v), std::end(vector.v),
        [](double value) { return std::abs(value) <= std::numeric_limits<float>::max(); });
}

bool AuthorNormals(
    const SdfPrimSpecHandle& prim, const ufbx_mesh& mesh, MeshBudget& budget, std::string& error)
{
    const auto& source = mesh.vertex_normal;
    if (!source.exists) {
        return true;
    }
    const auto& path = prim->GetPath();
    if (source.indices.count != mesh.vertex_indices.count) {
        error = "invalid normal index count at " + path.GetString();
        return false;
    }
    const auto bytes = source.indices.count * sizeof(GfVec3f);
    if (bytes > budget.attributeBytes) {
        error = "mesh attribute authoring budget exceeded for normals at " + path.GetString();
        return false;
    }
    budget.attributeBytes -= bytes;
    VtVec3fArray normals;
    normals.reserve(source.indices.count);
    for (const auto index : source.indices) {
        if (index >= source.values.count) {
            error = "invalid normal index at " + path.GetString();
            return false;
        }
        const auto& normal = source.values.data[index];
        if (!FitsFloat(normal)) {
            error = "normal outside the finite USD normal3f range at " + path.GetString();
            return false;
        }
        normals.emplace_back(normal.x, normal.y, normal.z);
    }
    const auto attr =
        SetAttribute(prim, UsdGeomTokens->normals, SdfValueTypeNames->Normal3fArray, VtValue(normals));
    if (!attr) {
        error = "could not author normals at " + path.GetString();
        return false;
    }
    attr->GetLayer()->SetField(attr->GetPath(), UsdGeomTokens->interpolation, UsdGeomTokens->faceVarying);
    return true;
}

bool AuthorUVSet(const SdfPrimSpecHandle& prim, const std::string& name, const std::string& sourceName,
    const ufbx_vertex_vec2& source, std::size_t cornerCount, MeshBudget& budget, std::string& error)
{
    const std::string propertyName = "primvars:" + name;
    const auto path = prim->GetPath().AppendProperty(TfToken(propertyName));
    if (source.indices.count != cornerCount) {
        error = "invalid UV index count at " + path.GetString();
        return false;
    }
    const bool hasUnmappedCorners =
        std::find(source.indices.begin(), source.indices.end(), UFBX_NO_INDEX) != source.indices.end();
    const auto valueCount = source.values.count + hasUnmappedCorners;
    const auto indexBytes = cornerCount * sizeof(int);
    if (indexBytes > budget.attributeBytes
        || valueCount > (budget.attributeBytes - indexBytes) / sizeof(GfVec2f)) {
        error = "mesh attribute authoring budget exceeded at " + path.GetString();
        return false;
    }
    budget.attributeBytes -= indexBytes + valueCount * sizeof(GfVec2f);

    VtVec2fArray values;
    values.reserve(valueCount);
    for (const auto& value : source.values) {
        if (!FitsFloat(value)) {
            error = "UV outside the finite USD texCoord2f range at " + path.GetString();
            return false;
        }
        values.emplace_back(value.x, value.y);
    }
    const auto unauthoredIndex = static_cast<int>(values.size());
    if (hasUnmappedCorners) {
        values.emplace_back(0.0f, 0.0f);
    }
    VtIntArray indices;
    indices.reserve(cornerCount);
    for (const auto index : source.indices) {
        if (index == UFBX_NO_INDEX) {
            indices.push_back(unauthoredIndex);
        } else if (index < source.values.count) {
            indices.push_back(static_cast<int>(index));
        } else {
            error = "invalid UV index at " + path.GetString();
            return false;
        }
    }

    const auto attr =
        SetAttribute(prim, path.GetNameToken(), SdfValueTypeNames->TexCoord2fArray, VtValue(values));
    if (!attr
        || !SetAttribute(
            prim, TfToken(propertyName + ":indices"), SdfValueTypeNames->IntArray, VtValue(indices))) {
        error = "could not author UV set at " + path.GetString();
        return false;
    }
    attr->GetLayer()->SetField(path, UsdGeomTokens->interpolation, UsdGeomTokens->faceVarying);
    if (hasUnmappedCorners) {
        attr->GetLayer()->SetField(path, UsdGeomTokens->unauthoredValuesIndex, unauthoredIndex);
    }
    attr->SetCustomData("fbxSourceName", VtValue(sourceName));
    return true;
}

bool AuthorUVSets(const SdfPrimSpecHandle& prim, const ufbx_mesh& mesh, MeshBudget& budget,
    std::vector<std::string>* uvNames, std::string& error)
{
    if (mesh.uv_sets.count > budget.uvSets) {
        error = "UV set authoring budget exceeded at " + prim->GetPath().GetString();
        return false;
    }
    budget.uvSets -= mesh.uv_sets.count;
    std::unordered_set<std::string> usedNames;
    std::unordered_map<std::string, unsigned> suffixes;
    bool first = true;
    for (const auto& set : mesh.uv_sets) {
        if (set.name.length > 1024) {
            error = "UV set name exceeds 1024 bytes at " + prim->GetPath().GetString();
            return false;
        }
        const std::string sourceName(set.name.data, set.name.length);
        const std::string stem =
            first ? "st" : (sourceName.empty() ? "uv" : TfMakeValidIdentifier(sourceName));
        const auto name = MakeUniqueName(stem, usedNames, suffixes);
        if (!AuthorUVSet(prim, name, sourceName, set.vertex_uv, mesh.vertex_indices.count, budget, error)) {
            return false;
        }
        if (uvNames) {
            uvNames->push_back(name);
        }
        first = false;
    }
    return true;
}

bool AuthorMeshData(const SdfPrimSpecHandle& prim, const ufbx_mesh& mesh, MeshBudget& budget,
    std::vector<std::string>* uvNames, std::string& error)
{
    const auto& path = prim->GetPath();
    if (mesh.vertices.count > budget.points || mesh.vertex_indices.count > budget.corners) {
        error = "mesh authoring budget exceeded at " + path.GetString();
        return false;
    }
    if (mesh.faces.count > mesh.vertex_indices.count / 3) {
        error = "invalid polygon counts at " + path.GetString();
        return false;
    }
    budget.points -= mesh.vertices.count;
    budget.corners -= mesh.vertex_indices.count;

    VtVec3fArray points;
    points.reserve(mesh.vertices.count);
    for (const auto& position : mesh.vertices) {
        if (!FitsFloat(position)) {
            error = "mesh contains a position outside the finite USD point3f range at " + path.GetString();
            return false;
        }
        points.emplace_back(position.x, position.y, position.z);
    }

    VtIntArray faceSizes;
    VtIntArray indices;
    faceSizes.reserve(mesh.faces.count);
    indices.reserve(mesh.vertex_indices.count);
    for (const auto& face : mesh.faces) {
        if (face.num_indices < 3 || face.index_begin != indices.size()
            || face.index_begin > mesh.vertex_indices.count
            || face.num_indices > mesh.vertex_indices.count - face.index_begin) {
            error = "invalid polygon at " + path.GetString();
            return false;
        }
        faceSizes.push_back(static_cast<int>(face.num_indices));
        for (std::size_t corner = 0; corner < face.num_indices; ++corner) {
            const auto index = mesh.vertex_indices.data[face.index_begin + corner];
            if (index >= points.size()) {
                error = "invalid polygon point index at " + path.GetString();
                return false;
            }
            indices.push_back(static_cast<int>(index));
        }
    }
    if (indices.size() != mesh.vertex_indices.count) {
        error = "polygon counts do not cover the mesh corners at " + path.GetString();
        return false;
    }

    if (!SetAttribute(prim, UsdGeomTokens->subdivisionScheme, SdfValueTypeNames->Token,
            VtValue(UsdGeomTokens->none), SdfVariabilityUniform)
        || !SetAttribute(prim, UsdGeomTokens->points, SdfValueTypeNames->Point3fArray, VtValue(points))
        || !SetAttribute(
            prim, UsdGeomTokens->faceVertexCounts, SdfValueTypeNames->IntArray, VtValue(faceSizes))
        || !SetAttribute(
            prim, UsdGeomTokens->faceVertexIndices, SdfValueTypeNames->IntArray, VtValue(indices))) {
        error = "could not author mesh at " + path.GetString();
        return false;
    }
    return AuthorNormals(prim, mesh, budget, error) && AuthorUVSets(prim, mesh, budget, uvNames, error);
}

bool AuthorMesh(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    SceneBindings& bindings, TransformSamples* samples, std::string& error)
{
    const auto& mesh = *node.mesh;
    const auto geometry = SdfPrimSpec::New(prim, "Geometry", SdfSpecifierDef, "Xform");
    if (!SetTransform(geometry, node.geometry_to_node, samples)) {
        error = "could not author the geometry transform at " + prim->GetPath().GetString();
        return false;
    }
    if (const auto it = bindings.instances.find(mesh.typed_id); it != bindings.instances.end()) {
        auto& instances = it->second;
        instances.geometries.push_back(geometry);
        if (node.materials.count) {
            if (!instances.uvNames) {
                instances.uvNames = std::make_shared<std::vector<std::string>>();
            }
            bindings.materials.push_back({geometry, &node, instances.uvNames, instances.uniformSlot});
        }
        return true;
    }

    const auto usdMesh = SdfPrimSpec::New(geometry, "Mesh", SdfSpecifierDef, "Mesh");
    if (!usdMesh) {
        error = "could not author mesh at " + geometry->GetPath().GetString();
        return false;
    }
    std::shared_ptr<std::vector<std::string>> uvNames;
    if (node.materials.count) {
        uvNames = std::make_shared<std::vector<std::string>>();
        bindings.materials.push_back({usdMesh, &node, uvNames, {}});
    }
    if ((!bindings.nodePaths.empty() && mesh.skin_deformers.count)
        || (bindings.options.blendShapes && mesh.blend_deformers.count)) {
        bindings.deformations.push_back({usdMesh, &node, {}});
    }
    return AuthorMeshData(usdMesh, mesh, budget, uvNames.get(), error);
}

bool AuthorInstances(const SdfPrimSpecHandle& root, const ufbx_scene& scene,
    const std::map<std::uint32_t, MeshInstances>& instances, MeshBudget& budget, std::string& error)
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

bool AuthorNode(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    SceneBindings& bindings, std::vector<NodeSamples>& samples, std::string& error)
{
    const auto& path = prim->GetPath();
    if (!bindings.nodePaths.empty()) {
        bindings.nodePaths[node.typed_id] = path;
    }
    auto* nodeSamples = samples.empty() ? nullptr : &samples[node.typed_id];
    ufbx_matrix local;
    if (!GetLocalTransform(node, local)
        || !SetTransform(prim, local, nodeSamples ? &nodeSamples->local : nullptr)) {
        error = "could not represent the evaluated FBX transform at " + path.GetString();
        return false;
    }
    const std::string sourceName(node.name.data, node.name.length);
    prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
    prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    if (node.mesh
        && !AuthorMesh(prim, node, budget, bindings, nodeSamples ? &nodeSamples->geometry : nullptr, error)) {
        return false;
    }

    if (bindings.options.cameras && node.camera) {
        const auto camera = AuthorCamera(prim, node, error);
        if (!camera) {
            return false;
        }
        auto* track = nodeSamples
            ? &bindings.optics.emplace_back(OpticsTrack{node.typed_id, GetCameraTransform, {}}).samples
            : nullptr;
        if (!SetTransform(camera, GetCameraTransform(node), track)) {
            error = "could not author the camera transform at " + path.GetString();
            return false;
        }
    }
    if (bindings.options.lights && node.light && node.light->type != UFBX_LIGHT_VOLUME) {
        const auto light = AuthorLight(prim, node, error);
        if (!light) {
            return false;
        }
        auto* track = nodeSamples
            ? &bindings.optics.emplace_back(OpticsTrack{node.typed_id, GetLightTransform, {}}).samples
            : nullptr;
        if (!SetTransform(light, GetLightTransform(node), track)) {
            error = "could not author the light transform at " + path.GetString();
            return false;
        }
    }
    return true;
}

bool AuthorChildren(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    SceneBindings& bindings, std::vector<NodeSamples>& samples, std::string& error)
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
        const std::string rawName(child->name.data, child->name.length);
        const std::string stem = rawName.empty() ? "Node" : TfMakeValidIdentifier(rawName);
        const auto name = MakeUniqueName(stem, usedNames, suffixes);
        const auto childPrim = SdfPrimSpec::New(prim, name, SdfSpecifierDef, "Xform");
        if (!childPrim) {
            error = "could not author node " + name + " below " + path.GetString();
            return false;
        }
        if (!AuthorNode(childPrim, *child, budget, bindings, samples, error)
            || !AuthorChildren(childPrim, *child, budget, bindings, samples, error)) {
            return false;
        }
    }
    return true;
}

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

bool AuthorAnimation(const SdfLayerRefPtr& layer, const ufbx_scene& scene, const Animation& animation,
    const std::vector<double>& seconds, std::vector<NodeSamples>& samples, std::vector<OpticsTrack>& optics,
    std::vector<SkeletonTrack>& skeletons, std::vector<BlendShapeTrack>& blendShapes, std::string& error)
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
        for (auto& track : optics) {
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
            auto& paths = samples[node->typed_id];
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

void WarnAboutOmissions(const ufbx_scene& scene, const ImportOptions& options, const std::string& source)
{
    std::vector<std::string> omitted;
    if (scene.cache_deformers.count) {
        omitted.emplace_back("geometry caches");
    }
    if (options.lights && std::any_of(scene.lights.begin(), scene.lights.end(), [](const ufbx_light* light) {
            return light->type == UFBX_LIGHT_VOLUME;
        })) {
        omitted.emplace_back("volume lights");
    }
    if (options.cameras && (scene.camera_switchers.count || scene.stereo_cameras.count)) {
        omitted.emplace_back("camera switchers or stereo rig relationships");
    }
    if (std::any_of(scene.meshes.begin(), scene.meshes.end(),
            [](const ufbx_mesh* mesh) { return mesh->color_sets.count != 0; })) {
        omitted.emplace_back("vertex colors");
    }
    if (!omitted.empty()) {
        TF_WARN("FBX '%s' imported without %s", source.c_str(), TfStringJoin(omitted, ", ").c_str());
    }
}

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
        SceneBindings bindings{options};
        if (options.instancing) {
            FindInstances(scene, bindings.instances);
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
        std::vector<NodeSamples> samples(seconds.empty() ? 0 : scene.nodes.count);
        const auto root = SdfPrimSpec::New(layer, RootName.GetString(), SdfSpecifierDef, "Xform");
        if (!root) {
            error = "could not author /Root";
            return {};
        }
        const auto& sourceRoot = *scene.root_node;
        auto* rootSamples = samples.empty() ? nullptr : &samples[sourceRoot.typed_id].local;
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
        if (!AuthorChildren(scenePrim, sourceRoot, budget, bindings, samples, error)
            || !AuthorInstances(root, scene, bindings.instances, budget, error)
            || !AuthorMaterials(root, bindings.materials, source, error)
            || (!bindings.nodePaths.empty()
                && !AuthorSkins(root, scenePrim->GetPath(), scene, bindings.deformations, bindings.nodePaths,
                    source, seconds.size(), skeletons, error))
            || (options.blendShapes
                && !AuthorBlendShapes(root, bindings.deformations, seconds.size(), blendShapes, error))
            || (animation.stack
                && !AuthorAnimation(layer, scene, animation, seconds, samples, bindings.optics, skeletons,
                    blendShapes, error))) {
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
