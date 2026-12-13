// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/sdf/primSpec.h>

#include <string>

struct ufbx_matrix;
struct ufbx_node;

namespace fbx {

ufbx_matrix GetCameraTransform(const ufbx_node& node);
ufbx_matrix GetLightTransform(const ufbx_node& node);

PXR_NS::SdfPrimSpecHandle AuthorCamera(
    const PXR_NS::SdfPrimSpecHandle& model, const ufbx_node& node, std::string& error);
PXR_NS::SdfPrimSpecHandle AuthorLight(
    const PXR_NS::SdfPrimSpecHandle& model, const ufbx_node& node, std::string& error);

} // namespace fbx
