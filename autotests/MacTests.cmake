# SPDX-FileCopyrightText: 2026 Steve Westers
# SPDX-License-Identifier: BSD-2-Clause
# The tests built on macOS. Everything else in CMakeLists.txt needs Linux (--wrap, PipeWire, logind, D-Bus).

# Not built on macOS: DeviceControlTest asserts the Linux camera-bridge repair text (v4l2loopback-dkms) and
# ServerConnectionAdmissionTest binds 127.0.0.2-4, which macOS lo0 lacks without sudo.
function(krdp_mac_test name)
    cmake_parse_arguments(T "" "" "SOURCES;LINK" ${ARGN})
    add_executable(${name} ${name}.cpp ${T_SOURCES})
    target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_SOURCE_DIR}/server ${CMAKE_SOURCE_DIR}/server/mac ${CMAKE_BINARY_DIR}/src)
    target_include_directories(${name} SYSTEM PRIVATE ${FreeRDP_INCLUDE_DIR} ${WinPR_INCLUDE_DIR})
    target_link_libraries(${name} PRIVATE Qt6::Test Qt6::Core ${T_LINK})
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES TIMEOUT 180)
endfunction()

foreach(name ClientQualityTest AdaptiveQualityTest CodecPolicyTest CodecSelectionTest PamConversationTest SessionCloseGateTest
        ConsoleHandoffTest EncoderSelectionTest LinkEvidenceTest SlowLinkReplayTest PlatformPrimitivesTest)
    krdp_mac_test(${name})
endforeach()
foreach(name KrdpctlV2Test CodecRequestTest VideoCodecHostTest VideoStreamCodecTest StatsRequestTest MediaEndpointsTest)
    krdp_mac_test(${name} LINK KRdp)
endforeach()
krdp_mac_test(LayoutControlTest SOURCES ${CMAKE_SOURCE_DIR}/src/LayoutControl.cpp)
krdp_mac_test(SafeThreadTest SOURCES ${CMAKE_SOURCE_DIR}/src/SafeThread.cpp)
set_source_files_properties(${CMAKE_SOURCE_DIR}/src/SafeThread.cpp PROPERTIES COMPILE_OPTIONS -fexceptions)
krdp_mac_test(PasswordScrubTest LINK freerdp winpr)
krdp_mac_test(PreAuthChannelGateTest LINK KRdp freerdp winpr)
krdp_mac_test(ConnectionAdmissionTest LINK Qt6::Network)
krdp_mac_test(LoginWindowAllowListTest)
krdp_mac_test(ConsoleWorkerWireTest LINK Qt6::Gui)
krdp_mac_test(ConsoleInputStateTest LINK Qt6::Gui)
krdp_mac_test(BrokerControlRecordsTest LINK Qt6::Gui KRdp)
krdp_mac_test(BrokerStartupChecksTest LINK KRdpHostTls Qt6::Network OpenSSL::Crypto)
krdp_mac_test(BrokerAuthenticationTest LINK KRdpBrokerAuthentication)
krdp_mac_test(ServerCertificateTest LINK KRdpServerCertificate freerdp winpr)
krdp_mac_test(ConsoleWorkerEndpointTest LINK KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(WorkerSocketBindingTest LINK KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(LinkStatisticsTest LINK KRdp Qt6::Network)

# A real libfreerdp client against the real Server on 127.0.0.1: TLS, channels (drdynvc), video, cursor.
if(NOT TARGET krdpctl-probe)
    message(FATAL_ERROR "krdpctl-probe is not a target: the loopback tests (RdpPreAuthLoopbackTest, VideoFlowLoopbackTest, CursorLoopbackTest) would be dropped silently")
endif()
if(TARGET krdpctl-probe)
    foreach(name RdpPreAuthLoopbackTest VideoFlowLoopbackTest CursorLoopbackTest)
        krdp_mac_test(${name} LINK KRdpWorkerEndpoint KRdp Qt6::Gui Qt6::Network)
        target_compile_definitions(${name} PRIVATE KRDPCTL_PROBE="$<TARGET_FILE:krdpctl-probe>")
        add_dependencies(${name} krdpctl-probe)
    endforeach()
    # The same real FreeRDP TLS handshake (server and client) with the pins the root processes run under.
    add_test(NAME RdpPreAuthLoopbackPinnedTest COMMAND RdpPreAuthLoopbackTest)
    set_tests_properties(RdpPreAuthLoopbackPinnedTest PROPERTIES TIMEOUT 180
        ENVIRONMENT "OPENSSL_CONF=/dev/null;OPENSSL_MODULES=/var/empty;OPENSSL_ENGINES=/var/empty")
endif()

krdp_mac_test(MacPeerCodeCheckTest LINK KRdpMacHost)
# Not a bundle: a static check of a bundle also validates its (unsealed) Info.plist and fails, status -67056.
set_target_properties(MacPeerCodeCheckTest PROPERTIES MACOSX_BUNDLE OFF)
krdp_mac_test(MacWorkerGateTest LINK KRdpMacHost KRdpMacWorker Qt6::Gui Qt6::Network)

krdp_mac_test(MacPeerCodeCheckHardenedTest LINK KRdpMacHost)
set_target_properties(MacPeerCodeCheckHardenedTest PROPERTIES MACOSX_BUNDLE OFF)
add_custom_command(TARGET MacPeerCodeCheckHardenedTest POST_BUILD
    COMMAND codesign -f -s - -o runtime --entitlements ${CMAKE_CURRENT_SOURCE_DIR}/mac-hardened-test.entitlements $<TARGET_FILE:MacPeerCodeCheckHardenedTest>
    VERBATIM)
krdp_mac_test(MacPeerCodeCheckIdentityTest LINK KRdpMacHost)

krdp_mac_test(MacConsoleSeatTest LINK KRdpMacHost)

krdp_mac_test(MacVtEncoderTest LINK KRdpMacWorker)

krdp_mac_test(MacCaptureSupervisorTest LINK KRdpMacWorker Qt6::Gui)
krdp_mac_test(MacCaptureErrorClassTest)

krdp_mac_test(MacPermissionsTest LINK KRdpMacWorker)

krdp_mac_test(MacOwnerGateTest LINK KRdpMacWorker)

krdp_mac_test(MacWorkerTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)

# The Mac seam wired together: real ConsoleHostController + MacWorkerGate + MacWorker over a real socket (stub signature check).
krdp_mac_test(MacWorkerSeamTest LINK KRdpConsoleHost KRdpMacHost KRdpMacWorker KRdpWorkerEndpoint KRdp Qt6::Gui Qt6::Network)


# macOS input (2b-ii). The pure tests compile their sources directly; the SDK test compares MacKeyCodes.def with Carbon.
krdp_mac_test(MacKeymapTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp LINK freerdp winpr)
krdp_mac_test(MacKeyCodesSdkTest LINK "-framework Carbon" "-framework ApplicationServices" "-framework IOKit")
krdp_mac_test(MacInputPlannerTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp LINK Qt6::Gui)
krdp_mac_test(MacPlannedInputSinkTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/MacKeymap.cpp ${CMAKE_SOURCE_DIR}/server/mac/InputPlanner.cpp ${CMAKE_SOURCE_DIR}/server/mac/PlannedInputSink.cpp LINK Qt6::Gui)
krdp_mac_test(MacCGEventMappingTest LINK "-framework CoreGraphics")
krdp_mac_test(MacInputEnvironmentTest LINK KRdpMacInput)
krdp_mac_test(MacWorkerPermissionWatchTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(MacInputSourceChoiceTest LINK Qt6::Core)
krdp_mac_test(MacPermissionsLogicTest LINK Qt6::Core)
krdp_mac_test(MacWorkerInputTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
krdp_mac_test(MacWorkerWakeLockTest LINK KRdpMacWorker KRdpWorkerEndpoint Qt6::Gui Qt6::Network)
# macOS wake and lock (plan 3).
krdp_mac_test(MacFileSessionMarkerTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/FileSessionMarker.cpp)
krdp_mac_test(MacSessionGuardTest SOURCES ${CMAKE_SOURCE_DIR}/server/mac/SessionGuard.cpp)
krdp_mac_test(MacSessionLockStateTest)
krdp_mac_test(MacCursorConvertTest LINK Qt6::Gui)
krdp_mac_test(MacCursorFeedTest LINK Qt6::Gui)
# Calls the real window-server and AppKit cursor readers once; moves nothing.
krdp_mac_test(MacCursorReaderTest LINK KRdpMacCursor Qt6::Gui)
krdp_mac_test(MacConsoleSessionEntryTest)
krdp_mac_test(MacLoginWindowInputTest LINK Qt6::Gui)
krdp_mac_test(MacLoginWindowInputLoopTest LINK Qt6::Gui)
krdp_mac_test(MacLoginWindowPosterTest LINK Qt6::Gui)
krdp_mac_test(MacPrivilegeDropTest)
# The OpenSSL pins of the root processes (QtPluginPin.h): a TLS handshake with the pins and with hostile OPENSSL_* values set first.
krdp_mac_test(MacOpenSslPinTest LINK OpenSSL::SSL OpenSSL::Crypto)
krdp_mac_test(MacSystemTest LINK KRdpMacSystem)

# Plan B task 10 (Amendment 1): the root-run binaries are self-contained (no library, rpath or link outside the bundle and the system folders).
find_program(BASH_EXECUTABLE bash)
if(BASH_EXECUTABLE)
    # The services script test also runs here: plutil lints the three rendered plists for real.
    add_test(NAME MacServicesScriptTest COMMAND ${BASH_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/MacServicesScriptTest.sh ${CMAKE_SOURCE_DIR}/scripts/mac/farside-services.sh ${CMAKE_SOURCE_DIR}/scripts/mac/farside-bundle.sh)
    set_tests_properties(MacServicesScriptTest PROPERTIES TIMEOUT 300)   # about 50 scripted installs, each of them a few hundred forks
    add_test(NAME MacBundlerScriptTest COMMAND ${BASH_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/MacBundlerScriptTest.sh ${CMAKE_SOURCE_DIR}/scripts/mac/farside-bundle.sh)
    set_tests_properties(MacBundlerScriptTest PROPERTIES TIMEOUT 60)
    add_test(NAME MacBundleSelfContainedTest COMMAND ${BASH_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/MacBundleSelfContainedTest.sh $<TARGET_FILE_DIR:farside-console-host> ${CMAKE_SOURCE_DIR}/scripts/mac/farside-services.sh)
    set_tests_properties(MacBundleSelfContainedTest PROPERTIES TIMEOUT 120)
endif()
