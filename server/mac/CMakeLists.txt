# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The macOS server. Shared server sources are compiled from the directory above.

set(SERVER ${CMAKE_SOURCE_DIR}/server)

function(krdp_server_library name)
    add_library(${name} STATIC ${ARGN})
    target_include_directories(${name} PUBLIC ${CMAKE_SOURCE_DIR}/server ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_SOURCE_DIR}/src ${CMAKE_BINARY_DIR}/src)
    target_include_directories(${name} SYSTEM PUBLIC ${FreeRDP_INCLUDE_DIR} ${WinPR_INCLUDE_DIR})
endfunction()

krdp_server_library(KRdpWorkerEndpoint ${SERVER}/ConsoleWorkerEndpoint.cpp)
target_link_libraries(KRdpWorkerEndpoint PUBLIC Qt6::Core Qt6::Gui Qt6::Network)
krdp_server_library(KRdpWorkerSession ${SERVER}/ConsoleWorkerSession.cpp ${SERVER}/WorkerCodecBridge.cpp)
target_link_libraries(KRdpWorkerSession PUBLIC KRdpWorkerEndpoint KRdp Qt6::Core Qt6::Gui)
krdp_server_library(KRdpHostTls ${SERVER}/VirtualHostTls.cpp)
target_link_libraries(KRdpHostTls PUBLIC Qt6::Core Qt6::Network OpenSSL::Crypto)
krdp_server_library(KRdpServerCertificate ${SERVER}/ServerCertificate.cpp)
target_link_libraries(KRdpServerCertificate PUBLIC Qt6::Core PRIVATE OpenSSL::Crypto)
krdp_server_library(KRdpBrokerAuthentication ${SERVER}/BrokerAuthentication.cpp ${SERVER}/BrokerAuthenticationAdmin.cpp)
target_link_libraries(KRdpBrokerAuthentication PUBLIC Qt6::Core KRdp PRIVATE OpenSSL::Crypto)
krdp_server_library(KRdpBrokerUserSettings ${SERVER}/BrokerUserSettings.cpp UserConfigurationMac.cpp)
target_link_libraries(KRdpBrokerUserSettings PUBLIC Qt6::Core)
krdp_server_library(KRdpConsoleHost ${SERVER}/ConsoleHostController.cpp)
target_link_libraries(KRdpConsoleHost PUBLIC KRdpWorkerSession KRdpBrokerUserSettings KRdp Qt6::Core Qt6::Gui Qt6::Network)
krdp_server_library(KRdpMacHost PeerCodeCheck.cpp MacWorkerGate.cpp)
target_link_libraries(KRdpMacHost PUBLIC KRdpWorkerEndpoint Qt6::Core PRIVATE "-framework CoreFoundation" "-framework Security" bsm)
krdp_server_library(KRdpMacWorker BrokerLink.cpp)
target_link_libraries(KRdpMacWorker PUBLIC Qt6::Core)
target_sources(KRdpMacHost PRIVATE MacConsoleSeat.cpp)
target_link_libraries(KRdpMacHost PRIVATE "-framework SystemConfiguration")

add_executable(farside-console-host consolehost.cpp)
target_link_libraries(farside-console-host PRIVATE KRdpMacHost KRdpConsoleHost KRdpBrokerAuthentication KRdpServerCertificate KRdpHostTls KRdp Qt6::Core Qt6::Network)
# A plain executable (launchd runs it by path), not a .app bundle.
set_target_properties(farside-console-host PROPERTIES MACOSX_BUNDLE OFF)

target_sources(KRdpMacWorker PRIVATE VtEncoder.cpp TestPatternSource.cpp)
target_link_libraries(KRdpMacWorker PUBLIC KRdp "-framework CoreFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox")
