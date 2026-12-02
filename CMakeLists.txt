cmake_minimum_required(VERSION 3.24)
project(shelfkit LANGUAGES CXX)

# Two static targets (docs/adr/0001). An app adds this folder, a submodule pinned
# to a commit, with add_subdirectory and links shelfkit_core below its window and
# shelfkit_quick only into the window. Built alone, the kit builds its tests too.
#
# Nothing here sets a variable an app would feel: the standard, the warnings and
# moc are set on the kit's own targets.

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(PROJECT_IS_TOP_LEVEL AND NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Dependencies come from the system, by find_package and pkg-config only.
find_package(Qt6 REQUIRED COMPONENTS Core Network Quick)

# A warning fails the kit's own build. Inside an app it stays a warning: the app
# may build with a compiler the kit has not met yet.
option(SHELFKIT_WARNINGS_AS_ERRORS "A compiler warning in the kit fails the build" ${PROJECT_IS_TOP_LEVEL})
option(SHELFKIT_BUILD_TESTS "Build the kit's own tests" ${PROJECT_IS_TOP_LEVEL})

# What every target of the kit, and every test, is compiled with.
function(shelfkit_compile target)
  target_compile_features(${target} PUBLIC cxx_std_23)
  set_target_properties(${target} PROPERTIES CXX_EXTENSIONS OFF AUTOMOC ON)
  target_compile_options(${target} PRIVATE -Wall -Wextra -Wpedantic)
  if(SHELFKIT_WARNINGS_AS_ERRORS)
    target_compile_options(${target} PRIVATE -Werror)
  endif()
  # The standard library's own checks, as Arch's makepkg builds a package.
  target_compile_definitions(${target} PRIVATE _GLIBCXX_ASSERTIONS)
endfunction()

# Each target is a folder: a new file in it needs no line here.
file(GLOB shelfkit_core_sources CONFIGURE_DEPENDS src/shelfkit/core/*.cpp src/shelfkit/core/*.h)
add_library(shelfkit_core STATIC ${shelfkit_core_sources})
target_include_directories(shelfkit_core PUBLIC src)
target_link_libraries(shelfkit_core PUBLIC Qt6::Core Qt6::Network)
shelfkit_compile(shelfkit_core)

file(GLOB shelfkit_quick_sources CONFIGURE_DEPENDS src/shelfkit/quick/*.cpp src/shelfkit/quick/*.h)
add_library(shelfkit_quick STATIC ${shelfkit_quick_sources})
target_link_libraries(shelfkit_quick PUBLIC shelfkit_core Qt6::Quick)
shelfkit_compile(shelfkit_quick)

if(SHELFKIT_BUILD_TESTS)
  enable_testing()
  include(tests/tests.cmake)
endif()
