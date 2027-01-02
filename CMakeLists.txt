cmake_minimum_required(VERSION 3.21)
project(AIUsageMonitor VERSION 0.5.19 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_INCLUDE_CURRENT_DIR ON)

include(GNUInstallDirs)
include(CTest)
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    set(CMAKE_INSTALL_PREFIX "/usr" CACHE PATH "Install prefix" FORCE)
endif()

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core DBus Gui Network Qml Quick QuickControls2 Sql Svg Test Widgets)
qt_standard_project_setup(REQUIRES 6.5)

add_library(aium_core STATIC
    src/core/model.cpp
    src/core/provider.cpp
    src/core/settings.cpp
    src/core/secretstore.cpp
    src/core/httpclient.cpp
    src/core/codexauth.cpp
    src/core/historystore.cpp
    src/core/notifications.cpp
    src/core/i18n.cpp
    src/core/core_i18n.qrc
    src/core/monitor.cpp
    src/core/detection.cpp
    src/core/urlpolicy.cpp
    src/providers/providers.h
    src/providers/helpers.h
    src/providers/localstats.h
    src/providers/localstats.cpp
    src/providers/opencodego.cpp
    src/providers/openrouter.cpp
    src/providers/antigravity.cpp
    src/providers/hermes.cpp
    src/providers/copilot.cpp
    src/providers/codex.cpp
    src/providers/claudecode.cpp
    src/providers/apikeys.cpp
)
target_include_directories(aium_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(aium_core PUBLIC
    Qt6::Core Qt6::DBus Qt6::Network Qt6::Sql)
target_compile_definitions(aium_core PUBLIC AIUM_VERSION="${PROJECT_VERSION}")

qt_add_executable(aium-daemon src/daemon/main.cpp)
target_link_libraries(aium-daemon PRIVATE aium_core)

qt_add_executable(aium-ctl src/ctl/main.cpp)
target_link_libraries(aium-ctl PRIVATE aium_core)

set(AIUM_QML_FILES
    src/app/qml/Main.qml
    src/app/qml/UsageView.qml
    src/app/qml/ProviderRow.qml
    src/app/qml/ProviderDetail.qml
    src/app/qml/SubscriptionsView.qml
    src/app/qml/HistoryView.qml
    src/app/qml/SettingsView.qml
    src/app/qml/WizardView.qml
    src/app/qml/Components.qml
    src/app/qml/PrimaryButton.qml
    src/app/qml/helpers.js
    src/app/qml/limitnames.js
    src/app/qml/subscriptions.js
)
set(AIUM_ICON_FILES
    assets/icons/ai-usage-monitor.svg
    assets/icons/ai-usage-monitor-symbolic.svg
    i18n/en.json
    i18n/pl.json
)
qt_add_executable(aium-app
    src/app/main.cpp
    src/app/appcontroller.cpp
)
target_link_libraries(aium-app PRIVATE
    aium_core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg Qt6::Widgets)
qt_add_resources(aium-app "aium_app_resources"
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}"
    FILES ${AIUM_QML_FILES} ${AIUM_ICON_FILES}
)

install(TARGETS aium-daemon aium-ctl aium-app
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(PROGRAMS scripts/aium-ctl-wrapper.sh
    DESTINATION ${CMAKE_INSTALL_BINDIR}
    RENAME aium-ctl-plasma)
install(FILES data/ai-usage-monitor.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES assets/icons/ai-usage-monitor.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES assets/icons/ai-usage-monitor-symbolic.svg
    DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/symbolic/apps)
install(DIRECTORY plasma-applet/package/
    DESTINATION ${CMAKE_INSTALL_DATADIR}/plasma/plasmoids/io.github.atom66.aiusagemonitor)
install(FILES data/io.github.atom66.AIUsageMonitor.service
    DESTINATION ${CMAKE_INSTALL_DATADIR}/dbus-1/services)
install(FILES data/ai-usage-monitor-daemon.service
    DESTINATION ${CMAKE_INSTALL_DATADIR}/systemd/user)
install(FILES data/ai-usage-monitor-autostart.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/ai-usage-monitor)

install(FILES i18n/en.json i18n/pl.json
    DESTINATION ${CMAKE_INSTALL_DATADIR}/ai-usage-monitor/i18n)

if(BUILD_TESTING)
    add_subdirectory(tests)
endif()

set(AIUM_DOC_INSTALL_DIR "share/doc/ai-usage-monitor")
install(FILES README.md README.pl.md CHANGELOG.md LICENSE
    DESTINATION ${AIUM_DOC_INSTALL_DIR})

set(CPACK_PACKAGE_NAME "ai-usage-monitor")
set(CPACK_PACKAGE_VENDOR "Atom-66")
set(CPACK_PACKAGE_CONTACT "Atom-66 <wojtekkrawiec66@gmail.com>")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native Linux/KDE Plasma 6 monitor for AI subscriptions, quotas and usage")
set(CPACK_PACKAGE_DESCRIPTION_FILE "${CMAKE_CURRENT_SOURCE_DIR}/data/description.txt")
set(CPACK_RESOURCE_FILE_LICENSE "${CMAKE_CURRENT_SOURCE_DIR}/LICENSE")
set(CPACK_PACKAGE_HOMEPAGE_URL "https://github.com/Atom-66/AI-Usage-Monitor")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_STRIP_FILES ON)
set(CPACK_DEBIAN_PACKAGE_SECTION "utils")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS OFF)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "libc6 (>= 2.34), libstdc++6, libqt6core6 | libqt6core6t64, libqt6dbus6 | libqt6dbus6t64, libqt6network6 | libqt6network6t64, libqt6sql6 | libqt6sql6t64, libqt6sql6-sqlite | libqt6sql6-sqlite, libqt6gui6 | libqt6gui6t64, libqt6qml6 | libqt6qml6t64, libqt6quick6 | libqt6quick6t64, libqt6quickcontrols2-6, libqt6svg6 | libqt6svg6t64, libqt6widgets6 | libqt6widgets6t64")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "kwallet6, plasma-workspace")
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_RPM_PACKAGE_LICENSE "GPL-3.0-or-later")
set(CPACK_RPM_PACKAGE_GROUP "Applications/System")
set(CPACK_RPM_PACKAGE_REQUIRES "qt6-qtbase, qt6-qtdeclarative, qt6-qtsvg, qt6-qtquickcontrols2")
set(CPACK_GENERATOR "DEB;RPM;TGZ")
include(CPack)