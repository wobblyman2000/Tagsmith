cmake_minimum_required(VERSION 3.16)
project(Tagsmith VERSION 1.2.0 LANGUAGES CXX)

configure_file(
    "${PROJECT_SOURCE_DIR}/src/version.h.in"
    "${PROJECT_BINARY_DIR}/src/version.h"
)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
set(CMAKE_AUTOUIC ON)

find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets Multimedia Network Svg)
find_package(PkgConfig REQUIRED)
pkg_check_modules(TAGLIB REQUIRED IMPORTED_TARGET taglib)

add_executable(Tagsmith
    src/main.cpp
    src/mainwindow.h
    src/mainwindow.cpp
    src/tageditorwidget.h
    src/tageditorwidget.cpp
    src/audioplayerbar.h
    src/audioplayerbar.cpp
    src/taglibbackend.h
    src/taglibbackend.cpp
    src/tageditordialog.h
    src/tageditordialog.cpp
    src/metadataextractor.h
    src/metadataextractor.cpp
    src/metadatafetcherdialog.h
    src/metadatafetcherdialog.cpp
    src/metadatacasingdialog.h
    src/metadatacasingdialog.cpp
    src/tracklistimportdialog.h
    src/tracklistimportdialog.cpp
    src/theme.h
    src/resources.qrc
)

target_link_libraries(Tagsmith PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::Multimedia
    Qt6::Network
    Qt6::Svg
    PkgConfig::TAGLIB
)

target_include_directories(Tagsmith PRIVATE
    "${PROJECT_BINARY_DIR}/src"
)

install(TARGETS Tagsmith DESTINATION bin)
install(FILES tagsmith.desktop DESTINATION share/applications)
install(FILES src/tagsmith.svg DESTINATION share/icons/hicolor/scalable/apps)
