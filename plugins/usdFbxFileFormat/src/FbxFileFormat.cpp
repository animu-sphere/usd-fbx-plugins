// SPDX-License-Identifier: Apache-2.0
#include "AuthorScene.h"
#include "LoadScene.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/registryManager.h>
#include <pxr/usd/ar/asset.h>
#include <pxr/usd/ar/resolver.h>
#include <pxr/usd/sdf/fileFormat.h>

PXR_NAMESPACE_OPEN_SCOPE

namespace {

fbx::Scene ReadScene(const ArResolvedPath& path, bool metadataOnly, std::string& error)
{
    const auto asset = ArGetResolver().OpenAsset(path);
    if (!asset) {
        error = "could not open the asset through ArResolver";
        return {};
    }
    const auto size = asset->GetSize();
    if (size == 0 || size > fbx::MaxInputBytes) {
        error = "input is empty or exceeds 128 MiB";
        return {};
    }
    const auto bytes = asset->GetBuffer();
    if (!bytes) {
        error = "could not read the ArAsset buffer";
        return {};
    }
    return fbx::LoadScene(std::span<const char>(bytes.get(), size), metadataOnly, error);
}

} // namespace

class UsdFbxFileFormat final : public SdfFileFormat {
public:
    SDF_FILE_FORMAT_FACTORY_ACCESS;

    bool CanRead(const std::string& file) const override
    {
        const auto path = ArGetResolver().Resolve(file);
        std::string error;
        return !path.empty() && static_cast<bool>(ReadScene(path, true, error));
    }

    bool Read(SdfLayer* layer, const std::string& resolvedPath, bool metadataOnly) const override
    {
        for (const auto& [key, value] : layer->GetFileFormatArguments()) {
            if (key != "target" || value != GetTarget().GetString()) {
                TF_RUNTIME_ERROR("FBX '%s' has unsupported file format argument '%s'",
                    resolvedPath.c_str(), key.c_str());
                return false;
            }
        }

        std::string error;
        const auto scene = ReadScene(ArResolvedPath(resolvedPath), metadataOnly, error);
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

    bool WriteToString(const SdfLayer& layer, std::string* output,
        const std::string& comment) const override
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
