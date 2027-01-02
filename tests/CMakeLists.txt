find_package(Qt6 6.5 REQUIRED COMPONENTS Test Sql)

get_filename_component(QT6_PREFIX "${Qt6_DIR}/../../.." ABSOLUTE)
set(AIUM_TEST_ENV "QT_PLUGIN_PATH=${QT6_PREFIX}/plugins;QML2_IMPORT_PATH=${QT6_PREFIX}/qml;AIUM_ALLOW_MEMORY_SECRETS=1")

function(aium_add_test name source)
    add_executable(${name} ${source})
    target_link_libraries(${name} PRIVATE aium_core Qt6::Test)
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV}")
endfunction()

aium_add_test(test_model test_model.cpp)
aium_add_test(test_providers test_providers.cpp)
aium_add_test(test_history test_history.cpp)
aium_add_test(test_monitor test_monitor.cpp)
aium_add_test(test_codexauth test_codexauth.cpp)
aium_add_test(test_httpclient test_httpclient.cpp)

# Date/timezone independence: run the boundary-sensitive suites in two fixed zones so a
# UTC-only or local-time assumption cannot hide behind the host clock.
add_test(NAME test_history_tz_warsaw COMMAND test_history
    limitRangeStartsAtLocalMidnight weeklyResetProducesForecastFromCurrentPeriodOnly
    monthlyResetProducesForecastFromCurrentPeriodOnly downsampleKeepsLastPoint)
set_tests_properties(test_history_tz_warsaw PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV};TZ=Europe/Warsaw")
add_test(NAME test_history_tz_new_york COMMAND test_history
    limitRangeStartsAtLocalMidnight weeklyResetProducesForecastFromCurrentPeriodOnly
    monthlyResetProducesForecastFromCurrentPeriodOnly downsampleKeepsLastPoint)
set_tests_properties(test_history_tz_new_york PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV};TZ=America/New_York")
add_test(NAME test_providers_tz_warsaw COMMAND test_providers
    openAiCosts openAiCostsMonthBoundaries openAiCostsEarlyMonthRegression openAiCostsWeekBoundary
    parseIsoNaiveTimestampUsesLocalZone)
set_tests_properties(test_providers_tz_warsaw PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV};TZ=Europe/Warsaw")
add_test(NAME test_providers_tz_new_york COMMAND test_providers
    openAiCosts openAiCostsMonthBoundaries openAiCostsEarlyMonthRegression openAiCostsWeekBoundary
    parseIsoNaiveTimestampUsesLocalZone)
set_tests_properties(test_providers_tz_new_york PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV};TZ=America/New_York")

add_executable(test_localtime test_localtime.cpp)
target_link_libraries(test_localtime PRIVATE Qt6::Test Qt6::Qml)
target_compile_definitions(test_localtime PRIVATE AIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_test(NAME test_localtime COMMAND test_localtime)
set_tests_properties(test_localtime PROPERTIES ENVIRONMENT "TZ=Europe/Warsaw")

add_executable(aium_slow_daemon slow_daemon.cpp)
target_link_libraries(aium_slow_daemon PRIVATE Qt6::Core Qt6::DBus)

add_executable(test_loginflow test_loginflow.cpp test_loginflow.h urlcatcher.h ../src/app/appcontroller.cpp)
target_link_libraries(test_loginflow PRIVATE aium_core Qt6::Test Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg Qt6::Widgets)
target_include_directories(test_loginflow PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
target_compile_definitions(test_loginflow PRIVATE QT_WIDGETS_LIB AIUM_SOURCE_DIR="${CMAKE_SOURCE_DIR}" AIUM_SLOW_DAEMON_PATH="$<TARGET_FILE:aium_slow_daemon>")
add_dependencies(test_loginflow aium_slow_daemon)
qt_add_resources(test_loginflow "test_loginflow_resources"
    PREFIX "/"
    BASE "${CMAKE_SOURCE_DIR}"
    FILES ${CMAKE_SOURCE_DIR}/i18n/en.json ${CMAKE_SOURCE_DIR}/i18n/pl.json
)
add_test(NAME test_loginflow COMMAND test_loginflow)
set_tests_properties(test_loginflow PROPERTIES ENVIRONMENT "${AIUM_TEST_ENV};QT_QPA_PLATFORM=offscreen")

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME test_applet_qml
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_applet.py ${CMAKE_SOURCE_DIR})
    add_test(NAME test_i18n
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_i18n.py ${CMAKE_SOURCE_DIR})
    add_test(NAME test_versions
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_versions.py ${CMAKE_SOURCE_DIR})
    add_test(NAME test_packaging
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_packaging.py)
    add_test(NAME test_ctl
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/test_ctl.py $<TARGET_FILE:aium-ctl>)
endif()
