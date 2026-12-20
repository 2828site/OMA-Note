cmake_minimum_required(VERSION 3.21)
project(oma-note LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)
find_package(LayerShellQt REQUIRED)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB omanote_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM omanote_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(oma-note_core STATIC ${omanote_sources})
target_include_directories(oma-note_core PUBLIC src)
target_link_libraries(oma-note_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
  LayerShellQt::Interface)
target_compile_options(oma-note_core PUBLIC -Wall -Wextra)

add_executable(oma-note src/main.cpp src/resources.qrc)
target_link_libraries(oma-note PRIVATE oma-note_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(oma-note_tests tests/oma_note_tests.cpp src/resources.qrc)
target_link_libraries(oma-note_tests PRIVATE oma-note_core Qt6::Test)
# The CLI tests drive the real binary, as a user or agent would.
target_compile_definitions(oma-note_tests PRIVATE OMA_NOTE_BINARY="$<TARGET_FILE:oma-note>")
add_test(NAME oma-note_tests COMMAND oma-note_tests)
set_tests_properties(oma-note_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS oma-note RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/oma-note.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/oma-note.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/oma-note)
