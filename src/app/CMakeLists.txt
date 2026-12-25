# `panbooru_app`: the controllers, models and the `Panbooru` QML module, as a static library that
# the executable and the tests both link. `panbooru` is only main.cpp.
# C++ sources (*.cpp/*.h here) and every file under qml/ and icons/ are picked up automatically.
# A QML file is registered under its base name, so names must be unique across qml/ subfolders.
# QML singletons: list them in PANBOORU_QML_SINGLETONS (paths relative to this directory).
file(GLOB PANBOORU_APP_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
list(REMOVE_ITEM PANBOORU_APP_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/main.cpp)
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

qt_add_library(panbooru_app STATIC ${PANBOORU_APP_SOURCES})
# TrackpadFingers reads trackpad touches through AppKit on macOS (trackpadfingers_mac.mm).
# Compiled by the C++ compiler in Objective-C++ mode rather than as a separate OBJCXX language,
# whose compiler detection can disagree with an existing build directory's C++ one (SDK paths).
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    # reducedmotion_mac.mm reads the system's reduce-motion setting the same way.
    target_sources(panbooru_app PRIVATE apphidden_mac.mm trackpadfingers_mac.mm reducedmotion_mac.mm)
    set_source_files_properties(apphidden_mac.mm trackpadfingers_mac.mm reducedmotion_mac.mm PROPERTIES
        LANGUAGE CXX COMPILE_OPTIONS "-xobjective-c++;-fobjc-arc")
    # IOKit: displaywake.cpp.
    target_link_libraries(panbooru_app PRIVATE "-framework AppKit" "-framework IOKit")
endif()

qt_add_qml_module(panbooru_app
    URI Panbooru
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/Panbooru
    VERSION 1.0
    QML_FILES ${PANBOORU_QML_FILES}
    RESOURCES ${PANBOORU_ASSETS}
)

# Browser userscripts, copied from Settings (ShortcutsController::copyUserscript).
qt_add_resources(panbooru_app "panbooru_userscripts" PREFIX "/" FILES userscripts/gelbooru-edit.user.js)

# The flat app icon: the sidebar's logo, and the window icon on Linux (main.cpp).
qt_add_resources(panbooru_app "panbooru_logo" PREFIX "/" BASE ${PROJECT_SOURCE_DIR}/packaging/icon
    FILES ${PROJECT_SOURCE_DIR}/packaging/icon/panbooru.svg)

target_include_directories(panbooru_app PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(panbooru_app PUBLIC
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
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # displaywake.cpp, on Linux.
    target_link_libraries(panbooru_app PRIVATE Qt6::DBus)
endif()

qt_add_executable(panbooru main.cpp)
target_link_libraries(panbooru PRIVATE panbooru_app panbooru_appplugin)
set_target_properties(panbooru PROPERTIES
    MACOSX_BUNDLE ON
    WIN32_EXECUTABLE ON
)
if(ANDROID)
    set_target_properties(panbooru PROPERTIES
        QT_ANDROID_PACKAGE_NAME org.panbooru.app
        QT_ANDROID_APP_NAME Panbooru
        QT_ANDROID_APP_ICON "@mipmap/ic_launcher"
        QT_ANDROID_VERSION_NAME ${PROJECT_VERSION}
        # Java sources (android/src): SecretVault backs the secret store with the Android Keystore.
        QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/android
    )
    # Android has no system OpenSSL for Qt to load: bundle KDAB's prebuilt libraries
    # (https://github.com/KDAB/android_openssl), or every HTTPS request fails.
    set(PANBOORU_ANDROID_OPENSSL "" CACHE PATH "Checkout of KDAB/android_openssl")
    if(EXISTS "${PANBOORU_ANDROID_OPENSSL}/android_openssl.cmake")
        include("${PANBOORU_ANDROID_OPENSSL}/android_openssl.cmake")
        add_android_openssl_libraries(panbooru)
    else()
        message(WARNING "PANBOORU_ANDROID_OPENSSL does not point at a KDAB/android_openssl checkout; "
                        "the APK will have no TLS and HTTPS requests will fail.")
    endif()
endif()

# App icon. macOS: packaging/icon/Panbooru.icon (edit it in Icon Composer) compiled to Assets.car
# plus an .icns for older systems. That needs Xcode 26's actool; without it the bundle gets only
# the committed .icns, which actool made from the same file. Linux: the flat SVG as the window icon
# (the launcher's copy is installed by the top-level CMakeLists.txt).
set(PANBOORU_ICON_DIR ${PROJECT_SOURCE_DIR}/packaging/icon)
if(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    execute_process(COMMAND xcrun actool --version
        OUTPUT_VARIABLE _panbooru_actool ERROR_QUIET)
    string(REGEX MATCH "short-bundle-version</key>[^<]*<string>([0-9.]+)" _panbooru_match "${_panbooru_actool}")
    if(_panbooru_match AND CMAKE_MATCH_1 VERSION_GREATER_EQUAL 26)
        set(_panbooru_icon_out ${CMAKE_CURRENT_BINARY_DIR}/icon)
        set(_panbooru_icon_files ${_panbooru_icon_out}/Assets.car ${_panbooru_icon_out}/Panbooru.icns)
        file(MAKE_DIRECTORY ${_panbooru_icon_out})
        file(GLOB_RECURSE _panbooru_icon_sources CONFIGURE_DEPENDS ${PANBOORU_ICON_DIR}/Panbooru.icon/*)
        add_custom_command(OUTPUT ${_panbooru_icon_files}
            COMMAND xcrun actool ${PANBOORU_ICON_DIR}/Panbooru.icon --compile ${_panbooru_icon_out}
                    --app-icon Panbooru --platform macosx --minimum-deployment-target 13.0
                    --output-partial-info-plist ${_panbooru_icon_out}/partial.plist
                    --output-format human-readable-text --errors --warnings
            DEPENDS ${_panbooru_icon_sources}
            COMMENT "Compiling the app icon"
            VERBATIM)
    else()
        set(_panbooru_icon_files ${PANBOORU_ICON_DIR}/Panbooru.icns)
    endif()
    target_sources(panbooru PRIVATE ${_panbooru_icon_files})
    set_source_files_properties(${_panbooru_icon_files} PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
    set_target_properties(panbooru PROPERTIES
        # Spotlight skips folders named *.noindex (and ignores .metadata_never_index), so searching
        # for Panbooru finds the installed app and not one more copy per build folder.
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/bundle.noindex
        MACOSX_BUNDLE_INFO_PLIST ${PROJECT_SOURCE_DIR}/packaging/macos/Info.plist.in
        MACOSX_BUNDLE_ICON_FILE Panbooru
        # A changed icon relinks, so the signing step below seals the new one.
        LINK_DEPENDS "${_panbooru_icon_files}")
    # macOS caches an app's icon by the date of the .app folder, which a rebuild leaves alone.
    add_custom_command(TARGET panbooru POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E touch "$<TARGET_BUNDLE_DIR:panbooru>"
        VERBATIM)
elseif(UNIX AND NOT ANDROID)
    target_compile_definitions(panbooru PRIVATE PANBOORU_WINDOW_ICON)
endif()

# Shaders for the UI kit (squircle clip, icon tint, slashed icon). Compiled to .qsb at build time.
qt_add_shaders(panbooru_app "shaders"
    PREFIX "/shaders"
    BASE shaders
    FILES
        shaders/squircle.vert
        shaders/squircle.frag
        shaders/tint.vert
        shaders/tint.frag
        shaders/slashed.frag
)

# macOS keychain "Always Allow" is bound to the app's code signature. The default ad-hoc signature
# changes on every build, so the keychain prompt returns each launch. A stable signing identity makes
# the grant stick across rebuilds and build dirs. "auto" (the default) picks the first valid
# "Apple Development" identity in the keychain; name another one (e.g. a self-signed "Panbooru Dev"
# certificate) or set it to "" to keep the ad-hoc signature:
#   cmake --preset dev -DPANBOORU_CODESIGN_IDENTITY="Panbooru Dev"
if(APPLE)
    set(PANBOORU_CODESIGN_IDENTITY "auto" CACHE STRING "macOS codesign identity for dev builds (keeps keychain access across rebuilds); auto, a name/hash, or empty")
    set(_panbooru_sign_identity "${PANBOORU_CODESIGN_IDENTITY}")
    if(_panbooru_sign_identity STREQUAL "auto")
        set(_panbooru_sign_identity "")
        execute_process(COMMAND security find-identity -v -p codesigning
            OUTPUT_VARIABLE _panbooru_identities ERROR_QUIET)
        # Sign by SHA-1 hash: names can be ambiguous when a certificate was renewed.
        string(REGEX MATCH "([0-9A-F]+) \"Apple Development:" _panbooru_match "${_panbooru_identities}")
        if(_panbooru_match)
            set(_panbooru_sign_identity "${CMAKE_MATCH_1}")
            message(STATUS "panbooru: signing with Apple Development identity ${CMAKE_MATCH_1}")
        endif()
    endif()
    if(_panbooru_sign_identity)
        set(PANBOORU_CODESIGN_IDENTITY "${_panbooru_sign_identity}")
        add_custom_command(TARGET panbooru POST_BUILD
            COMMAND codesign --force --sign "${PANBOORU_CODESIGN_IDENTITY}"
                    --identifier org.panbooru.app "$<TARGET_BUNDLE_DIR:panbooru>"
            COMMENT "Signing panbooru with '${PANBOORU_CODESIGN_IDENTITY}'"
            VERBATIM)
    endif()
endif()

# Dev only: debug builds load QML from the source tree and take reload/quit commands from
# build/<preset>/dev-reload/ (src/app/devreload.h, tools/dev/reload). Not on Android, where the
# app cannot see the host's source tree.
if(NOT ANDROID)
    target_compile_definitions(panbooru_app PUBLIC
        $<$<CONFIG:Debug>:PANBOORU_DEV_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}">
        $<$<CONFIG:Debug>:PANBOORU_DEV_RELOAD_DIR="${CMAKE_BINARY_DIR}/dev-reload">
    )
    # Dev only: a build from a linked git worktree (its .git is a file, not a folder) is labelled
    # with the worktree's folder name, so apps from several worktrees running side by side can be
    # told apart: window title, Dock icon (main.cpp) and the macOS app name (menu bar, Dock).
    if(CMAKE_BUILD_TYPE STREQUAL "Debug" AND NOT IS_DIRECTORY "${PROJECT_SOURCE_DIR}/.git"
       AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        get_filename_component(PANBOORU_DEV_LABEL "${PROJECT_SOURCE_DIR}" NAME)
        target_compile_definitions(panbooru PRIVATE PANBOORU_DEV_LABEL="${PANBOORU_DEV_LABEL}")
        set_target_properties(panbooru PROPERTIES
            MACOSX_BUNDLE_BUNDLE_NAME "Panbooru ${PANBOORU_DEV_LABEL}")
    endif()
endif()
