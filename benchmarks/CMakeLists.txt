add_library(reflect_bench_support STATIC bench_support.cpp)
target_link_libraries(reflect_bench_support PUBLIC reflect::reflect)
reflect_enable_project_warnings(reflect_bench_support)
target_compile_definitions(
  reflect_bench_support
  PUBLIC
    REFLECT_BENCH_BUILD_TYPE="${CMAKE_BUILD_TYPE}"
)

function(reflect_add_benchmark name source)
  add_executable(${name} ${source})
  target_link_libraries(${name} PRIVATE reflect_bench_support reflect::reflect)
  reflect_enable_project_warnings(${name})
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    # GCC 16 snapshot builds (PPA 16-20260315) ICE in nonnull_arg_p during
    # ealias when optimizing synthesized memcpy calls in these benchmark TUs.
    # Disabling the memcpy builtin avoids the compiler bug without affecting
    # the Reflect library targets.
    target_compile_options(${name} PRIVATE -fno-builtin-memcpy)
  endif()
endfunction()

reflect_add_benchmark(reflect_bench_parse bench_parse.cpp)
reflect_add_benchmark(reflect_bench_small_parse bench_small_parse.cpp)
reflect_add_benchmark(reflect_bench_ondemand bench_ondemand.cpp)
reflect_add_benchmark(reflect_bench_lazy_scan bench_lazy_scan.cpp)
reflect_add_benchmark(reflect_bench_simd bench_simd.cpp)
reflect_add_benchmark(reflect_bench_typed bench_typed.cpp)
reflect_add_benchmark(reflect_bench_clean bench_clean.cpp)
reflect_add_benchmark(reflect_bench_workloads bench_workloads.cpp)
reflect_add_benchmark(reflect_bench_patch bench_patch.cpp)
reflect_add_benchmark(reflect_bench_latency bench_latency.cpp)
reflect_add_benchmark(reflect_bench_dom bench_dom.cpp)
reflect_add_benchmark(reflect_bench_scanner bench_scanner.cpp)

# Optional fair comparison harness against pinned Glaze, simdjson,
# yyjson, nlohmann/json, RapidJSON, and Jsonifier releases.
# Configure with -DREFLECT_COMPARE_DEPS_DIR=<dir containing glaze/ and simdjson/>
# and -DREFLECT_EXT_DEPS_DIR=<dir containing yyjson/, nlohmann_json/, rapidjson/>,
# and optionally jsonifier/ (enabled when present).
set(
  REFLECT_COMPARE_DEPS_DIR
  ""
  CACHE STRING "Directory containing pinned glaze/ and simdjson/ checkouts"
)
set(
  REFLECT_EXT_DEPS_DIR
  ""
  CACHE STRING
    "Directory containing pinned yyjson/, nlohmann_json/, rapidjson/, and optional jsonifier/ checkouts"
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
elseif(REFLECT_EXT_DEPS_DIR)
  message(
    FATAL_ERROR
    "REFLECT_EXT_DEPS_DIR requires REFLECT_COMPARE_DEPS_DIR for Glaze and simdjson"
  )
endif()

if(REFLECT_EXT_DEPS_DIR)
  set(REFLECT_YYJSON_SRC "${REFLECT_EXT_DEPS_DIR}/yyjson/src")
  set(REFLECT_NLOHMANN_INCLUDE
      "${REFLECT_EXT_DEPS_DIR}/nlohmann_json/single_include")
  set(REFLECT_RAPIDJSON_INCLUDE "${REFLECT_EXT_DEPS_DIR}/rapidjson/include")
  if(NOT EXISTS "${REFLECT_YYJSON_SRC}/yyjson.h"
     OR NOT EXISTS "${REFLECT_YYJSON_SRC}/yyjson.c"
     OR NOT EXISTS "${REFLECT_NLOHMANN_INCLUDE}/nlohmann/json.hpp"
     OR NOT EXISTS "${REFLECT_RAPIDJSON_INCLUDE}/rapidjson/document.h")
    message(
      FATAL_ERROR
      "REFLECT_EXT_DEPS_DIR must contain yyjson/src, nlohmann_json/single_include, and rapidjson/include"
    )
  endif()

  # RapidJSON v1.1.0 contains an ill-formed copy-assignment operator on
  # GenericStringRef (both members are const), which GCC 16 diagnoses as
  # -Wtemplate-body and Clang 23 rejects outright. Patch a build-tree copy of
  # the headers instead of modifying the pinned dependency checkout.
  set(REFLECT_RAPIDJSON_PATCHED_INCLUDE
      "${CMAKE_CURRENT_BINARY_DIR}/rapidjson-patched")
  file(REMOVE_RECURSE "${REFLECT_RAPIDJSON_PATCHED_INCLUDE}")
  file(COPY "${REFLECT_RAPIDJSON_INCLUDE}/"
       DESTINATION "${REFLECT_RAPIDJSON_PATCHED_INCLUDE}")
  file(READ "${REFLECT_RAPIDJSON_PATCHED_INCLUDE}/rapidjson/document.h"
       REFLECT_RAPIDJSON_DOCUMENT_HEADER)
  string(
    REPLACE
    "GenericStringRef& operator=(const GenericStringRef& rhs) { s = rhs.s; length = rhs.length; }"
    "GenericStringRef& operator=(const GenericStringRef&) = delete;"
    REFLECT_RAPIDJSON_DOCUMENT_HEADER
    "${REFLECT_RAPIDJSON_DOCUMENT_HEADER}"
  )
  file(WRITE "${REFLECT_RAPIDJSON_PATCHED_INCLUDE}/rapidjson/document.h"
       "${REFLECT_RAPIDJSON_DOCUMENT_HEADER}")

  add_library(reflect_compare_yyjson STATIC "${REFLECT_YYJSON_SRC}/yyjson.c")
  target_include_directories(
    reflect_compare_yyjson SYSTEM PUBLIC "${REFLECT_YYJSON_SRC}"
  )

  set(REFLECT_JSONIFIER_INCLUDE
      "${REFLECT_EXT_DEPS_DIR}/jsonifier/include")
  if(EXISTS "${REFLECT_JSONIFIER_INCLUDE}/jsonifier")
    set(REFLECT_JSONIFIER_ENABLED ON)
  else()
    set(REFLECT_JSONIFIER_ENABLED OFF)
    message(
      STATUS
        "Jsonifier checkout not found under REFLECT_EXT_DEPS_DIR/jsonifier; building without Jsonifier rows"
    )
  endif()
endif()

if(REFLECT_COMPARE_DEPS_DIR)
  add_library(reflect_compare_simdjson STATIC
              "${REFLECT_SIMDJSON_INCLUDE}/simdjson.cpp")
  target_include_directories(
    reflect_compare_simdjson SYSTEM PUBLIC "${REFLECT_SIMDJSON_INCLUDE}"
  )

  add_executable(reflect_bench_against_libs bench_against_libs.cpp)
  reflect_enable_project_warnings(reflect_bench_against_libs)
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
  if(REFLECT_EXT_DEPS_DIR)
    target_link_libraries(
      reflect_bench_against_libs PRIVATE reflect_compare_yyjson
    )
    target_include_directories(
      reflect_bench_against_libs
      SYSTEM
      PRIVATE
        "${REFLECT_YYJSON_SRC}"
        "${REFLECT_NLOHMANN_INCLUDE}"
        "${REFLECT_RAPIDJSON_PATCHED_INCLUDE}"
    )
    target_compile_definitions(
      reflect_bench_against_libs PRIVATE REFLECT_BENCH_EXT_LIBS=1
    )
    if(REFLECT_JSONIFIER_ENABLED)
      target_include_directories(
        reflect_bench_against_libs SYSTEM PRIVATE "${REFLECT_JSONIFIER_INCLUDE}"
      )
      target_compile_definitions(
        reflect_bench_against_libs PRIVATE REFLECT_BENCH_JSONIFIER=1
      )
      if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(
          reflect_bench_against_libs PRIVATE -fconstexpr-ops-limit=1000000000
        )
      elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_options(
          reflect_bench_against_libs PRIVATE -fconstexpr-steps=100000000
        )
      endif()
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
      target_compile_options(
        reflect_bench_against_libs PRIVATE -Wno-template-body
      )
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
      # RapidJSON v1.1.0 uses std::iterator (deprecated in C++17).
      target_compile_options(
        reflect_bench_against_libs PRIVATE -Wno-deprecated-declarations
      )
    endif()
  endif()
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
  reflect_enable_project_warnings(reflect_bench_glaze_suite)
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
