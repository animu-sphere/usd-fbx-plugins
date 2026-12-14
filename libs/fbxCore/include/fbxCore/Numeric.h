// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <cmath>
#include <limits>

namespace fbx {

inline bool FitsFloat(double value)
{
    return std::abs(value) <= std::numeric_limits<float>::max();
}

} // namespace fbx
