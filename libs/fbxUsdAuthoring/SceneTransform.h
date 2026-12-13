// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ufbx.h"

#include <pxr/base/gf/matrix4d.h>

namespace fbx {

bool IsFinite(const ufbx_matrix& matrix);
bool MatricesMatch(const ufbx_matrix& lhs, const ufbx_matrix& rhs);
bool GetLocalTransform(const ufbx_node& node, ufbx_matrix& local);
PXR_NS::GfMatrix4d ToUsdMatrix(const ufbx_matrix& matrix);

} // namespace fbx
