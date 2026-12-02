# The kit's own tests: one binary per target, and the checks of what a target
# may reach. Included only when the kit is built alone (CMakeLists.txt).

find_package(Qt6 REQUIRED COMPONENTS Test)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

# <name>_tests holds every tests/<name>/*.cpp and links shelfkit_<name> whole:
# every object of the target is in the binary, so one that calls what the target
# may not link fails here, at link time, and not later in an app.
function(shelfkit_test name)
  file(GLOB sources CONFIGURE_DEPENDS "${PROJECT_SOURCE_DIR}/tests/${name}/*.cpp")
  add_executable(${name}_tests tests/main.cpp ${sources})
  target_include_directories(${name}_tests PRIVATE tests)
  target_link_libraries(${name}_tests PRIVATE "$<LINK_LIBRARY:WHOLE_ARCHIVE,shelfkit_${name}>" Qt6::Test)
  shelfkit_compile(${name}_tests)
  add_test(NAME ${name}_tests COMMAND ${name}_tests)
endfunction()

shelfkit_test(core)
# No window system for the core's tests: one that needs a window cannot start.
set_tests_properties(core_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=")

shelfkit_test(quick)
target_compile_definitions(quick_tests PRIVATE SHELFKIT_TEST_WINDOWED)
set_tests_properties(quick_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

# No source of the kit includes a header of an app, and shelfkit_core reaches no
# Qt module but Core and Network: in what it includes, and in what its test
# binary, holding all of it, is linked to.
add_test(NAME boundaries COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/bin/check"
  --qt-include-dirs "$<JOIN:$<TARGET_PROPERTY:Qt6::Core,INTERFACE_INCLUDE_DIRECTORIES>;$<TARGET_PROPERTY:Qt6::Network,INTERFACE_INCLUDE_DIRECTORIES>;$<TARGET_PROPERTY:Qt6::Test,INTERFACE_INCLUDE_DIRECTORIES>,:>"
  --core-binary "$<TARGET_FILE:core_tests>")
add_test(NAME check_tests COMMAND Python3::Interpreter "${PROJECT_SOURCE_DIR}/tests/check_tests.py")

# The kit as an app takes it: added with add_subdirectory, linked below the
# window and into it.
add_test(NAME as_a_subdirectory COMMAND "${CMAKE_COMMAND}"
  -Dsource=${PROJECT_SOURCE_DIR}/tests/consumer -Dbinary=${PROJECT_BINARY_DIR}/consumer
  -Dgenerator=${CMAKE_GENERATOR} -Dbuild_type=${CMAKE_BUILD_TYPE}
  -P "${PROJECT_SOURCE_DIR}/tests/consumer/build.cmake")
set_tests_properties(as_a_subdirectory PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
