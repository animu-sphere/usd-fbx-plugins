// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <pxr/usd/usd/common.h>

#include <filesystem>
#include <string>

namespace fbx::test {

void CheckTriangle(const PXR_NS::UsdStageRefPtr& stage);
void CheckComposition(const std::string& fixture);
void CheckReload(const std::filesystem::path& fixture, const std::filesystem::path& scratch);
void CheckAnimation(const std::filesystem::path& fixture, const std::filesystem::path& scratch);
void CheckSkinning(const std::filesystem::path& fixture, const std::filesystem::path& scratch);
void CheckBlendShapes(const std::filesystem::path& fixture, const std::filesystem::path& scratch);
void CheckScene(const std::filesystem::path& fixture, const std::filesystem::path& scratch);
void CheckLookDevelopment(const std::filesystem::path& fixtures, const std::filesystem::path& scratch);
void CheckGeometry(const std::filesystem::path& fixtures, const std::filesystem::path& scratch);

} // namespace fbx::test
