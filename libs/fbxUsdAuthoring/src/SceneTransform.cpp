// SPDX-License-Identifier: Apache-2.0
#include "SceneTransform.h"

#include <algorithm>
#include <cmath>
#include <iterator>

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

} // namespace fbx
