// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/base/gf/vec3d.h>
#include <pxr/usd/sdf/layer.h>
#include <pxr/usd/usd/common.h>

#include <filesystem>
#include <string>

namespace fbx::test {

void Check(bool condition, const char* message);
std::string ReadFile(const std::filesystem::path& path);
void WriteFile(const std::filesystem::path& path, const std::string& contents);
PXR_NS::GfVec3d WorldPosition(const PXR_NS::UsdStageRefPtr& stage, const PXR_NS::SdfPath& path,
    const PXR_NS::GfVec3d& local = PXR_NS::GfVec3d(0),
    PXR_NS::UsdTimeCode time = PXR_NS::UsdTimeCode::Default());
void CheckInvalidScene(const std::filesystem::path& scratch, const std::string& fixture,
    const std::string& original, const std::string& replacement, const std::string& diagnostic,
    const PXR_NS::SdfLayer::FileFormatArguments& args = {});
void CheckMaterialBinding(const PXR_NS::UsdStageRefPtr& stage, const PXR_NS::SdfPath& primPath,
    const PXR_NS::SdfPath& materialPath);

} // namespace fbx::test
