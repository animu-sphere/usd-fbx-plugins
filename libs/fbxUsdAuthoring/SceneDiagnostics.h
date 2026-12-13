// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>

struct ufbx_scene;

namespace fbx {

struct ImportOptions;

void WarnAboutOmissions(const ufbx_scene& scene, const ImportOptions& options, const std::string& source);

} // namespace fbx
