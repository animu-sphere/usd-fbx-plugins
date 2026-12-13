// SPDX-License-Identifier: Apache-2.0
#include "TestCases.h"
#include "TestSupport.h"

#include <pxr/base/plug/plugin.h>
#include <pxr/base/plug/registry.h>
#include <pxr/base/tf/errorMark.h>
#include <pxr/usd/sdf/fileFormat.h>
#include <pxr/usd/usd/stage.h>

#include <exception>
#include <future>
#include <iostream>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE
namespace fs = std::filesystem;
using namespace fbx::test;

int main(int argc, char** argv)
{
    try {
        Check(argc == 5, "expected fixtures, resolver and scratch directories and the plugin library");
        const fs::path fixtures(argv[1]);
        const fs::path scratch(argv[3]);
        const auto fixture = fixtures / "triangle.fbx";
        const auto invalid = (fixtures / "invalid.fbx").string();

        PlugRegistry::GetInstance().RegisterPlugins(argv[2]);
        const auto format = SdfFileFormat::FindByExtension("fbx");
        Check(format && format->GetFormatId() == TfToken("openstrata-fbx")
                && format->GetTarget() == TfToken("usd"),
            "plugin discovery");
        const auto plugin = PlugRegistry::GetInstance().GetPluginWithName("usdFbxFileFormat");
        Check(plugin && fs::equivalent(plugin->GetPath(), argv[4]), "plugin library path");
        Check(format->SupportsReading() && !format->SupportsWriting() && !format->SupportsEditing(),
            "read-only registry capabilities");
        Check(format->CanRead(fixture.string()) && !format->CanRead(invalid), "CanRead");

        const auto stage = UsdStage::Open(fixture.string());
        CheckTriangle(stage);
        Check(!stage->GetRootLayer()->PermissionToEdit() && !stage->GetRootLayer()->PermissionToSave(),
            "read-only layer permissions");
        const auto rejected = scratch / "rejected.fbx";
        {
            const TfErrorMark mark;
            Check(!stage->GetRootLayer()->Export(rejected.string()) && !fs::exists(rejected),
                "FBX export is refused");
            Check(!SdfLayer::FindOrOpen(invalid) && !mark.IsClean(), "invalid FBX is diagnosed");
            mark.Clear();
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"skinning", "invalid"}}) && !mark.IsClean(),
                "invalid skinning argument is diagnosed");
            mark.Clear();
            Check(!SdfLayer::FindOrOpen(fixture.string(), {{"blendShapes", "invalid"}}) && !mark.IsClean(),
                "invalid blend shape argument is diagnosed");
            mark.Clear();
        }
        const auto explicitTarget = SdfLayer::FindOrOpen(fixture.string(), {{"target", "usd"}});
        Check(explicitTarget && get_pointer(explicitTarget) == get_pointer(stage->GetRootLayer()),
            "OpenUSD target selector");
        std::string usda;
        Check(
            stage->GetRootLayer()->ExportToString(&usda) && usda.starts_with("#usda"), "USDA serialization");
        for (const auto* basename : {"triangle-export.usda", "triangle-export.usdc"}) {
            const auto exported = scratch / basename;
            Check(stage->GetRootLayer()->Export(exported.string()), basename);
            CheckTriangle(UsdStage::Open(exported.string()));
            fs::remove(exported);
        }

        const auto metadata = SdfLayer::OpenAsAnonymous(fixture.string(), true);
        Check(metadata && metadata->GetDefaultPrim() == TfToken("Root") && metadata->GetRootPrims().empty(),
            "metadata-only read");
        CheckComposition(fixture.string());
        CheckReload(fixture, scratch);
        CheckAnimation(fixtures / "animation.fbx", scratch);
        CheckSkinning(fixtures / "skinning.fbx", scratch);
        CheckBlendShapes(fixtures / "blend-shapes.fbx", scratch);
        CheckScene(fixtures / "scene.fbx", scratch);
        CheckLookDevelopment(fixtures, scratch);
        CheckGeometry(fixtures, scratch);

        CheckTriangle(UsdStage::Open("fbxtest://memory.fbx"));
        std::vector<std::future<void>> workers;
        for (int i = 0; i < 4; ++i) {
            workers.emplace_back(std::async(std::launch::async,
                [i] { CheckTriangle(UsdStage::Open("fbxtest://parallel" + std::to_string(i) + ".fbx")); }));
        }
        for (auto& worker : workers) {
            worker.get();
        }
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
