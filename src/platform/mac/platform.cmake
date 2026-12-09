# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# macOS sources and frameworks of the KRdp target.

target_sources(KRdp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/EncoderProbeMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LinkStatisticsMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/MediaEndpointsMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/CameraAvailabilityMac.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyMac.cpp
)

target_link_libraries(KRdp PRIVATE
    "-framework CoreFoundation"
    "-framework CoreMedia"
    "-framework VideoToolbox"
)
