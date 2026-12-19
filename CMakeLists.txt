cmake_minimum_required(VERSION 3.21)
project(bonito LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Qt6 REQUIRED COMPONENTS Core Gui Network Qml Quick QuickControls2 DBus Test)
# The launcher is an overlay on the desktop rather than a window among the
# others, which on Wayland is a layer-shell surface.
find_package(LayerShellQt REQUIRED)
# config.toml is read with toml++, which Hyprland already brings to the machine.
find_package(tomlplusplus REQUIRED)

# Everything but main.cpp, shared by the app and the tests, so each source
# compiles once and a new file in src/ needs no line here.
file(GLOB bonito_sources CONFIGURE_DEPENDS src/*.cpp src/*.h)
list(REMOVE_ITEM bonito_sources ${CMAKE_SOURCE_DIR}/src/main.cpp)
add_library(bonito_core STATIC ${bonito_sources})
target_include_directories(bonito_core PUBLIC src)
target_link_libraries(bonito_core PUBLIC
  Qt6::Core Qt6::Gui Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus)
target_link_libraries(bonito_core PRIVATE tomlplusplus::tomlplusplus)
target_compile_options(bonito_core PUBLIC -Wall -Wextra)

add_executable(bonito src/main.cpp src/resources.qrc)
target_link_libraries(bonito PRIVATE bonito_core LayerShellQt::Interface)

# One test program per file in tests/, each registered with ctest, so a new
# test file needs no line here either. The window test loads the real
# Main.qml, so they carry the resources too.
enable_testing()
file(GLOB bonito_tests CONFIGURE_DEPENDS tests/*_tests.cpp)
foreach(test_source ${bonito_tests})
  get_filename_component(test_name ${test_source} NAME_WE)
  add_executable(${test_name} ${test_source} src/resources.qrc)
  target_link_libraries(${test_name} PRIVATE bonito_core Qt6::Test)
  add_test(NAME ${test_name} COMMAND ${test_name})
  set_tests_properties(${test_name} PROPERTIES ENVIRONMENT QT_QPA_PLATFORM=offscreen)
endforeach()

# `cmake --install build --prefix ~/.local` puts the app in the launcher
# before it is packaged; a package installs the same files under /usr.
include(GNUInstallDirs)
install(TARGETS bonito RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES share/bonito.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES share/bonito.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES LICENSE DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/bonito)
