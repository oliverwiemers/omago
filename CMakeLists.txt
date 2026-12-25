cmake_minimum_required(VERSION 3.21)
project(omago VERSION 1.0.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Sql Test WaylandClient)
# Hyprland's focus grab, which tells the launcher of a click on another
# monitor, is a protocol of its own; its XML is kept in protocols/. It is
# given the window's wl_surface, which Qt hands out only through a private
# interface, the same LayerShellQt uses, so that is accepted here.
set(QT_NO_PRIVATE_MODULE_WARNING ON)
find_package(Qt6 REQUIRED COMPONENTS GuiPrivate)
# The launcher is an overlay on the desktop rather than a window among the
# others, which on Wayland is a layer-shell surface.
find_package(LayerShellQt REQUIRED)
# config.toml and Omarchy's shell.toml are read with toml++, which Hyprland
# already brings to the machine.
find_package(tomlplusplus REQUIRED)

include(GNUInstallDirs)
# Where `omago` finds the daemon once installed, relative to itself.
set(OMAGO_DAEMON_DIR "${CMAKE_INSTALL_LIBDIR}/omago")
file(RELATIVE_PATH OMAGO_DAEMON_FROM_BIN "/${CMAKE_INSTALL_BINDIR}" "/${OMAGO_DAEMON_DIR}")
# And where the daemon finds `omago`, for what a reminder runs.
file(RELATIVE_PATH OMAGO_BIN_FROM_DAEMON "/${OMAGO_DAEMON_DIR}" "/${CMAKE_INSTALL_BINDIR}")

# The client: what a key binding runs. Loading the Qt GUI stack costs a
# process about 12 ms before main() and QtCore alone under 3, and every key
# typed in that time still goes to the window under the launcher, so the
# client links QtCore and nothing else.
# `omago doctor` and `omago setup hyprland` run there too, with the paths
# they share with the daemon.
set(omago_client_sources src/client.cpp src/client.h src/doctor.cpp src/doctor.h src/hyprsetup.cpp src/hyprsetup.h
  src/paths.cpp src/paths.h)
add_library(omago_client STATIC ${omago_client_sources})
target_include_directories(omago_client PUBLIC src)
target_link_libraries(omago_client PUBLIC Qt6::Core)
target_compile_options(omago_client PUBLIC -Wall -Wextra)
target_compile_definitions(omago_client PRIVATE
  OMAGO_VERSION="${PROJECT_VERSION}"
  OMAGO_DAEMON_FROM_BIN="${OMAGO_DAEMON_FROM_BIN}"
  OMAGO_BIN_FROM_DAEMON="${OMAGO_BIN_FROM_DAEMON}")

# Everything else but the two mains, shared by the daemon and the tests, so
# each source compiles once and a new file in src/ needs no line here.
file(GLOB omago_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(TRANSFORM omago_client_sources PREPEND ${CMAKE_SOURCE_DIR}/)
list(REMOVE_ITEM omago_sources
  ${CMAKE_SOURCE_DIR}/src/main.cpp ${CMAKE_SOURCE_DIR}/src/daemon_main.cpp ${omago_client_sources})
add_library(omago_core STATIC ${omago_sources})
target_include_directories(omago_core PUBLIC src)
target_link_libraries(omago_core PUBLIC
  omago_client Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus Qt6::Sql
  LayerShellQt::Interface)
target_link_libraries(omago_core PRIVATE tomlplusplus::tomlplusplus Qt6::WaylandClient Qt6::GuiPrivate)
qt6_generate_wayland_protocol_client_sources(omago_core PRIVATE_CODE
  FILES ${CMAKE_SOURCE_DIR}/protocols/hyprland-focus-grab-v1.xml)
# The generated protocol headers are written beside the build.
target_include_directories(omago_core PRIVATE ${CMAKE_CURRENT_BINARY_DIR})
target_compile_options(omago_core PUBLIC -Wall -Wextra)
target_compile_definitions(omago_core PUBLIC OMAGO_VERSION="${PROJECT_VERSION}")

add_executable(omago src/main.cpp)
target_link_libraries(omago PRIVATE omago_client)

add_executable(omago-daemon src/daemon_main.cpp src/resources.qrc)
target_link_libraries(omago-daemon PRIVATE omago_core)

# One test program per file in tests/, each registered with ctest, so a new
# test file needs no line here either. The window tests load the real
# Main.qml, so they carry the resources too.
enable_testing()
file(GLOB omago_tests CONFIGURE_DEPENDS tests/*_tests.cpp)
foreach(test_source ${omago_tests})
  get_filename_component(test_name ${test_source} NAME_WE)
  add_executable(${test_name} ${test_source} src/resources.qrc)
  # GuiPrivate: the window tests let the keyboard go as a compositor would.
  target_link_libraries(${test_name} PRIVATE omago_core Qt6::Test Qt6::GuiPrivate tomlplusplus::tomlplusplus)
  # Test data (tests/fixtures) is read where it is checked in.
  target_compile_definitions(${test_name} PRIVATE OMAGO_TESTS_DIR="${CMAKE_SOURCE_DIR}/tests")
  add_test(NAME ${test_name} COMMAND ${test_name})
  set_tests_properties(${test_name} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endforeach()
# The client's test drives the built programs.
if(TARGET client_tests)
  add_dependencies(client_tests omago omago-daemon)
  target_compile_definitions(client_tests PRIVATE
    OMAGO_BINARY="$<TARGET_FILE:omago>" OMAGO_DAEMON_BINARY="$<TARGET_FILE:omago-daemon>")
endif()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
install(TARGETS omago RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS omago-daemon RUNTIME DESTINATION ${OMAGO_DAEMON_DIR})
install(FILES share/omago.desktop share/omago-deeplink.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
# omago:// links reach `omago deeplink` once the desktop's cache lists its
# handler; a package's install has the system's hook do it instead.
install(CODE "
  if(NOT DEFINED ENV{DESTDIR})
    find_program(OMAGO_UPDATE_DESKTOP_DATABASE update-desktop-database)
    if(OMAGO_UPDATE_DESKTOP_DATABASE)
      execute_process(COMMAND \${OMAGO_UPDATE_DESKTOP_DATABASE} -q \"\${CMAKE_INSTALL_PREFIX}/${CMAKE_INSTALL_DATADIR}/applications\")
    endif()
  endif()")
install(FILES share/omago.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/omago)
