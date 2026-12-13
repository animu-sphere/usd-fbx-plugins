// SPDX-License-Identifier: Apache-2.0
#include "Fixture.h"

#include <pxr/usd/ar/defineResolver.h>
#include <pxr/usd/ar/inMemoryAsset.h>
#include <pxr/usd/ar/resolver.h>

PXR_NAMESPACE_OPEN_SCOPE

class FbxTestResolver final : public ArResolver {
protected:
    std::string _CreateIdentifier(const std::string& path, const ArResolvedPath&) const override
    {
        return path;
    }

    std::string _CreateIdentifierForNewAsset(const std::string& path, const ArResolvedPath&) const override
    {
        return path;
    }

    ArResolvedPath _Resolve(const std::string& path) const override
    {
        if (path.starts_with("fbxtest://") && path.ends_with(".fbx")) {
            return ArResolvedPath(path);
        }
        return {};
    }

    ArResolvedPath _ResolveForNewAsset(const std::string&) const override
    {
        return {};
    }

    std::shared_ptr<ArAsset> _OpenAsset(const ArResolvedPath&) const override
    {
        const std::shared_ptr<const char> bytes(std::shared_ptr<const char>{}, TriangleFbx.data());
        return ArInMemoryAsset::FromBuffer(bytes, TriangleFbx.size());
    }

    std::shared_ptr<ArWritableAsset> _OpenAssetForWrite(const ArResolvedPath&, WriteMode) const override
    {
        return {};
    }
};

AR_DEFINE_RESOLVER(FbxTestResolver, ArResolver);

PXR_NAMESPACE_CLOSE_SCOPE
