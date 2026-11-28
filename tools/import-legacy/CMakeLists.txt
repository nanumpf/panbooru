# One-time importer for a legacy (Node server) data directory. Separate process; QtCore + QtSql only.
qt_add_library(panbooru_import_legacy STATIC importer.cpp importer.h)
target_include_directories(panbooru_import_legacy PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(panbooru_import_legacy PUBLIC panbooru_store Qt6::Core Qt6::Sql)

qt_add_executable(import-legacy main.cpp)
target_link_libraries(import-legacy PRIVATE panbooru_import_legacy)

# tests/tst_importlegacy.cpp is built by the tests glob; give it the importer.
if(TARGET tst_importlegacy)
    target_link_libraries(tst_importlegacy PRIVATE panbooru_import_legacy)
endif()
