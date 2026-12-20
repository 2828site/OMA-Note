cmake_minimum_required(VERSION 3.21)
project(jot LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB jot_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM jot_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(jot_core STATIC ${jot_sources})
target_include_directories(jot_core PUBLIC src)
target_link_libraries(jot_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_compile_options(jot_core PUBLIC -Wall -Wextra)

add_executable(jot src/main.cpp src/resources.qrc)
target_link_libraries(jot PRIVATE jot_core)

# The tests load the real Main.qml, so they carry the resources too.
enable_testing()
add_executable(jot_tests tests/jot_tests.cpp src/resources.qrc)
target_link_libraries(jot_tests PRIVATE jot_core Qt6::Test)
# The CLI tests drive the real binary, as a user or agent would.
target_compile_definitions(jot_tests PRIVATE JOT_BINARY="$<TARGET_FILE:jot>")
add_test(NAME jot_tests COMMAND jot_tests)
set_tests_properties(jot_tests PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS jot RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/jot.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/jot.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/jot)
