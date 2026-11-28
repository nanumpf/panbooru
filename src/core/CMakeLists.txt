# Pure logic ported from the TypeScript client. Depends on QtCore only, never on QtGui or QtQuick.
# Every .cpp/.h in this directory is part of the library.
file(GLOB PANBOORU_CORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
qt_add_library(panbooru_core STATIC ${PANBOORU_CORE_SOURCES})

target_include_directories(panbooru_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(panbooru_core PUBLIC Qt6::Core)
