cmake_minimum_required(VERSION 3.24)
project(consumer LANGUAGES CXX)

# A stand-in for an app that pins the kit as a submodule: it finds Qt itself,
# adds the kit's folder, and links shelfkit_core below its window and
# shelfkit_quick into the window.
find_package(Qt6 REQUIRED COMPONENTS Core Network Quick)
add_subdirectory(../.. kit)

if(TARGET core_tests OR TARGET quick_tests)
  message(FATAL_ERROR "An app that adds the kit must not build the kit's tests.")
endif()
get_target_property(core_links shelfkit_core INTERFACE_LINK_LIBRARIES)
if(NOT core_links STREQUAL "Qt6::Core;Qt6::Network")
  message(FATAL_ERROR "shelfkit_core hands an app more than Qt Core and Network: ${core_links}")
endif()

add_executable(below below.cpp)
target_link_libraries(below PRIVATE shelfkit_core)

add_executable(window window.cpp)
target_link_libraries(window PRIVATE shelfkit_quick)
