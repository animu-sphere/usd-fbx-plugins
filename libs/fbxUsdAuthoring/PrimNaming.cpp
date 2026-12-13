// SPDX-License-Identifier: Apache-2.0
#include "PrimNaming.h"

namespace fbx {

std::string MakeUniqueName(const std::string& stem, std::unordered_set<std::string>& usedNames,
    std::unordered_map<std::string, unsigned>& suffixes)
{
    auto name = stem;
    if (!usedNames.insert(name).second) {
        auto& suffix = suffixes[stem];
        do {
            name = stem + "_" + std::to_string(++suffix);
        } while (!usedNames.insert(name).second);
    }
    return name;
}

} // namespace fbx
