# App-layer controllers (src/app, QtCore + QtQml only) that a test compiles in directly:
# set PANBOORU_TEST_APP_SOURCES_<name> to file names under src/app (.cpp and their .h).
set(PANBOORU_TEST_APP_SOURCES_taskcontrollers
    backendaccess.cpp backendaccess.h jobsmodel.cpp jobsmodel.h importscontroller.cpp
    importscontroller.h settingscontroller.cpp settingscontroller.h tasklogic.cpp tasklogic.h)

# Every tests/tst_<name>.cpp becomes one Qt Test executable and one ctest entry named <name>.
include(library-controllers.cmake)
file(GLOB PANBOORU_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp)
foreach(source IN LISTS PANBOORU_TESTS)
    get_filename_component(target ${source} NAME_WE)
    string(REGEX REPLACE "^tst_" "" name ${target})
    qt_add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE panbooru_core panbooru_store panbooru_backend panbooru_library_controllers Qt6::Test)
    if(DEFINED PANBOORU_TEST_APP_SOURCES_${name})
        foreach(app_file IN LISTS PANBOORU_TEST_APP_SOURCES_${name})
            target_sources(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src/app/${app_file})
        endforeach()
        target_link_libraries(${target} PRIVATE Qt6::Qml)
        target_include_directories(${target} PRIVATE ${CMAKE_SOURCE_DIR}/src/app)
        set_target_properties(${target} PROPERTIES AUTOMOC ON)
    endif()
    target_compile_definitions(${target} PRIVATE
        VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
    add_test(NAME ${name} COMMAND ${target})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
endforeach()

# Tests of src/app controllers compile the controller sources directly (the app is an executable).
if(TARGET tst_sourcecontroller)
    target_sources(tst_sourcecontroller PRIVATE
        ${CMAKE_SOURCE_DIR}/src/app/sourcecontroller.cpp
        ${CMAKE_SOURCE_DIR}/src/app/backendaccess.cpp)
    target_include_directories(tst_sourcecontroller PRIVATE ${CMAKE_SOURCE_DIR}/src/app ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(tst_sourcecontroller PRIVATE Qt6::Qml)
endif()
