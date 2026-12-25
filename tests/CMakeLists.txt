# Every tests/tst_<name>.cpp becomes one Qt Test executable and one ctest entry named <name>.
# Tests link the whole app layer (panbooru_app) as well as the backend.
file(GLOB PANBOORU_TESTS CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tst_*.cpp)
foreach(source IN LISTS PANBOORU_TESTS)
    get_filename_component(target ${source} NAME_WE)
    string(REGEX REPLACE "^tst_" "" name ${target})
    qt_add_executable(${target} ${source} nonetwork.cpp)
    target_link_libraries(${target} PRIVATE panbooru_core panbooru_store panbooru_backend panbooru_app Qt6::Test)
    target_compile_definitions(${target} PRIVATE
        VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
    add_test(NAME ${name} COMMAND ${target})
    set_tests_properties(${name} PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PANBOORU_REDUCED_MOTION=0")
endforeach()

# The progress page of tools/dev/check (Python, standard library only).
find_program(PANBOORU_PYTHON3 python3)
if(PANBOORU_PYTHON3)
    add_test(NAME devprogress
             COMMAND ${PANBOORU_PYTHON3} -B ${PROJECT_SOURCE_DIR}/tools/dev/progress/test_progress.py)
endif()

# Benchmarks (tests/bench_<name>.cpp): built with the tests, registered under the "bench" label,
# which the dev test preset excludes. Run them with `ctest --preset bench`.
file(GLOB PANBOORU_BENCHES CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/bench_*.cpp)
foreach(source IN LISTS PANBOORU_BENCHES)
    get_filename_component(target ${source} NAME_WE)
    qt_add_executable(${target} ${source} nonetwork.cpp)
    target_link_libraries(${target} PRIVATE panbooru_core panbooru_store panbooru_backend panbooru_app Qt6::Test)
    target_compile_definitions(${target} PRIVATE VECTORS_DIR="${CMAKE_CURRENT_SOURCE_DIR}/vectors")
    add_test(NAME ${target} COMMAND ${target})
    set_tests_properties(${target} PROPERTIES LABELS bench TIMEOUT 600
                         ENVIRONMENT "QT_QPA_PLATFORM=offscreen;PANBOORU_REDUCED_MOTION=0")
endforeach()

# Loads the real Panbooru QML module (sidebar rows).
target_link_libraries(tst_sidebarrows PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (even padding geometry).
target_link_libraries(tst_evenpadding PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (when the gallery asks for more posts).
target_link_libraries(tst_gallerypreload PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (viewer notes overlay).
target_link_libraries(tst_noteslayer PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (the booru menu in the search field).
target_link_libraries(tst_boorumenu PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (search bar and filter list).
target_link_libraries(tst_searchbar PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (viewer swipe cost).
target_link_libraries(bench_viewerswipe PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (time to show a collection).
target_link_libraries(bench_collection PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (gallery relayout while resizing).
target_link_libraries(tst_galleryresize PRIVATE panbooru_appplugin Qt6::Quick)
target_link_libraries(bench_galleryresize PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (wheel scrolling on a spring).
target_link_libraries(tst_wheelscroller PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (viewer open/close flight).
target_link_libraries(tst_viewerflight PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (Downloads singleton lifetime across engines).
target_link_libraries(tst_downloadssingleton PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (the viewer's video surface).
target_link_libraries(tst_videoplayback PRIVATE panbooru_appplugin Qt6::Quick)
if(APPLE)
    # AVFoundation reports through the main dispatch queue, which the offscreen platform never runs.
    set_tests_properties(videoplayback PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=cocoa;PANBOORU_REDUCED_MOTION=0")
endif()

# Loads the real Panbooru QML module (opening an album from the Albums page).
target_link_libraries(tst_albumpage PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (the Explore page in the shell).
target_link_libraries(tst_explorepage PRIVATE panbooru_appplugin Qt6::Quick)

# The same: the sidebar sliding out and in (AppShell).
target_link_libraries(tst_sidebarslide PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (the phone layout: tests/phonescene.h).
target_link_libraries(tst_phonelayout PRIVATE panbooru_appplugin Qt6::Quick)
target_link_libraries(tst_phoneviewer PRIVATE panbooru_appplugin Qt6::Quick)
target_link_libraries(tst_phonesettings PRIVATE panbooru_appplugin Qt6::Quick)
target_link_libraries(tst_slideshow PRIVATE panbooru_appplugin Qt6::Quick)

# Loads the real Panbooru QML module (Find on Gelbooru: window, drop zone, Settings, tile menu).
target_link_libraries(tst_lookupdialog PRIVATE panbooru_appplugin Qt6::Quick)

# The message the app shows when it can't start (no Panbooru QML module needed).
target_link_libraries(tst_startupnotice PRIVATE Qt6::Quick)

# Starts the app itself.
target_compile_definitions(tst_startup PRIVATE PANBOORU_APP="$<TARGET_FILE:panbooru>")
add_dependencies(tst_startup panbooru)

# These measure real time (frames of a motion, how long a landing takes, video playback). On a slow
# machine they need it to themselves: CI runs them one at a time, after the others.
set_tests_properties(boorumenu phonelayout phoneviewer searchbar videoplayback viewerflight
                     PROPERTIES LABELS realtime)

# The clock of Qt's animations (tests/steadymotion.h) is private.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS CorePrivate)
target_link_libraries(tst_phonelayout PRIVATE Qt6::CorePrivate)
target_link_libraries(tst_searchbar PRIVATE Qt6::CorePrivate)
