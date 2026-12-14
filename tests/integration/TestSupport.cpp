// SPDX-License-Identifier: Apache-2.0
#include "TestSupport.h"

#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/usd/stage.h>
#include <pxr/usd/usdGeom/xformCache.h>
#include <pxr/usd/usdShade/materialBindingAPI.h>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <stdexcept>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;

namespace fbx::test {

void Check(bool condition, const char* message)
{
    if (!condition) {
        throw std::runtime_error(message);
    }
}

std::string ReadFile(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    Check(input.is_open(), "could not read test fixture");
    return std::string(std::istreambuf_iterator<char>(input), {});
}

void WriteFile(const fs::path& path, const std::string& contents)
{
    std::ofstream output(path, std::ios::binary | std::ios::trunc);
    output << contents;
    Check(static_cast<bool>(output), "could not write test input");
}

GfVec3d WorldPosition(
    const UsdStageRefPtr& stage, const SdfPath& path, const GfVec3d& local, UsdTimeCode time)
{
    const auto prim = stage->GetPrimAtPath(path);
    Check(static_cast<bool>(prim), path.GetText());
    return UsdGeomXformCache(time).GetLocalToWorldTransform(prim).Transform(local);
}

void CheckInvalidScene(const fs::path& scratch, const std::string& fixture, const std::string& original,
    const std::string& replacement, const std::string& diagnostic, const SdfLayer::FileFormatArguments& args)
{
    auto invalid = fixture;
    const auto marker = invalid.find(original);
    Check(marker != std::string::npos, "invalid-scene fixture marker");
    invalid.replace(marker, original.size(), replacement);
    const auto path = scratch / "invalid-scene.fbx";
    WriteFile(path, invalid);
    const TfErrorMark mark;
    const auto layer = SdfLayer::FindOrOpen(path.string(), args);
    const bool diagnosed = std::any_of(mark.begin(), mark.end(),
        [&](const TfError& error) { return error.GetCommentary().find(diagnostic) != std::string::npos; });
    mark.Clear();
    fs::remove(path);
    Check(!layer && diagnosed, diagnostic.c_str());
}

void CheckMaterialBinding(const UsdStageRefPtr& stage, const SdfPath& primPath, const SdfPath& materialPath)
{
    const auto prim = stage->GetPrimAtPath(primPath);
    UsdRelationship binding;
    const auto material = UsdShadeMaterialBindingAPI(prim).ComputeBoundMaterial({}, &binding, false);
    Check(binding && binding.GetPrim().HasAPI<UsdShadeMaterialBindingAPI>() && material
            && material.GetPath() == materialPath,
        primPath.GetText());
}

} // namespace fbx::test
