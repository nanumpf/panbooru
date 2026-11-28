# In-process backend: router, services, secret store. No QtGui/QtQuick.
# Subdirectories hold one service each (source/, library/, media/, jobs/); they are globbed
# recursively so a service owner only adds files inside their own folder.
file(GLOB_RECURSE PANBOORU_BACKEND_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
find_package(ZLIB REQUIRED)
qt_add_library(panbooru_backend STATIC ${PANBOORU_BACKEND_SOURCES})
target_include_directories(panbooru_backend PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(panbooru_backend PUBLIC panbooru_core panbooru_store Qt6::Core Qt6::Network Qt6::Sql Qt6::Gui ZLIB::ZLIB)
if(APPLE)
    target_link_libraries(panbooru_backend PUBLIC "-framework Security" "-framework CoreFoundation")
endif()
# zlib: archive import (ZIP reader) and, in the media service, the ZIP exporter.
find_package(ZLIB REQUIRED)
target_link_libraries(panbooru_backend PUBLIC ZLIB::ZLIB)
