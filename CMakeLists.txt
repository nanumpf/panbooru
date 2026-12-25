cmake_minimum_required(VERSION 3.21)
project(panbooru VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Android builds only the app: tests, benchmarks and the desktop tools are left out.
set(PANBOORU_QT_COMPONENTS Core Gui Qml Quick QuickControls2 Network Multimedia Svg ShaderTools Sql)
if(NOT ANDROID)
    list(APPEND PANBOORU_QT_COMPONENTS Test)
endif()
# Keeping the display on during a slideshow (src/app/displaywake.cpp).
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND PANBOORU_QT_COMPONENTS DBus)
endif()
# 6.12: before it, text from an input method or on-screen keyboard does not reach the search field
# (no TextEdit.textEdited), and 6.8 cannot load the pages at all. CI builds with 6.12.0.
find_package(Qt6 6.12 REQUIRED COMPONENTS ${PANBOORU_QT_COMPONENTS})
qt_standard_project_setup(REQUIRES 6.12)

# Warnings for every target. PANBOORU_WERROR (on in the dev preset) turns them into errors.
option(PANBOORU_WERROR "Treat compiler warnings as errors" OFF)
if(MSVC)
    add_compile_options(/W4)
else()
    add_compile_options(-Wall -Wextra -Wpedantic)
endif()
if(PANBOORU_WERROR)
    add_compile_options($<IF:$<CXX_COMPILER_ID:MSVC>,/WX,-Werror>)
endif()

# PANBOORU_SANITIZE=address,undefined builds everything with those sanitizers (the asan preset).
# "thread" only works against a Qt built with ThreadSanitizer.
set(PANBOORU_SANITIZE "" CACHE STRING "Comma-separated -fsanitize= list, empty for none")
if(PANBOORU_SANITIZE)
    add_compile_options(-fsanitize=${PANBOORU_SANITIZE} -fno-omit-frame-pointer)
    add_link_options(-fsanitize=${PANBOORU_SANITIZE})
endif()

add_subdirectory(src/core)
add_subdirectory(src/store)
add_subdirectory(src/backend)
add_subdirectory(src/app)

if(ANDROID)
    return()
endif()

enable_testing()
add_subdirectory(tests)
add_subdirectory(tools/import-legacy)
add_subdirectory(tools/mockups)

# Installation (used by packaging/arch/PKGBUILD and `cmake --install`).
include(GNUInstallDirs)
install(TARGETS panbooru import-legacy
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
    BUNDLE DESTINATION .)
if(NOT APPLE)
    install(FILES packaging/panbooru.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES packaging/icon/panbooru.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
endif()
