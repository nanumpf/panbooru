# SQLite store: migrations and the DB thread. QtCore + QtSql only (no Gui/Quick).
file(GLOB PANBOORU_STORE_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
qt_add_library(panbooru_store STATIC ${PANBOORU_STORE_SOURCES})
target_include_directories(panbooru_store PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(panbooru_store PUBLIC panbooru_core Qt6::Core Qt6::Sql)
