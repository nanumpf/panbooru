# Renders a QML mockup (docs/features/mockups) to a PNG with the app's own Panbooru module.
qt_add_executable(panbooru-mockup render.cpp)
target_link_libraries(panbooru-mockup PRIVATE panbooru_app panbooru_appplugin Qt6::Quick)

# Smoke test: the renderer loads a real mockup and writes a PNG (it once crashed on every mockup).
add_test(NAME mockup_render
         COMMAND panbooru-mockup ${PROJECT_SOURCE_DIR}/docs/features/mockups/sidebar-albums/rows.qml
                 ${CMAKE_CURRENT_BINARY_DIR}/mockup_render.png)
set_tests_properties(mockup_render PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
