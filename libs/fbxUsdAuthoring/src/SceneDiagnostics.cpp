// SPDX-License-Identifier: Apache-2.0
#include "SceneDiagnostics.h"

#include "fbxUsdAuthoring/AuthorScene.h"
#include "ufbx.h"

#include <pxr/base/tf/diagnostic.h>
#include <pxr/base/tf/stringUtils.h>

#include <algorithm>
#include <vector>

PXR_NAMESPACE_USING_DIRECTIVE

namespace fbx {

void WarnAboutOmissions(const ufbx_scene& scene, const ImportOptions& options, const std::string& source)
{
    std::vector<std::string> omitted;
    if (scene.cache_deformers.count) {
        omitted.emplace_back("geometry caches");
    }
    if (options.lights && std::any_of(scene.lights.begin(), scene.lights.end(), [](const ufbx_light* light) {
            return light->type == UFBX_LIGHT_VOLUME;
        })) {
        omitted.emplace_back("volume lights");
    }
    if (options.cameras && (scene.camera_switchers.count || scene.stereo_cameras.count)) {
        omitted.emplace_back("camera switchers or stereo rig relationships");
    }
    if (std::any_of(scene.meshes.begin(), scene.meshes.end(),
            [](const ufbx_mesh* mesh) { return mesh->color_sets.count != 0; })) {
        omitted.emplace_back("vertex colors");
    }
    if (!omitted.empty()) {
        TF_WARN("FBX '%s' imported without %s", source.c_str(), TfStringJoin(omitted, ", ").c_str());
    }
}

} // namespace fbx
