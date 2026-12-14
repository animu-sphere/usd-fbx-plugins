// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "fbxCore/LoadScene.h"

#include <cstdint>
#include <optional>
#include <vector>

struct ufbx_anim_stack;

namespace fbx {

struct AnimationOptions {
    bool enabled = true;
    std::string stack = "first";
    std::optional<std::uint32_t> stackIndex;
    double sampleRate = 0.0; // Use the source frame rate.
};

struct Animation {
    const ufbx_anim_stack* stack = nullptr;
    double start = 0.0;
    double stop = 0.0;
    double framesPerSecond = 0.0;
    double sampleRate = 0.0;
};

bool SelectAnimation(
    const ufbx_scene& scene, const AnimationOptions& options, Animation& animation, std::string& error);
bool GetSampleTimes(
    const ufbx_scene& scene, const Animation& animation, std::vector<double>& times, std::string& error);
Scene EvaluateAnimation(
    const ufbx_scene& scene, const Animation& animation, double seconds, std::string& error);

} // namespace fbx
