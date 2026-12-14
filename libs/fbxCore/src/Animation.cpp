// SPDX-License-Identifier: Apache-2.0
#include "fbxCore/Animation.h"

#include "fbxCore/StringView.h"
#include "ufbx.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace fbx {
namespace {

constexpr std::size_t MaxSampleTimes = 10'000;
constexpr std::size_t MaxEvaluatedItems = 50'000'000;

void GetKeyRange(const ufbx_anim_stack& stack, double& start, double& stop)
{
    double first = std::numeric_limits<double>::infinity();
    double last = -first;
    for (const auto* layer : stack.layers) {
        for (const auto* value : layer->anim_values) {
            for (const auto* curve : value->curves) {
                if (curve && curve->keyframes.count) {
                    first = std::min(first, curve->min_time);
                    last = std::max(last, curve->max_time);
                }
            }
        }
    }
    if (first <= last) {
        start = first;
        stop = last;
    }
}

} // namespace

bool SelectAnimation(
    const ufbx_scene& scene, const AnimationOptions& options, Animation& animation, std::string& error)
{
    if (!options.enabled) {
        return true;
    }
    if (options.stackIndex) {
        if (*options.stackIndex >= scene.anim_stacks.count) {
            error = "animationStackIndex " + std::to_string(*options.stackIndex) + " is out of range";
            return false;
        }
        animation.stack = scene.anim_stacks.data[*options.stackIndex];
    } else if (options.stack == "first") {
        if (!scene.anim_stacks.count) {
            return true;
        }
        animation.stack = scene.anim_stacks.data[0];
    } else {
        for (const auto* stack : scene.anim_stacks) {
            if (ToStringView(stack->name) == options.stack) {
                if (animation.stack) {
                    error = "ambiguous animation stack '" + options.stack + "'";
                    return false;
                }
                animation.stack = stack;
            }
        }
        if (!animation.stack) {
            error = "animation stack '" + options.stack + "' was not found";
            return false;
        }
    }

    animation.start = animation.stack->time_begin;
    animation.stop = animation.stack->time_end;
    if (animation.start == 0.0 && animation.stop == 0.0) {
        GetKeyRange(*animation.stack, animation.start, animation.stop);
    }
    animation.framesPerSecond = scene.settings.frames_per_second;
    animation.sampleRate = options.sampleRate == 0.0 ? animation.framesPerSecond : options.sampleRate;
    if (!std::isfinite(animation.framesPerSecond) || animation.framesPerSecond <= 0.0) {
        error = "invalid FBX frame rate";
        return false;
    }
    if (!std::isfinite(animation.start * animation.framesPerSecond)
        || !std::isfinite(animation.stop * animation.framesPerSecond) || animation.stop < animation.start) {
        error = "invalid animation stack time range";
        return false;
    }
    return true;
}

bool GetSampleTimes(
    const ufbx_scene& scene, const Animation& animation, std::vector<double>& times, std::string& error)
{
    const double duration = animation.stop - animation.start;
    const double intervals = duration > 0.0 ? std::max(1.0, std::ceil(duration * animation.sampleRate)) : 0.0;
    const auto items = scene.elements.count + scene.connections_src.count;
    if (!std::isfinite(intervals) || intervals >= MaxSampleTimes
        || (intervals + 1) * items > MaxEvaluatedItems) {
        error = "animation evaluation budget exceeded; use a lower sampleRate or set animation=false";
        return false;
    }

    times.reserve(static_cast<std::size_t>(intervals) + 1);
    times.push_back(animation.start);
    const double beforeStop = std::nextafter(animation.stop, animation.start);
    for (std::size_t i = 1; i < static_cast<std::size_t>(intervals); ++i) {
        const double seconds = animation.start + static_cast<double>(i) / animation.sampleRate;
        if (seconds >= beforeStop) {
            break;
        }
        if (seconds <= times.back()) {
            error = "animation sample times exceed the available precision";
            return false;
        }
        times.push_back(seconds);
    }
    if (duration > 0.0) {
        times.push_back(animation.stop);
    }
    return true;
}

Scene EvaluateAnimation(
    const ufbx_scene& scene, const Animation& animation, double seconds, std::string& error)
{
    ufbx_evaluate_opts options{};
    options.temp_allocator.memory_limit = 256 * 1024 * 1024;
    options.result_allocator.memory_limit = 256 * 1024 * 1024;
    ufbx_error evaluationError{};
    Scene evaluated(ufbx_evaluate_scene(&scene, animation.stack->anim, seconds, &options, &evaluationError));
    if (!evaluated) {
        char description[512];
        ufbx_format_error(description, sizeof(description), &evaluationError);
        error = "could not evaluate animation: ";
        error += description;
    }
    return evaluated;
}

} // namespace fbx
