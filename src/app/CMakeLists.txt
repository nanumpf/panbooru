# The executable and the `Panbooru` QML module.
# C++ sources (*.cpp/*.h here) and every file under qml/ and icons/ are picked up automatically.
# A QML file is registered under its base name, so names must be unique across qml/ subfolders.
# QML singletons: list them in PANBOORU_QML_SINGLETONS (paths relative to this directory).
file(GLOB PANBOORU_APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
file(GLOB_RECURSE PANBOORU_QML_ABS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/qml/*.qml)
file(GLOB_RECURSE PANBOORU_ASSETS_ABS CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/icons/*.svg)

set(PANBOORU_QML_SINGLETONS
    qml/Theme.qml
    qml/Router.qml
    qml/components/Toasts.qml
    qml/collections/CollectionData.qml
    qml/shell/Layers.qml
    qml/shell/Library.qml
    qml/shell/Shell.qml
    qml/explore/Favorites.qml
    qml/explore/QuickAlbum.qml
)

set(PANBOORU_QML_FILES)
foreach(file IN LISTS PANBOORU_QML_ABS)
    file(RELATIVE_PATH rel ${CMAKE_CURRENT_SOURCE_DIR} ${file})
    list(APPEND PANBOORU_QML_FILES ${rel})
endforeach()
set(PANBOORU_ASSETS)
foreach(file IN LISTS PANBOORU_ASSETS_ABS)
    file(RELATIVE_PATH rel ${CMAKE_CURRENT_SOURCE_DIR} ${file})
    list(APPEND PANBOORU_ASSETS ${rel})
endforeach()
set_source_files_properties(${PANBOORU_QML_SINGLETONS} PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_executable(panbooru-qt ${PANBOORU_APP_SOURCES})

qt_add_qml_module(panbooru-qt
    URI Panbooru
    VERSION 1.0
    QML_FILES ${PANBOORU_QML_FILES}
    RESOURCES ${PANBOORU_ASSETS}
)

target_link_libraries(panbooru-qt PRIVATE
    panbooru_core
   
    panbooru_store
    panbooru_backend
    Qt6::Sql
    Qt6::Gui
    Qt6::Qml
    Qt6::Quick
    Qt6::QuickControls2
    Qt6::Network
    Qt6::Multimedia
    Qt6::Svg
)

set_target_properties(panbooru-qt PROPERTIES
    MACOSX_BUNDLE ON
    WIN32_EXECUTABLE ON
)

# Shaders for the UI kit (squircle clip, icon tint). Compiled to .qsb at build time.
qt_add_shaders(panbooru-qt "shaders"
    PREFIX "/shaders"
    BASE shaders
    FILES
        shaders/squircle.vert
        shaders/squircle.frag
        shaders/tint.vert
        shaders/tint.frag
)

# macOS keychain "Always Allow" is bound to the app's code signature. The default ad-hoc signature
# changes on every build, so the keychain prompt returns each launch. Set a stable signing identity
# (e.g. a self-signed "Code Signing" certificate) to make the grant stick:
#   cmake --preset dev -DPANBOORU_CODESIGN_IDENTITY="Panbooru Dev"
if(APPLE)
    set(PANBOORU_CODESIGN_IDENTITY "" CACHE STRING "macOS codesign identity for dev builds (keeps keychain access across rebuilds)")
    if(PANBOORU_CODESIGN_IDENTITY)
        add_custom_command(TARGET panbooru-qt POST_BUILD
            COMMAND codesign --force --sign "${PANBOORU_CODESIGN_IDENTITY}"
                    --identifier org.panbooru.qt "$<TARGET_BUNDLE_DIR:panbooru-qt>"
            COMMENT "Signing panbooru-qt with '${PANBOORU_CODESIGN_IDENTITY}'"
            VERBATIM)
    endif()
endif()

# Dev only: debug builds load QML from the source tree and take reload/quit commands from
# build/<preset>/dev-reload/ (src/app/devreload.h, tools/dev/reload).
target_compile_definitions(panbooru-qt PRIVATE
    $<$<CONFIG:Debug>:PANBOORU_DEV_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}">
    $<$<CONFIG:Debug>:PANBOORU_DEV_RELOAD_DIR="${CMAKE_BINARY_DIR}/dev-reload">
)
