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

find_package(Python3 COMPONENTS Interpreter QUIET)
if(Python3_Interpreter_FOUND)
    add_test(NAME test_applet_qml
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_applet.py ${CMAKE_SOURCE_DIR})
    add_test(NAME test_i18n
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_i18n.py ${CMAKE_SOURCE_DIR})
    add_test(NAME test_versions
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/check_versions.py ${CMAKE_SOURCE_DIR})
endif()
