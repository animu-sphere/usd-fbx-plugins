// SPDX-License-Identifier: Apache-2.0
#include "fbxCore/LoadScene.h"

#include "ufbx.h"

#include <cmath>

namespace fbx {

void SceneDeleter::operator()(ufbx_scene* scene) const
{
    ufbx_free_scene(scene);
}

Scene LoadScene(
    std::span<const char> bytes, SceneContent content, std::string& error, const SceneLoadOptions& load)
{
    ufbx_load_opts options{};
    options.temp_allocator.memory_limit = 256 * 1024 * 1024;
    options.result_allocator.memory_limit = (content == SceneContent::Full ? 768 : 256) * 1024 * 1024;
    options.node_depth_limit = 128;
    options.ignore_geometry = content != SceneContent::Full;
    options.ignore_embedded = content == SceneContent::Metadata;
    options.ignore_animation = !load.animation;
    options.skip_skin_vertices = content != SceneContent::Full || !load.skinning;
    // Cluster link modes are available only through the FBX DOM.
    options.retain_dom = !options.skip_skin_vertices;
    options.skip_mesh_parts = true;
    options.strict = true;
    options.index_error_handling = UFBX_INDEX_ERROR_HANDLING_NO_INDEX;
    options.target_axes = ufbx_axes_right_handed_y_up;
    options.target_unit_meters = 1.0;
    options.space_conversion = UFBX_SPACE_CONVERSION_TRANSFORM_ROOT;
    options.handedness_conversion_axis = UFBX_MIRROR_AXIS_X;

    ufbx_error loadError{};
    Scene scene(ufbx_load_memory(bytes.data(), bytes.size(), &options, &loadError));
    if (!scene) {
        char description[512];
        ufbx_format_error(description, sizeof(description), &loadError);
        error = description;
        return {};
    }
    if (scene->metadata.file_format != UFBX_FILE_FORMAT_FBX) {
        error = "input is not an FBX scene";
        return {};
    }
    if (!std::isfinite(scene->settings.unit_meters) || scene->settings.unit_meters <= 0.0) {
        error = "invalid source units";
        return {};
    }
    const auto& axes = scene->settings.axes;
    const bool axesAbsent = axes.up == UFBX_COORDINATE_AXIS_UNKNOWN
        && axes.front == UFBX_COORDINATE_AXIS_UNKNOWN && axes.right == UFBX_COORDINATE_AXIS_UNKNOWN;
    if (!axesAbsent && !ufbx_coordinate_axes_valid(axes)) {
        error = "incomplete or invalid source axes";
        return {};
    }
    return scene;
}

} // namespace fbx
