# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# Linux (PipeWire, KPipeWire, Plasma Wayland) sources and libraries of the KRdp target.

if (BUILD_PLASMA_SESSION)
    if (Qt6_VERSION VERSION_GREATER_EQUAL "6.8.0")
        set(private_code_option  "PRIVATE_CODE")
    endif()
    qt6_generate_wayland_protocol_client_sources(KRdp FILES
        ${PLASMA_WAYLAND_PROTOCOLS_DIR}/zkde-screencast-unstable-v1.xml
        ${PLASMA_WAYLAND_PROTOCOLS_DIR}/fake-input.xml
        ${Wayland_DATADIR}/wayland.xml
        ${private_code_option}
    )
    target_sources(KRdp PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}/screencasting.cpp
        ${CMAKE_CURRENT_LIST_DIR}/PlasmaScreencastV1Session.cpp)
endif()

target_sources(KRdp PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/EncoderProbeLinux.cpp
    ${CMAKE_CURRENT_LIST_DIR}/LinkStatisticsLinux.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireSession.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireMicrophone.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireCamera.cpp
    ${CMAKE_CURRENT_LIST_DIR}/PipeWireAudioPlayback.cpp
    ${CMAKE_CURRENT_LIST_DIR}/MediaEndpointsLinux.cpp
    ${CMAKE_CURRENT_LIST_DIR}/CameraAvailabilityLinux.cpp
    ${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyLinux.cpp
)

if(Systemd_FOUND)
    target_link_libraries(KRdp PRIVATE Systemd::systemd)
    set_source_files_properties(${CMAKE_CURRENT_LIST_DIR}/ServiceNotifyLinux.cpp PROPERTIES COMPILE_DEFINITIONS KRDP_HAVE_SYSTEMD)
endif()

target_link_libraries(KRdp PUBLIC
    Qt::DBus
    Qt::WaylandClient
    Qt::GuiPrivate
    KF6::GuiAddons
    K::KPipeWire
    K::KPipeWireRecord
    XKB::XKB
    PkgConfig::PipeWire
)
target_link_libraries(KRdp PRIVATE PkgConfig::AVCodec)
