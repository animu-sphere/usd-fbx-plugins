// SPDX-License-Identifier: Apache-2.0
#pragma once

#include "ufbx.h"

#include <string_view>

namespace fbx {

inline std::string_view ToStringView(ufbx_string value)
{
    return {value.data, value.length};
}

} // namespace fbx
