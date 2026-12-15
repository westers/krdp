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
krdp_server_library(KRdpMacWorker BrokerLink.cpp SessionGuard.cpp FileSessionMarker.cpp)
target_link_libraries(KRdpMacWorker PUBLIC Qt6::Core)
target_sources(KRdpMacHost PRIVATE MacConsoleSeat.cpp)
target_link_libraries(KRdpMacHost PRIVATE "-framework SystemConfiguration")

add_executable(farside-console-host consolehost.cpp)
target_link_libraries(farside-console-host PRIVATE KRdpMacHost KRdpConsoleHost KRdpBrokerAuthentication KRdpServerCertificate KRdpHostTls KRdp Qt6::Core Qt6::Network)
# A plain executable (launchd runs it by path), not a .app bundle.
set_target_properties(farside-console-host PROPERTIES MACOSX_BUNDLE OFF)

target_sources(KRdpMacWorker PRIVATE VtEncoder.cpp TestPatternSource.cpp CaptureSupervisor.cpp Permissions.cpp MacKeymap.cpp InputPlanner.cpp PlannedInputSink.cpp)
target_link_libraries(KRdpMacWorker PUBLIC KRdp "-framework CoreFoundation" "-framework CoreMedia" "-framework CoreVideo" "-framework VideoToolbox" "-framework ApplicationServices")

target_sources(KRdpMacWorker PRIVATE MacWorker.cpp)
target_link_libraries(KRdpMacWorker PUBLIC Qt6::Gui Qt6::Network)

set(FARSIDE_CODESIGN_IDENTITY "-" CACHE STRING "codesign identity of the broker and the capture worker (- = ad hoc, loses permissions at every rebuild)")
set(FARSIDE_CODESIGN_KEYCHAIN "" CACHE FILEPATH "keychain that holds the identity (empty = the default search list)")
set(_farside_sign --force --sign "${FARSIDE_CODESIGN_IDENTITY}")
if(FARSIDE_CODESIGN_KEYCHAIN)
    list(APPEND _farside_sign --keychain "${FARSIDE_CODESIGN_KEYCHAIN}")
endif()
krdp_server_library(KRdpMacCapture ScreenCaptureKitStream.mm ScreenCaptureKitSource.cpp)
set_source_files_properties(ScreenCaptureKitStream.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(KRdpMacCapture PUBLIC KRdpMacWorker Qt6::Core Qt6::Gui
    "-framework ScreenCaptureKit" "-framework CoreGraphics" "-framework CoreMedia" "-framework CoreVideo" "-framework Foundation" "-framework ApplicationServices")

krdp_server_library(KRdpMacCursor MacCursorSource.mm)
set_source_files_properties(MacCursorSource.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(KRdpMacCursor PUBLIC Qt6::Core Qt6::Gui "-framework AppKit" "-framework CoreGraphics" "-framework Foundation")

krdp_server_library(KRdpMacInput CGEventPoster.mm MacInputEnvironment.mm)
set_source_files_properties(CGEventPoster.mm MacInputEnvironment.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
target_link_libraries(KRdpMacInput PUBLIC KRdpMacWorker Qt6::Core
    "-framework AppKit" "-framework ApplicationServices" "-framework Carbon" "-framework CoreGraphics" "-framework Foundation")

krdp_server_library(KRdpMacSystem MacDisplayPower.cpp MacScreenSession.cpp)
target_link_libraries(KRdpMacSystem PUBLIC Qt6::Core
    "-framework IOKit" "-framework ApplicationServices" "-framework CoreFoundation")

# The login-window input path: the console-uid code and the real system under the helper and its poster.
krdp_server_library(KRdpMacLoginWindowInput ConsoleSessionUid.cpp LoginWindowInput.cpp)
target_link_libraries(KRdpMacLoginWindowInput PUBLIC KRdpMacWorker Qt6::Core "-framework ApplicationServices" "-framework IOKit" "-framework CoreFoundation" "-framework SystemConfiguration")
add_executable(farside-worker MACOSX_BUNDLE workermain.cpp)

target_link_libraries(farside-worker PRIVATE KRdpMacLoginWindowInput KRdpMacCapture KRdpMacCursor KRdpMacInput KRdpMacSystem KRdpMacWorker KRdp Qt6::Core Qt6::Gui "-framework SystemConfiguration" "-framework ScreenCaptureKit" "-framework Carbon" pam)
set_target_properties(farside-worker PROPERTIES MACOSX_BUNDLE_INFO_PLIST ${CMAKE_CURRENT_SOURCE_DIR}/worker-Info.plist.in)
# Self-contained build (plan B task 10, Amendment 1): the root login-window worker and the broker load no library from a folder a
# normal user can write. The libraries are copied into the bundle (Contents/Frameworks) and beside the broker (bin/Frameworks)
# BEFORE the final signature, and the copies are signed here first (inside-out). Qt needs no plug-ins in these two processes
# (QCoreApplication, no TLS or image decoding through Qt), so there is no PlugIns folder; autotests/MacBundleSelfContainedTest.sh
# fails when a library, an rpath or a plug-in reference escapes the bundle.
set(_farside_bundle_sign --identity "${FARSIDE_CODESIGN_IDENTITY}")
if(FARSIDE_CODESIGN_KEYCHAIN)
    list(APPEND _farside_bundle_sign --keychain "${FARSIDE_CODESIGN_KEYCHAIN}")
endif()
set(_farside_bundle ${CMAKE_SOURCE_DIR}/scripts/mac/farside-bundle.sh)
# The worker keeps library validation (no disable-library-validation entitlement) when the signing identity carries a team id: the bundled
# libraries are signed by the same team, so macOS accepts them and a root process cannot load unsigned code. The self-signed local identity
# has no team id, library validation cannot pass for it, and the entitlement stays (check prints a WARNING). Review B2 I2, ruling F-7.
option(FARSIDE_SIGNING_HAS_TEAM_ID "The signing identity has a team id: sign the worker without disable-library-validation" OFF)
if(FARSIDE_SIGNING_HAS_TEAM_ID)
    set(_farside_worker_entitlements ${CMAKE_CURRENT_SOURCE_DIR}/worker-validated.entitlements)
else()
    set(_farside_worker_entitlements ${CMAKE_CURRENT_SOURCE_DIR}/worker.entitlements)
endif()
add_custom_command(TARGET farside-worker POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E make_directory $<TARGET_BUNDLE_CONTENT_DIR:farside-worker>/Resources
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/worker-qt.conf $<TARGET_BUNDLE_CONTENT_DIR:farside-worker>/Resources/qt.conf
    COMMAND /bin/bash ${_farside_bundle} --dest $<TARGET_BUNDLE_CONTENT_DIR:farside-worker>/Frameworks
            --rpath @executable_path/../Frameworks ${_farside_bundle_sign} $<TARGET_FILE:farside-worker>
    COMMAND codesign ${_farside_sign} --identifier io.github.westers.farside.worker --options runtime
            --entitlements ${_farside_worker_entitlements} $<TARGET_BUNDLE_DIR:farside-worker>
    VERBATIM)
# The broker: identity and identifier only. No hardened runtime and no entitlements (a root process with
# disable-library-validation would be the risk spec 5 rules out). Its libraries are its own copies in bin/Frameworks.
add_custom_command(TARGET farside-console-host POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy ${CMAKE_CURRENT_SOURCE_DIR}/console-host-qt.conf $<TARGET_FILE_DIR:farside-console-host>/qt.conf
    COMMAND /bin/bash ${_farside_bundle} --dest $<TARGET_FILE_DIR:farside-console-host>/Frameworks
            --rpath @executable_path/Frameworks ${_farside_bundle_sign} $<TARGET_FILE:farside-console-host>
    COMMAND codesign ${_farside_sign} --identifier io.github.westers.farside.console-host $<TARGET_FILE:farside-console-host>
    VERBATIM)
