add_library(reflect_bench_support STATIC bench_support.cpp)
target_link_libraries(reflect_bench_support PUBLIC reflect::reflect)
target_compile_definitions(
  reflect_bench_support
  PUBLIC
    REFLECT_BENCH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
)

function(reflect_add_benchmark name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE reflect_bench_support reflect::reflect)
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC 16 snapshot builds (PPA 16-20260315) ICE in nonnull_arg_p during
    # ealias when optimizing synthesized memcpy calls in these benchmark TUs.
    # Disabling the memcpy builtin avoids the compiler bug without affecting
    # the Reflect library targets.
    target_compile_options(${name} PRIVATE -fno-builtin-memcpy)
  endif()
endfunction()

reflect_add_benchmark(reflect_bench_parse bench_parse.cpp)
reflect_add_benchmark(reflect_bench_ondemand bench_ondemand.cpp)
reflect_add_benchmark(reflect_bench_simd bench_simd.cpp)
reflect_add_benchmark(reflect_bench_typed bench_typed.cpp)
reflect_add_benchmark(reflect_bench_clean bench_clean.cpp)
reflect_add_benchmark(reflect_bench_workloads bench_workloads.cpp)

# Optional fair comparison harness against pinned Glaze and simdjson releases.
# Configure with -DREFLECT_COMPARE_DEPS_DIR=<dir containing glaze/ and simdjson/>.
set(
  REFLECT_COMPARE_DEPS_DIR
  ""
  CACHE STRING "Directory containing pinned glaze/ and simdjson/ checkouts"
)
if(REFLECT_COMPARE_DEPS_DIR)
  set(REFLECT_GLAZE_INCLUDE "${REFLECT_COMPARE_DEPS_DIR}/glaze/include")
  set(REFLECT_SIMDJSON_INCLUDE
      "${REFLECT_COMPARE_DEPS_DIR}/simdjson/singleheader")
  if(NOT EXISTS "${REFLECT_GLAZE_INCLUDE}/glaze/glaze.hpp"
     OR NOT EXISTS "${REFLECT_SIMDJSON_INCLUDE}/simdjson.h")
    message(
      FATAL_ERROR
      "REFLECT_COMPARE_DEPS_DIR must contain glaze/ and simdjson/ checkouts"
    )
  endif()

  add_library(reflect_compare_simdjson STATIC
              "${REFLECT_SIMDJSON_INCLUDE}/simdjson.cpp")
  target_include_directories(
    reflect_compare_simdjson SYSTEM PUBLIC "${REFLECT_SIMDJSON_INCLUDE}"
  )

  add_executable(reflect_bench_against_libs bench_against_libs.cpp)
  target_link_libraries(
    reflect_bench_against_libs
    PRIVATE
      reflect_bench_support
      reflect::reflect
      reflect_compare_simdjson
  )
  target_include_directories(
    reflect_bench_against_libs
    SYSTEM
    PRIVATE
      "${REFLECT_GLAZE_INCLUDE}"
      "${REFLECT_SIMDJSON_INCLUDE}"
  )
endif()
