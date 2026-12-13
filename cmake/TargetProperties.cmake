# SPDX-License-Identifier: Apache-2.0
function(fbx_set_internal_visibility target)
    set_target_properties(${target} PROPERTIES
        C_VISIBILITY_PRESET hidden
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endfunction()

function(fbx_set_usd_visibility target)
    if(APPLE)
        # OpenUSD must match the RTTI of VtValue contents during USDC export.
        set(visibility default)
    else()
        set(visibility hidden)
    endif()
    set_target_properties(${target} PROPERTIES
        CXX_VISIBILITY_PRESET "${visibility}"
        VISIBILITY_INLINES_HIDDEN ON)
endfunction()
