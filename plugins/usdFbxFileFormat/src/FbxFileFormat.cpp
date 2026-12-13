// SPDX-License-Identifier: Apache-2.0
#include "AuthorScene.h"
#include "ReadAssetScene.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/registryManager.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/sdf/fileFormat.h>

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
        for (const auto& [key, value] : layer->GetFileFormatArguments()) {
            if (key != "target" || value != GetTarget().GetString()) {
                TF_RUNTIME_ERROR(
                    "FBX '%s' has unsupported file format argument '%s'", resolvedPath.c_str(), key.c_str());
                return false;
            }
        }

        std::string error;
        const auto content = metadataOnly ? fbx::SceneContent::Metadata : fbx::SceneContent::Full;
        const auto scene = fbx::ReadAssetScene(ArResolvedPath(resolvedPath), content, error);
        const auto converted = scene ? fbx::AuthorScene(*scene, resolvedPath, metadataOnly, error) : nullptr;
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
