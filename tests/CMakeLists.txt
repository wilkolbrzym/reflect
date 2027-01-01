add_executable(reflect_tests)

target_sources(
  reflect_tests
  PRIVATE
    FILE_SET CXX_MODULES
    FILES
      framework/test_harness.cppm
)

target_sources(
  reflect_tests
  PRIVATE
    framework/test_harness.cpp
    framework/test_main.cpp
    engine/test_engine.cpp
    parser/test_lexer.cpp
    parser/test_parser.cpp
    parser/test_serializer.cpp
    parser/test_portable_fallbacks.cpp
    parser/test_float_format_parity.cpp
    engine/test_reflection.cpp
    engine/test_reflection_inheritance.cpp
    architecture/test_architecture.cpp
    conformance/test_conformance.cpp
    conformance/test_json_corpus.cpp
    engine/test_format.cpp
    beve/test_beve.cpp
    sanitize/test_sanitize.cpp
    sanitize/test_report_limits.cpp
    sanitize/test_runtime.cpp
    sanitize/test_shadow.cpp
    sanitize/test_witness.cpp
    simd/test_simd.cpp
    simd/test_simd_avx512.cpp
    scanner/test_scanner.cpp
    ondemand/test_ondemand.cpp
    ondemand/test_ondemand_gap.cpp
    ondemand/test_lazy_scan.cpp
    stream/test_stream.cpp
    stream/test_validate.cpp
    clean/test_clean.cpp
    api/test_api_modern.cpp
    api/test_format_api.cpp
    clean/test_clean_edge.cpp
    clean/test_clean_canonical_perf.cpp
    api/test_api_edge.cpp
    stability/test_stability.cpp
    ondemand/test_dom_api.cpp
    patch/test_patch.cpp
    pointer/test_pointer.cpp
    parser/test_perf_dom.cpp
    ondemand/test_perf_typed.cpp
    simd/test_perf_simd.cpp
    stability/test_final_edge.cpp
    builder/test_builder.cpp
    builder/test_io.cpp
    dom/test_dom.cpp
)

target_link_libraries(reflect_tests PRIVATE reflect::reflect)
reflect_enable_project_warnings(reflect_tests)

target_compile_definitions(
  reflect_tests
  PRIVATE
    REFLECT_SOURCE_DIR="${PROJECT_SOURCE_DIR}"
)

if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
  # GCC 16 snapshot builds (PPA 16-20260315) ICE in nonnull_arg_p during
  # ealias when optimizing synthesized memcpy calls in test translation
  # units. Disabling the memcpy builtin avoids the compiler bug for the test
  # executable without affecting the Reflect library targets.
  target_compile_options(reflect_tests PRIVATE -fno-builtin-memcpy)
endif()

# Discover focused test names from "// @test <name>" markers so CTest can
# select individual tests or suites with -R.
set(reflect_test_names "")
file(
  GLOB_RECURSE
  reflect_test_sources
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)
foreach(source IN LISTS reflect_test_sources)
  file(STRINGS "${source}" markers REGEX "^// @test ")
  foreach(marker IN LISTS markers)
    string(REGEX REPLACE "^// @test " "" test_name "${marker}")
    if(test_name STREQUAL "")
      continue()
    endif()
    list(APPEND reflect_test_names "${test_name}")
  endforeach()
endforeach()

list(LENGTH reflect_test_names reflect_test_count)
if(reflect_test_count EQUAL 0)
  message(FATAL_ERROR "no REFLECT test markers were discovered")
endif()

# Differential scanner tests process millions of generated inputs and can
# take several minutes under ASan+UBSan with concurrent CTest workers. Give
# them a timeout budget that covers sanitizer overhead while preserving full
# coverage.
set(
  reflect_extended_timeout_tests
  scanner.fuzz_differential_matrix
  scanner.fast_path_block_boundary_differential
)

set(seen_names "")
foreach(test_name IN LISTS reflect_test_names)
  list(FIND seen_names "${test_name}" existing_index)
  if(NOT existing_index EQUAL -1)
    message(FATAL_ERROR "duplicate test name discovered: ${test_name}")
  endif()
  list(APPEND seen_names "${test_name}")

  string(REGEX MATCH "^[^.]+" suite_name "${test_name}")
  add_test(
    NAME "${test_name}"
    COMMAND reflect_tests --run "${test_name}"
  )
  set(test_timeout 120)
  if(test_name IN_LIST reflect_extended_timeout_tests)
    set(test_timeout 600)
  endif()
  set_tests_properties(
    "${test_name}"
    PROPERTIES
      LABELS "unit;${suite_name}"
      TIMEOUT ${test_timeout}
  )
endforeach()

add_executable(
  reflect_dom_padded_allocation_tests
  dom/allocation_test.cpp
)
target_link_libraries(
  reflect_dom_padded_allocation_tests
  PRIVATE reflect::reflect
)
add_test(
  NAME dom.padded_string.allocation
  COMMAND reflect_dom_padded_allocation_tests
)
set_tests_properties(
  dom.padded_string.allocation
  PROPERTIES
    LABELS "unit;dom"
    TIMEOUT 120
)

message(STATUS "Registered ${reflect_test_count} focused Reflect tests with CTest")

function(reflect_add_cmake_config_check name mode)
  if(TARGET reflectsan_rt)
    set(reflect_expect_reflectsan ON)
  else()
    set(reflect_expect_reflectsan OFF)
  endif()
  add_test(
    NAME "${name}"
    COMMAND
      "${CMAKE_COMMAND}"
      "-DREFLECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
      "-DCHECK_MODE=${mode}"
      "-DWORK_DIR=${CMAKE_CURRENT_BINARY_DIR}/cmake-config-check/${mode}"
      "-DGENERATOR=${CMAKE_GENERATOR}"
      "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DC_COMPILER=${CMAKE_C_COMPILER}"
      "-DCXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
      "-DCXX_COMPILER_VERSION=${CMAKE_CXX_COMPILER_VERSION}"
      "-DBUILD_DIR=${CMAKE_BINARY_DIR}"
      "-DINSTALL_CONFIG=$<CONFIG>"
      "-DPARENT_BUILD_TYPE=${CMAKE_BUILD_TYPE}"
      "-DPARENT_C_FLAGS=${CMAKE_C_FLAGS}"
      "-DPARENT_CXX_FLAGS=${CMAKE_CXX_FLAGS}"
      "-DPARENT_EXE_LINKER_FLAGS=${CMAKE_EXE_LINKER_FLAGS}"
      "-DEXPECT_REFLECTSAN=${reflect_expect_reflectsan}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/conformance/check_cmake_config.cmake"
  )
  set_tests_properties(
    "${name}"
    PROPERTIES
      LABELS "unit;conformance"
      TIMEOUT 180
  )
endfunction()

# External add_subdirectory consumer must not inherit Reflect's warning policy.
reflect_add_cmake_config_check(conformance.cmake.consumer_flags consumer)
# libFuzzer builds require Clang; check target compile and link instrumentation.
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  reflect_add_cmake_config_check(conformance.cmake.fuzz_flags fuzz)
endif()
# The standalone C ABI runtime must build as C++17 without module scanning.
reflect_add_cmake_config_check(
  conformance.cmake.reflectsan_runtime_cxx17
  reflectsan
)
# The installed package must configure and run module and C ABI consumers.
reflect_add_cmake_config_check(conformance.cmake.install_package install)
set_tests_properties(
  conformance.cmake.install_package
  PROPERTIES
    TIMEOUT 300
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  add_executable(
    reflect_parse_into_allocation_probe
    parser/parse_into_allocation_probe.cpp
  )
  target_link_libraries(
    reflect_parse_into_allocation_probe
    PRIVATE reflect::reflect
  )
  reflect_enable_project_warnings(reflect_parse_into_allocation_probe)
  target_link_options(
    reflect_parse_into_allocation_probe
    PRIVATE -Wl,--wrap=malloc
  )
  add_test(
    NAME parser.parse_into_allocation_failure
    COMMAND reflect_parse_into_allocation_probe
  )
  set_tests_properties(
    parser.parse_into_allocation_failure
    PROPERTIES
      LABELS "unit;parser"
      TIMEOUT 120
  )

  add_executable(
    reflect_scalar_allocation_probe
    parser/scalar_allocation_probe.cpp
  )
  target_link_libraries(
    reflect_scalar_allocation_probe
    PRIVATE reflect::reflect
  )
  reflect_enable_project_warnings(reflect_scalar_allocation_probe)
  target_link_options(
    reflect_scalar_allocation_probe
    PRIVATE -Wl,--wrap=malloc
  )
  add_test(
    NAME parser.scalar_allocation_failure
    COMMAND reflect_scalar_allocation_probe
  )
  set_tests_properties(
    parser.scalar_allocation_failure
    PROPERTIES
      LABELS "unit;parser"
      TIMEOUT 120
  )

  add_executable(
    reflect_ondemand_allocation_failure_tests
    ondemand/allocation_failure_test.cpp
  )
  target_link_libraries(
    reflect_ondemand_allocation_failure_tests
    PRIVATE reflect::reflect
  )
  target_link_options(
    reflect_ondemand_allocation_failure_tests
    PRIVATE -Wl,--wrap=_Znwm -Wl,--wrap=_Znam
  )
  add_test(
    NAME ondemand.allocation_failure.noexcept_lookups
    COMMAND reflect_ondemand_allocation_failure_tests
  )
  set_tests_properties(
    ondemand.allocation_failure.noexcept_lookups
    PROPERTIES
      LABELS "unit;ondemand"
      TIMEOUT 120
  )
endif()

add_executable(
  reflect_ondemand_allocation_probe
  ondemand/ondemand_allocation_probe.cpp
)
target_link_libraries(
  reflect_ondemand_allocation_probe
  PRIVATE reflect::reflect
)
add_test(
  NAME ondemand.allocation_failure
  COMMAND reflect_ondemand_allocation_probe
)
set_tests_properties(
  ondemand.allocation_failure
  PROPERTIES
    LABELS "unit;ondemand"
    TIMEOUT 120
)

add_executable(
  reflect_dom_allocation_probe
  dom/dom_allocation_probe.cpp
)
target_link_libraries(
  reflect_dom_allocation_probe
  PRIVATE reflect::reflect
)
add_test(
  NAME dom.padded_string_allocation_failure
  COMMAND reflect_dom_allocation_probe
)
set_tests_properties(
  dom.padded_string_allocation_failure
  PROPERTIES
    LABELS "unit;dom"
    TIMEOUT 120
)

add_executable(
  reflect_engine_allocation_failure_test
  engine/allocation_failure_test.cpp
)
target_link_libraries(
  reflect_engine_allocation_failure_test
  PRIVATE reflect::reflect
)
add_test(
  NAME engine.allocation_failure
  COMMAND reflect_engine_allocation_failure_test
)
set_tests_properties(
  engine.allocation_failure
  PROPERTIES
    LABELS "unit;engine"
    TIMEOUT 120
)

add_executable(
  reflect_runtime_allocation_probe
  sanitize/runtime_allocation_probe.cpp
)
target_link_libraries(
  reflect_runtime_allocation_probe
  PRIVATE reflect::reflect
)
reflect_enable_project_warnings(reflect_runtime_allocation_probe)
add_test(
  NAME sanitize.runtime_allocation_failure
  COMMAND reflect_runtime_allocation_probe
)
set_tests_properties(
  sanitize.runtime_allocation_failure
  PROPERTIES
    LABELS "unit;sanitize"
    TIMEOUT 120
)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
   CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$" AND
   CMAKE_SIZEOF_VOID_P EQUAL 8)
  add_executable(
    reflect_witness_fatal_fuzz_allocation_tests
    sanitize/witness_fatal_fuzz_allocation_test.cpp
  )
  target_link_libraries(
    reflect_witness_fatal_fuzz_allocation_tests
    PRIVATE reflect::reflect
  )
  target_compile_definitions(
    reflect_witness_fatal_fuzz_allocation_tests
    PRIVATE REFLECTSAN_TEST_WRAP_NEW=1
  )
  target_link_options(
    reflect_witness_fatal_fuzz_allocation_tests
    PRIVATE "-Wl,--wrap=_Znwm"
  )
  add_test(
    NAME sanitize.witness.fatal_allocation_exit
    COMMAND reflect_witness_fatal_fuzz_allocation_tests fatal-exit-two
  )
  add_test(
    NAME sanitize.witness.fuzz_replay_allocation
    COMMAND reflect_witness_fatal_fuzz_allocation_tests fuzz-replay
  )
  set_tests_properties(
    sanitize.witness.fatal_allocation_exit
    sanitize.witness.fuzz_replay_allocation
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 120
  )
endif()

add_executable(
  reflect_allocation_failure_tests
  sanitize/allocation_failure_test.cpp
)
target_link_libraries(
  reflect_allocation_failure_tests
  PRIVATE reflect::reflect
)
add_test(
  NAME sanitize.allocation_failure
  COMMAND reflect_allocation_failure_tests
)
set_tests_properties(
  sanitize.allocation_failure
  PROPERTIES
    LABELS "unit;sanitize"
    TIMEOUT 120
)

add_executable(
  reflect_conversion_allocation_probe
  builder/conversion_allocation_probe.cpp
)
target_link_libraries(
  reflect_conversion_allocation_probe
  PRIVATE reflect::reflect
)
reflect_enable_project_warnings(reflect_conversion_allocation_probe)
add_test(
  NAME builder.conversion_allocation_failure
  COMMAND reflect_conversion_allocation_probe
)
set_tests_properties(
  builder.conversion_allocation_failure
  PROPERTIES
    LABELS "unit;builder"
    TIMEOUT 120
)

add_executable(
  reflect_pooled_allocator_probe
  engine/pooled_allocator_probe.cpp
  engine/pooled_allocator_probe_alloc.cpp
)
target_link_libraries(
  reflect_pooled_allocator_probe
  PRIVATE reflect::reflect
)
add_test(
  NAME engine.pooled_allocator.disabled_pool_roundtrip
  COMMAND reflect_pooled_allocator_probe
)
set_tests_properties(
  engine.pooled_allocator.disabled_pool_roundtrip
  PROPERTIES
    LABELS "unit;engine"
    TIMEOUT 120
)

add_executable(
  reflect_lazy_scan_allocation_probe
  ondemand/lazy_scan_allocation_probe.cpp
)
target_link_libraries(
  reflect_lazy_scan_allocation_probe
  PRIVATE reflect::reflect
)
add_test(
  NAME ondemand.lazy_scan_allocation_failure
  COMMAND reflect_lazy_scan_allocation_probe
)
set_tests_properties(
  ondemand.lazy_scan_allocation_failure
  PROPERTIES
    LABELS "unit;ondemand"
    TIMEOUT 120
)

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
  set(reflectsan_max_size_t "18446744073709551615")
else()
  set(reflectsan_max_size_t "4294967295")
endif()
add_test(
  NAME cmake.reflectsan_options
  COMMAND
    "${CMAKE_COMMAND}"
    "-DREFLECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
    "-DTEST_BINARY_ROOT=${CMAKE_BINARY_DIR}/reflectsan-option-tests"
    "-DTEST_GENERATOR=${CMAKE_GENERATOR}"
    "-DTEST_C_COMPILER=${CMAKE_C_COMPILER}"
    "-DTEST_CXX_COMPILER=${CMAKE_CXX_COMPILER}"
    "-DTEST_MAX_SIZE_T=${reflectsan_max_size_t}"
    -DTEST_CONFIGURED=1
    -P "${PROJECT_SOURCE_DIR}/tests/cmake/reflectsan_options_test.cmake"
)
set_tests_properties(
  cmake.reflectsan_options
  PROPERTIES
    LABELS "unit;build"
    TIMEOUT 120
)

add_executable(
  reflect_builder_allocation_probe
  builder/allocation_probe.cpp
)
target_link_libraries(
  reflect_builder_allocation_probe
  PRIVATE reflect::reflect
)
add_test(
  NAME builder.allocation_safety
  COMMAND reflect_builder_allocation_probe
)
set_tests_properties(
  builder.allocation_safety
  PROPERTIES
    LABELS "unit;builder"
    TIMEOUT 120
)

add_executable(
  reflect_builder_allocation_failure_tests
  builder/allocation_failure_test.cpp
)
target_link_libraries(
  reflect_builder_allocation_failure_tests
  PRIVATE reflect::reflect
)
add_test(
  NAME builder.allocation_failure
  COMMAND reflect_builder_allocation_failure_tests
)
set_tests_properties(
  builder.allocation_failure
  PROPERTIES
    LABELS "unit;builder"
    TIMEOUT 120
)

add_executable(
  reflect_io_allocation_failure_tests
  builder/io_allocation_failure_test.cpp
)
target_link_libraries(
  reflect_io_allocation_failure_tests
  PRIVATE reflect::reflect
)
add_test(
  NAME builder.io_allocation_failure
  COMMAND reflect_io_allocation_failure_tests
)
set_tests_properties(
  builder.io_allocation_failure
  PROPERTIES
    LABELS "unit;builder"
    TIMEOUT 120
)

if(TARGET reflectsan_rt)
  add_executable(
    reflectsan_rt_c_tests
    sanitize/reflectsan_rt_c_test.c
  )
  set_target_properties(
    reflectsan_rt_c_tests
    PROPERTIES
      C_STANDARD 11
      C_STANDARD_REQUIRED ON
      C_EXTENSIONS OFF
      LINKER_LANGUAGE CXX
  )
  target_link_libraries(reflectsan_rt_c_tests PRIVATE reflectsan_rt)
  target_compile_definitions(
    reflectsan_rt_c_tests
    PRIVATE
      REFLECTSAN_TEST_MODE="${REFLECTSAN_MODE}"
      REFLECTSAN_TEST_QUARANTINE_BYTES=${REFLECTSAN_QUARANTINE_BYTES}ULL
      REFLECTSAN_TEST_REPORT_LIMIT=${REFLECTSAN_REPORT_LIMIT}ULL
  )
  add_test(NAME sanitize.rt.c_abi COMMAND reflectsan_rt_c_tests)

  add_executable(
    reflectsan_rt_parity_tests
    sanitize/reflectsan_rt_parity.cpp
  )
  target_link_libraries(
    reflectsan_rt_parity_tests
    PRIVATE reflect::reflect reflectsan_rt
  )
  reflect_enable_project_warnings(reflectsan_rt_parity_tests)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND
     CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$" AND
     CMAKE_SIZEOF_VOID_P EQUAL 8)
    target_compile_definitions(
      reflectsan_rt_parity_tests
      PRIVATE REFLECTSAN_TEST_WRAP_NEW=1
    )
    target_link_options(
      reflectsan_rt_parity_tests
      PRIVATE "-Wl,--wrap=_Znwm"
    )
  endif()
  add_test(NAME sanitize.rt.abi_parity COMMAND reflectsan_rt_parity_tests)

  set_tests_properties(
    sanitize.rt.c_abi
    sanitize.rt.abi_parity
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 120
  )

  add_executable(
    reflectsan_artifact_probe
    sanitize/artifact_probe.cpp
  )
  target_link_libraries(reflectsan_artifact_probe PRIVATE reflect::reflect)
  reflect_enable_project_warnings(reflectsan_artifact_probe)
  add_test(
    NAME sanitize.artifacts.full
    COMMAND reflectsan_artifact_probe
      "${CMAKE_BINARY_DIR}/reflectsan-artifacts/full" full
  )
  add_test(
    NAME sanitize.artifacts.fuzz
    COMMAND reflectsan_artifact_probe
      "${CMAKE_BINARY_DIR}/reflectsan-artifacts/fuzz" fuzz
  )
  set_tests_properties(
    sanitize.artifacts.full
    sanitize.artifacts.fuzz
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 120
  )

  add_executable(
    reflectsan_rt_replay_allocation_tests
    sanitize/replay_allocation_test.cpp
  )
  target_link_libraries(
    reflectsan_rt_replay_allocation_tests
    PRIVATE reflectsan_rt
  )
  add_test(
    NAME sanitize.rt.replay_allocation
    COMMAND reflectsan_rt_replay_allocation_tests
  )
  set_tests_properties(
    sanitize.rt.replay_allocation
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 120
  )
endif()
