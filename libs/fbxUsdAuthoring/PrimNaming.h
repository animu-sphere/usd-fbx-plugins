// SPDX-License-Identifier: Apache-2.0
#pragma once

#include <string>
#include <unordered_map>
#include <unordered_set>

namespace fbx {

std::string MakeUniqueName(const std::string& stem, std::unordered_set<std::string>& usedNames,
    std::unordered_map<std::string, unsigned>& suffixes);

} // namespace fbx
