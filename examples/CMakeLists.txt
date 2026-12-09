# SPDX-FileCopyrightText: 2023 Arjen Hiemstra <ahiemstra@heimr.nl>
# SPDX-License-Identifier: BSD-2-Clause

add_subdirectory(krdpctl-probe)
if(APPLE)
    return()
endif()
add_subdirectory(avc444probe)

if(BUILD_PLASMA_SESSION)
    add_subdirectory(plasmastreamer)
endif()
