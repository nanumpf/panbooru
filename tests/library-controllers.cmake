# The library controllers of src/app (QtCore/QtQml only), built a second time as a static library so
# tests can drive them against a TestBackend. The app target compiles the same files itself.
set(PANBOORU_APP_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../src/app)
qt_add_library(panbooru_library_controllers STATIC
    ${PANBOORU_APP_DIR}/backendaccess.cpp
    ${PANBOORU_APP_DIR}/libraryutil.cpp
    ${PANBOORU_APP_DIR}/removalscontroller.cpp
    ${PANBOORU_APP_DIR}/albumscontroller.cpp
    ${PANBOORU_APP_DIR}/savedsearchescontroller.cpp
    ${PANBOORU_APP_DIR}/favoritescontroller.cpp
    ${PANBOORU_APP_DIR}/albummembershipcontroller.cpp
    ${PANBOORU_APP_DIR}/collectioncontroller.cpp
    ${PANBOORU_APP_DIR}/libraryutil.h
    ${PANBOORU_APP_DIR}/removalscontroller.h
    ${PANBOORU_APP_DIR}/albumscontroller.h
    ${PANBOORU_APP_DIR}/savedsearchescontroller.h
    ${PANBOORU_APP_DIR}/favoritescontroller.h
    ${PANBOORU_APP_DIR}/albummembershipcontroller.h
    ${PANBOORU_APP_DIR}/collectioncontroller.h)
target_include_directories(panbooru_library_controllers PUBLIC ${PANBOORU_APP_DIR})
target_link_libraries(panbooru_library_controllers PUBLIC panbooru_core panbooru_backend Qt6::Qml)
