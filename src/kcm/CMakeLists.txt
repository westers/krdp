# SPDX-FileCopyrightText: 2024 Akseli Lahtinen <akselmo@akselmo.dev>
#
# SPDX-License-Identifier: BSD-2-Clause

add_definitions(-DTRANSLATION_DOMAIN=\"kcm_farside\")

# The KCM's non-QML logic, as a static library so autotests can link it
# without loading the plugin.
add_library(kcm_krdpserver_core STATIC
    brokerauthenticationsettings.cpp
    brokerservices.cpp
    brokerpreferences.cpp
    brokerhostsettings.cpp
    brokersettingsapply.cpp
)
set_target_properties(kcm_krdpserver_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(kcm_krdpserver_core PRIVATE FARSIDE_AUTHENTICATION_HELPER="${KDE_INSTALL_FULL_LIBEXECDIR}/farside-authentication-helper")
target_compile_definitions(kcm_krdpserver_core PRIVATE FARSIDE_HOST_SETTINGS_HELPER="${KDE_INSTALL_FULL_LIBEXECDIR}/farside-host-settings-helper")
target_include_directories(kcm_krdpserver_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_BINARY_DIR} ${CMAKE_SOURCE_DIR}/server)

target_link_libraries(kcm_krdpserver_core PUBLIC
    Qt::Core
    Qt::DBus
    KF6::ConfigGui
    KF6::CoreAddons
    KF6::I18n
    KRdpServerCertificate
    KRdpBrokerUserSettings
    KRdpBrokerHostAdmin
    KRdpBrokerHostPublicSnapshot
    KRdpBrokerHostRuntime
)

kcmutils_add_qml_kcm(kcm_farside)

ecm_qt_declare_logging_category(kcm_farside
    HEADER krdp_logging.h
    IDENTIFIER KRDP
    CATEGORY_NAME farside.server
    DESCRIPTION "KRdp"
    EXPORT kcm_farside
    DEFAULT_SEVERITY Debug
)

target_sources(kcm_farside PRIVATE
   kcmkrdpserver.cpp
   kcmkrdpserver.h
)

target_link_libraries(kcm_farside PRIVATE
    kcm_krdpserver_core
    Qt::Quick
    Qt::DBus
    Qt::Network
    KF6::CoreAddons
    KF6::KCMUtils
    KF6::KCMUtilsQuick
    KF6::I18n
)

ecm_qt_install_logging_categories(EXPORT kcm_farside DESTINATION ${KDE_INSTALL_LOGGINGCATEGORIESDIR})
