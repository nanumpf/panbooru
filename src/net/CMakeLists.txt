# Server access: ApiClient, cookie persistence, redacting log handler. QtCore + QtNetwork only.
file(GLOB PANBOORU_NET_SOURCES CONFIGURE_DEPENDS
    ${CMAKE_CURRENT_SOURCE_DIR}/*.cpp ${CMAKE_CURRENT_SOURCE_DIR}/*.h)
qt_add_library(panbooru_net STATIC ${PANBOORU_NET_SOURCES})

target_include_directories(panbooru_net PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/..)
target_link_libraries(panbooru_net PUBLIC panbooru_core panbooru_backend Qt6::Core Qt6::Network)
