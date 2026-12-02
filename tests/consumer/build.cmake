# Configures, builds and runs the stand-in app (the as_a_subdirectory test).
# cmake --build takes its job count from CMAKE_BUILD_PARALLEL_LEVEL, which
# bin/test sets from bin/jobs; without it the build is serial. Never a bare -j.
function(run)
  execute_process(COMMAND ${ARGV} RESULT_VARIABLE result)
  if(NOT result EQUAL 0)
    message(FATAL_ERROR "failed: ${ARGV}")
  endif()
endfunction()

run("${CMAKE_COMMAND}" -S "${source}" -B "${binary}" -G "${generator}" -DCMAKE_BUILD_TYPE=${build_type})
run("${CMAKE_COMMAND}" --build "${binary}")
run("${binary}/below")
run("${binary}/window")
