// SPDX-License-Identifier: Apache-2.0
#include "fbxUsdAuthoring/AuthorScene.h"
#include "ReadAssetScene.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/registryManager.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/sdf/fileFormat.h>

#include <charconv>
#include <cmath>
#include <locale>
#include <sstream>

PXR_NAMESPACE_OPEN_SCOPE

class UsdFbxFileFormat final : public SdfFileFormat {
public:
    SDF_FILE_FORMAT_FACTORY_ACCESS;

    bool CanRead(const std::string& file) const override
    {
        const auto path = ArGetResolver().Resolve(file);
        std::string error;
        return !path.empty()
            && static_cast<bool>(fbx::ReadAssetScene(path, fbx::SceneContent::Metadata, error));
    }

    bool Read(SdfLayer* layer, const std::string& resolvedPath, bool metadataOnly) const override
    {
        fbx::ImportOptions options;
        const auto& args = layer->GetFileFormatArguments();
        if (args.count("animationStack") && args.count("animationStackIndex")) {
            TF_RUNTIME_ERROR(
                "FBX '%s' accepts only one of animationStack and animationStackIndex", resolvedPath.c_str());
            return false;
        }
        for (const auto& [key, value] : args) {
            if (key == "target" && value == GetTarget().GetString()) {
                continue;
            }
            if (key == "animation" && (value == "true" || value == "false")) {
                options.animation.enabled = value == "true";
            } else if (key == "animationStack" && !value.empty()) {
                options.animation.stack = value;
            } else if (key == "animationStackIndex") {
                const auto end = value.data() + value.size();
                const auto result =
                    std::from_chars(value.data(), end, options.animation.stackIndex.emplace());
                if (result.ec != std::errc{} || result.ptr != end) {
                    TF_RUNTIME_ERROR(
                        "FBX '%s' requires a non-negative integer animationStackIndex", resolvedPath.c_str());
                    return false;
                }
            } else if (key == "sampleRate" && value == "source") {
                options.animation.sampleRate = 0.0;
            } else if (key == "sampleRate") {
                std::istringstream rate(value);
                rate.imbue(std::locale::classic());
                auto& sampleRate = options.animation.sampleRate;
                if (!(rate >> std::noskipws >> sampleRate) || !rate.eof() || !std::isfinite(sampleRate)
                    || sampleRate <= 0.0) {
                    TF_RUNTIME_ERROR(
                        "FBX '%s' requires a positive sampleRate or 'source'", resolvedPath.c_str());
                    return false;
                }
            } else if (key == "skinning" && (value == "true" || value == "false")) {
                options.skinning = value == "true";
            } else if (key == "blendShapes" && (value == "true" || value == "false")) {
                options.blendShapes = value == "true";
            } else if (key == "cameras" && (value == "true" || value == "false")) {
                options.cameras = value == "true";
            } else if (key == "lights" && (value == "true" || value == "false")) {
                options.lights = value == "true";
            } else if (key == "instancing" && (value == "true" || value == "false")) {
                options.instancing = value == "true";
            } else if (key == "materialMode") {
                if (value == "preview") {
                    options.materialMode = fbx::MaterialMode::Preview;
                } else if (value == "standardSurface") {
                    options.materialMode = fbx::MaterialMode::StandardSurface;
                } else if (value == "openpbr") {
                    options.materialMode = fbx::MaterialMode::OpenPBR;
                } else {
                    TF_RUNTIME_ERROR(
                        "FBX '%s' requires materialMode 'preview', 'standardSurface', or 'openpbr'",
                        resolvedPath.c_str());
                    return false;
                }
            } else {
                TF_RUNTIME_ERROR("FBX '%s' has an unknown or invalid file format argument '%s'",
                    resolvedPath.c_str(), key.c_str());
                return false;
            }
        }

        std::string error;
        const auto content = metadataOnly ? fbx::SceneContent::Metadata : fbx::SceneContent::Full;
        const auto scene = fbx::ReadAssetScene(
            ArResolvedPath(resolvedPath), content, error, {options.animation.enabled, options.skinning});
        const auto converted =
            scene ? fbx::AuthorScene(*scene, options, resolvedPath, metadataOnly, error) : nullptr;
        if (!converted) {
            TF_RUNTIME_ERROR("Could not read FBX '%s': %s", resolvedPath.c_str(), error.c_str());
            return false;
        }

        auto data = InitData(layer->GetFileFormatArguments());
        data->CopyFrom(_GetLayerData(*converted));
        _SetLayerData(layer, data);
        layer->SetPermissionToSave(false);
        layer->SetPermissionToEdit(false);
        return true;
    }

    bool WriteToString(const SdfLayer& layer, std::string* output, const std::string& comment) const override
    {
        // Serializing the imported Sdf data as USDA does not write an FBX asset.
        const auto usda = SdfFileFormat::FindByExtension("usda");
        return usda && usda->WriteToString(layer, output, comment);
    }

private:
    UsdFbxFileFormat()
        : SdfFileFormat(TfToken("openstrata-fbx"), TfToken(FBX_PLUGIN_VERSION), TfToken("usd"), "fbx")
    {
    }
};

TF_REGISTRY_FUNCTION(TfType)
{
    SDF_DEFINE_FILE_FORMAT(UsdFbxFileFormat, SdfFileFormat);
}

PXR_NAMESPACE_CLOSE_SCOPE
