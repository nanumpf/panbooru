# Manual probe: plays a real video from a Panbooru server through StreamProxy with QMediaPlayer,
# seeks, and reports. Not part of the main build.
#
#   cmake -S tools/stream-probe -B build/probe -G Ninja -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/qt
#   cmake --build build/probe
#   PANBOORU_TEST_SERVER=http://127.0.0.1:3917 PANBOORU_TEST_PASSWORD=... build/probe/stream-probe
cmake_minimum_required(VERSION 3.21)
project(stream-probe LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Network Multimedia)
qt_standard_project_setup(REQUIRES 6.8)
add_subdirectory(../../src/core core)
add_subdirectory(../../src/net net)
qt_add_executable(stream-probe main.cpp)
target_link_libraries(stream-probe PRIVATE panbooru_net Qt6::Gui Qt6::Multimedia)
