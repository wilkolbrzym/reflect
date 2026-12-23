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

# Optional head-to-head adaptation of the pinned Glaze v9.1.0 benchmark suite.
# Configure with -DREFLECT_GLAZE_INCLUDE=<dir containing glaze/glaze.hpp>, or
# reuse the pinned checkout from -DREFLECT_COMPARE_DEPS_DIR=<dir>.
set(
  REFLECT_GLAZE_INCLUDE
  ""
  CACHE STRING "Directory containing the pinned Glaze include/ directory"
)
if(NOT REFLECT_GLAZE_INCLUDE AND REFLECT_COMPARE_DEPS_DIR)
  set(REFLECT_GLAZE_INCLUDE "${REFLECT_COMPARE_DEPS_DIR}/glaze/include")
endif()
if(REFLECT_GLAZE_INCLUDE)
  if(NOT EXISTS "${REFLECT_GLAZE_INCLUDE}/glaze/glaze.hpp")
    message(
      FATAL_ERROR
      "REFLECT_GLAZE_INCLUDE must point to a Glaze include/ directory"
    )
  endif()
  add_executable(reflect_bench_glaze_suite
                 glaze_suite/glaze_suite_bench.cpp)
  target_link_libraries(
    reflect_bench_glaze_suite
    PRIVATE
      reflect_bench_support
      reflect::reflect
  )
  target_include_directories(
    reflect_bench_glaze_suite
    SYSTEM
    PRIVATE
      "${REFLECT_GLAZE_INCLUDE}"
  )
  target_compile_definitions(
    reflect_bench_glaze_suite
    PRIVATE
      REFLECT_GLAZE_SUITE_GLAZE_INCLUDE="${REFLECT_GLAZE_INCLUDE}"
      REFLECT_GLAZE_SUITE_FLAGS="${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}"
  )
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    target_compile_options(reflect_bench_glaze_suite PRIVATE -fno-builtin-memcpy)
  endif()
endif()
