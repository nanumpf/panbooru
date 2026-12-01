# Renders a QML mockup (docs/features/mockups) to a PNG with the app's own Panbooru module.
qt_add_executable(panbooru-mockup render.cpp)
target_link_libraries(panbooru-mockup PRIVATE panbooru_app panbooru_appplugin Qt6::Quick)
