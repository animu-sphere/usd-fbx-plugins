// SPDX-License-Identifier: Apache-2.0
#include "AuthorMaterials.h"

#include "AuthorPreviewSurface.h"
#include "MaterialBinding.h"
#include "MaterialChannels.h"
#include "TextureSource.h"
#include "ufbx.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/vt/array.h>
#include <pxr/usd/sdf/schema.h>

#include <map>
#include <string_view>
#include <unordered_map>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

namespace {

constexpr std::size_t MaxMaterialPrims = 20'000;
constexpr std::size_t MaxMaterialSubsets = 100'000;

std::string_view View(ufbx_string value)
{
    return {value.data, value.length};
}

struct MaterialNetworks {
    Channels channels;
    std::map<UVNames, SdfPath> paths;
};

using UVLookup = std::unordered_map<std::string_view, std::string_view>;

SdfPath GetMaterial(const SdfPrimSpecHandle& scope, const ufbx_material& material, const UVLookup& uvLookup,
    std::string_view defaultUV, const std::string& source, std::map<uint32_t, MaterialNetworks>& materials,
    std::size_t& remaining, std::string& error)
{
    if (material.name.length > 1024) {
        error = "material name exceeds 1024 bytes";
        return {};
    }
    const auto [it, inserted] = materials.try_emplace(material.typed_id);
    auto& networks = it->second;
    if (inserted) {
        networks.channels = MakeChannels(material);
        for (auto& channel : networks.channels) {
            if (!IsFinite(channel)) {
                error = "invalid Preview Surface value on FBX material '" + std::string(View(material.name))
                    + "'";
                return {};
            }
            if (!channel.texture) {
                continue;
            }
            channel.source = GetTextureSource(*channel.texture, source);
            if (channel.source.assetPath.empty()) {
                TF_WARN("FBX '%s' material '%s' uses an unsupported %s texture", source.c_str(),
                    material.name.data, channel.name.data());
            }
        }
    }

    UVNames uvNames{};
    for (std::size_t i = 0; i < networks.channels.size(); ++i) {
        const auto& channel = networks.channels[i];
        if (!channel.source.assetPath.empty()) {
            const auto requested = View(channel.texture->uv_set);
            const auto uv = uvLookup.find(requested);
            if (uv != uvLookup.end()) {
                uvNames[i] = uv->second;
            } else if (requested.empty() || requested == "default") {
                uvNames[i] = defaultUV;
            }
        }
    }
    const auto existing = networks.paths.find(uvNames);
    if (existing != networks.paths.end()) {
        return existing->second;
    }
    if (remaining == 0) {
        error = "material authoring budget exceeded";
        return {};
    }
    --remaining;
    for (std::size_t i = 0; i < networks.channels.size(); ++i) {
        const auto& channel = networks.channels[i];
        if (!channel.source.assetPath.empty() && uvNames[i].empty()) {
            TF_WARN("FBX '%s' material '%s' has no matching UV set for its %s texture", source.c_str(),
                material.name.data, channel.name.data());
        }
    }
    std::string name = "Material_" + std::to_string(material.typed_id);
    if (!networks.paths.empty()) {
        name += "_" + std::to_string(networks.paths.size());
    }
    const auto prim = SdfPrimSpec::New(scope, name, SdfSpecifierDef, "Material");
    if (!prim || !AuthorNetwork(prim, networks.channels, uvNames)) {
        error = "could not author FBX material at " + scope->GetPath().GetString() + "/" + name;
        return {};
    }
    const auto sourceName = std::string(View(material.name));
    prim->SetInfo(SdfFieldKeys->DisplayName, VtValue(sourceName));
    prim->SetCustomData("fbxSourceName", VtValue(sourceName));
    return networks.paths.emplace(uvNames, prim->GetPath()).first->second;
}

} // namespace

bool AuthorMaterials(const SdfPrimSpecHandle& root, const std::vector<MeshMaterialBinding>& bindings,
    const std::string& source, std::string& error)
{
    SdfPrimSpecHandle scope;
    VtValue bindingMetadata;
    std::map<uint32_t, MaterialNetworks> materials;
    std::unordered_map<const std::vector<std::string>*, UVLookup> sharedUVLookups;
    std::size_t remainingMaterials = MaxMaterialPrims;
    std::size_t remainingSubsets = MaxMaterialSubsets;
    for (const auto& binding : bindings) {
        const auto& node = *binding.node;
        const auto& mesh = *node.mesh;
        const auto& meshPath = binding.prim->GetPath();
        if (mesh.face_material.count && mesh.face_material.count != mesh.faces.count) {
            error = "invalid face material count at " + meshPath.GetString();
            return false;
        }
        std::map<uint32_t, VtIntArray> facesByMaterial;
        std::size_t assigned = 0;
        if (binding.uniformSlot) {
            const auto slot = *binding.uniformSlot;
            if (mesh.faces.count && slot < node.materials.count && node.materials.data[slot]) {
                facesByMaterial.try_emplace(slot);
                assigned = mesh.faces.count;
            }
        } else {
            for (std::size_t i = 0; i < mesh.faces.count; ++i) {
                const uint32_t slot = mesh.face_material.count ? mesh.face_material.data[i] : 0;
                if (slot < node.materials.count && node.materials.data[slot]) {
                    facesByMaterial[slot].push_back(static_cast<int>(i));
                    ++assigned;
                }
            }
        }
        if (assigned != mesh.faces.count) {
            TF_WARN("FBX '%s' mesh '%s' has faces without valid material slots", source.c_str(),
                meshPath.GetText());
        }
        if (facesByMaterial.empty()) {
            continue;
        }
        if (!scope) {
            bindingMetadata = MakeBindingMetadata();
            if (bindingMetadata.IsEmpty()) {
                error = "could not obtain the MaterialBindingAPI schema";
                return false;
            }
            scope = SdfPrimSpec::New(root, "Materials", SdfSpecifierDef, "Scope");
            if (!scope) {
                error = "could not author the material scope";
                return false;
            }
        }

        const bool direct = facesByMaterial.size() == 1 && assigned == mesh.faces.count;
        if (!direct
            && !AuthorMaterialSubsetFamily(binding.prim, assigned == mesh.faces.count, facesByMaterial.size(),
                remainingSubsets, error)) {
            return false;
        }
        const auto& uvNames = *binding.uvNames;
        UVLookup meshUVLookup;
        auto& uvLookup = binding.uniformSlot ? sharedUVLookups[binding.uvNames.get()] : meshUVLookup;
        if (uvLookup.empty()) {
            for (std::size_t i = 0; i < uvNames.size(); ++i) {
                uvLookup.try_emplace(View(mesh.uv_sets.data[i].name), uvNames[i]);
            }
        }
        const auto defaultUV = uvNames.empty() ? std::string_view{} : uvNames.front();
        for (const auto& [slot, faces] : facesByMaterial) {
            const auto material = GetMaterial(scope, *node.materials.data[slot], uvLookup, defaultUV, source,
                materials, remainingMaterials, error);
            if (material.IsEmpty()
                || !BindMaterial(binding.prim, material, bindingMetadata, direct, slot, faces, error)) {
                return false;
            }
        }
    }
    return true;
}

} // namespace fbx
