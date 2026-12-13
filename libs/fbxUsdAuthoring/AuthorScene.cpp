// SPDX-License-Identifier: Apache-2.0
#include "AuthorScene.h"

#include "AuthorMaterials.h"
#include "LayerAttribute.h"
#include "ufbx.h"

#include <pxr/base/gf/matrix4d.h>
#include <pxr/base/gf/vec2f.h>
#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/attributeSpec.h>
#include <pxr/usd/sdf/primSpec.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {
namespace {

const TfToken RootName("Root");
const TfToken TransformName("xformOp:transform");

struct MeshBudget {
    std::size_t points = 2'000'000;
    std::size_t corners = 8'000'000;
    std::size_t attributeBytes = 256 * 1024 * 1024;
    std::size_t uvSets = 100'000;
};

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

bool SetTransform(const SdfPrimSpecHandle& prim, const ufbx_matrix& matrix)
{
    if (!prim || !IsFinite(matrix)) {
        return false;
    }
    // ufbx uses column vectors, while Gf uses row vectors.
    const GfMatrix4d usdMatrix(matrix.m00, matrix.m10, matrix.m20, 0.0, matrix.m01, matrix.m11, matrix.m21,
        0.0, matrix.m02, matrix.m12, matrix.m22, 0.0, matrix.m03, matrix.m13, matrix.m23, 1.0);
    return SetAttribute(prim, TransformName, SdfValueTypeNames->Matrix4d, VtValue(usdMatrix))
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
    const auto indexBytes = cornerCount * sizeof(int);
    if (indexBytes > budget.attributeBytes
        || source.values.count > (budget.attributeBytes - indexBytes) / sizeof(GfVec2f)) {
        error = "mesh attribute authoring budget exceeded at " + path.GetString();
        return false;
    }
    budget.attributeBytes -= indexBytes + source.values.count * sizeof(GfVec2f);

    VtVec2fArray values;
    values.reserve(source.values.count);
    for (const auto& value : source.values) {
        if (!FitsFloat(value)) {
            error = "UV outside the finite USD texCoord2f range at " + path.GetString();
            return false;
        }
        values.emplace_back(value.x, value.y);
    }
    VtIntArray indices;
    indices.reserve(cornerCount);
    for (const auto index : source.indices) {
        if (index >= values.size()) {
            error = "invalid UV index at " + path.GetString();
            return false;
        }
        indices.push_back(static_cast<int>(index));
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

bool AuthorMesh(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    std::vector<MeshMaterialBinding>& bindings, std::string& error)
{
    const auto& path = prim->GetPath();
    const auto& mesh = *node.mesh;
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

    const auto geometry = SdfPrimSpec::New(prim, "Geometry", SdfSpecifierDef, "Xform");
    const SdfPrimSpecHandle usdMesh =
        geometry ? SdfPrimSpec::New(geometry, "Mesh", SdfSpecifierDef, "Mesh") : SdfPrimSpecHandle{};
    if (!usdMesh || !SetTransform(geometry, node.geometry_to_node)
        || !SetAttribute(usdMesh, UsdGeomTokens->subdivisionScheme, SdfValueTypeNames->Token,
            VtValue(UsdGeomTokens->none), SdfVariabilityUniform)
        || !SetAttribute(usdMesh, UsdGeomTokens->points, SdfValueTypeNames->Point3fArray, VtValue(points))
        || !SetAttribute(
            usdMesh, UsdGeomTokens->faceVertexCounts, SdfValueTypeNames->IntArray, VtValue(faceSizes))
        || !SetAttribute(
            usdMesh, UsdGeomTokens->faceVertexIndices, SdfValueTypeNames->IntArray, VtValue(indices))) {
        error = "could not author mesh at " + path.GetString();
        return false;
    }
    std::vector<std::string>* uvNames = nullptr;
    if (node.materials.count) {
        uvNames = &bindings.emplace_back(usdMesh, &node, std::vector<std::string>{}).uvNames;
    }
    return AuthorNormals(usdMesh, mesh, budget, error) && AuthorUVSets(usdMesh, mesh, budget, uvNames, error);
}

bool AuthorNode(const SdfPrimSpecHandle& prim, const ufbx_node& node, MeshBudget& budget,
    std::vector<MeshMaterialBinding>& bindings, std::string& error)
{
    const auto& path = prim->GetPath();
    ufbx_matrix local;
    if (!GetLocalTransform(node, local) || !SetTransform(prim, local)) {
        error = "could not represent the evaluated FBX transform at " + path.GetString();
        return false;
    }
    if (!node.is_root) {
        const std::string sourceName(node.name.data, node.name.length);
        prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
        prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    }
    if (node.mesh && !AuthorMesh(prim, node, budget, bindings, error)) {
        return false;
    }

    std::unordered_set<std::string> usedNames;
    std::unordered_map<std::string, unsigned> suffixes;
    if (node.mesh) {
        usedNames.insert("Geometry");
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
        if (!AuthorNode(childPrim, *child, budget, bindings, error)) {
            return false;
        }
    }
    return true;
}

void WarnAboutOmissions(const ufbx_scene& scene, const std::string& source)
{
    std::vector<std::string> omitted;
    if (scene.anim_stacks.count) {
        omitted.emplace_back("animation stacks");
    }
    if (scene.bones.count || scene.skin_deformers.count || scene.blend_deformers.count
        || scene.cache_deformers.count) {
        omitted.emplace_back("skeletons or deformers");
    }
    if (scene.cameras.count || scene.lights.count) {
        omitted.emplace_back("camera or light attributes");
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

SdfLayerRefPtr AuthorScene(
    const ufbx_scene& scene, const std::string& source, bool metadataOnly, std::string& error)
{
    const TfErrorMark mark;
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
    if (!metadataOnly) {
        if (scene.nodes.count > 100'000) {
            error = "scene exceeds the 100,000 node authoring budget";
            return {};
        }
        MeshBudget budget;
        std::vector<MeshMaterialBinding> bindings;
        const auto root = SdfPrimSpec::New(layer, RootName.GetString(), SdfSpecifierDef, "Xform");
        if (!root) {
            error = "could not author /Root";
            return {};
        }
        if (!AuthorNode(root, *scene.root_node, budget, bindings, error)
            || !AuthorMaterials(root, bindings, source, error)) {
            return {};
        }
    }
    if (!mark.IsClean()) {
        error = "OpenUSD reported an error while authoring the scene";
        return {};
    }
    if (!metadataOnly) {
        WarnAboutOmissions(scene, source);
    }
    return layer;
}

} // namespace fbx
