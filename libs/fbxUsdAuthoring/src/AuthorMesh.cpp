// SPDX-License-Identifier: Apache-2.0
#include "AuthorMesh.h"

#include "LayerAttribute.h"
#include "fbxCore/Numeric.h"
#include "PrimNaming.h"
#include "SceneBindings.h"
#include "fbxCore/StringView.h"
#include "ufbx.h"

#include <pxr/base/gf/vec2f.h>
#include <pxr/base/gf/vec3f.h>
#include <pxr/base/tf/stringUtils.h>
#include <pxr/base/vt/array.h>
#include <pxr/base/vt/types.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/sdf/schema.h>
#include <pxr/usd/usdGeom/tokens.h>

#include <algorithm>
#include <iterator>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

template <typename Vec> bool ComponentsFitFloat(const Vec& vector)
{
    return std::all_of(
        std::begin(vector.v), std::end(vector.v), [](double value) { return FitsFloat(value); });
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
        if (!ComponentsFitFloat(normal)) {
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
        if (!ComponentsFitFloat(value)) {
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
        const std::string sourceName(ToStringView(set.name));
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

} // namespace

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
        if (!ComponentsFitFloat(position)) {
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

bool AuthorMesh(const SdfPrimSpecHandle& geometry, const ufbx_node& node, MeshBudget& budget,
    SceneBindings& bindings, MeshInstanceGroups& instances, bool blendShapes, std::string& error)
{
    const auto& mesh = *node.mesh;
    if (const auto it = instances.find(mesh.typed_id); it != instances.end()) {
        auto& group = it->second;
        group.geometries.push_back(geometry);
        if (node.materials.count) {
            if (!group.uvNames) {
                group.uvNames = std::make_shared<std::vector<std::string>>();
            }
            bindings.materials.push_back({geometry, &node, group.uvNames, group.uniformSlot});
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
        || (blendShapes && mesh.blend_deformers.count)) {
        bindings.deformations.push_back({usdMesh, &node, {}});
    }
    return AuthorMeshData(usdMesh, mesh, budget, uvNames.get(), error);
}

} // namespace fbx
