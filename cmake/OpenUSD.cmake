# SPDX-License-Identifier: Apache-2.0
find_package(pxr REQUIRED CONFIG)

if(NOT PXR_VERSION STREQUAL "2608")
    message(FATAL_ERROR "usd-fbx-plugins requires OpenUSD 26.08 (found PXR_VERSION=${PXR_VERSION})")
endif()

# Some GL SDK exports reference OpenGL::GL without loading FindOpenGL.
if(TARGET garch AND NOT TARGET OpenGL::GL)
    get_target_property(_garch_links garch INTERFACE_LINK_LIBRARIES)
    if(_garch_links MATCHES "OpenGL::GL")
        find_package(OpenGL REQUIRED)
    endif()
endif()

add_library(fbxOpenUSD INTERFACE)
if(TARGET usd_m)
    target_link_libraries(fbxOpenUSD INTERFACE usd_m)
elseif(TARGET usd_ms)
    target_link_libraries(fbxOpenUSD INTERFACE usd_ms)
else()
    target_link_libraries(fbxOpenUSD INTERFACE ar gf plug sdf tf usd usdGeom usdLux usdShade usdSkel vt)
endif()

if(TARGET hio)
    add_library(fbxOpenUSDImaging INTERFACE)
    target_link_libraries(fbxOpenUSDImaging INTERFACE hio)
endif()
