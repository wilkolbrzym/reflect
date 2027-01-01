set(REFLECT_FUZZ_TARGETS
  fuzz_beve
  fuzz_json_dom_clean
  fuzz_json_ondemand
  fuzz_json_stream_patch
  fuzz_json_typed_builder
)

# libFuzzer needs SanitizerCoverage counters in both the harnesses and the
# library code they exercise. Without fuzzer-no-link on compile steps the
# runner reports "no interesting inputs were found" and cannot guide mutations.
# AddressSanitizer and UndefinedBehaviorSanitizer instrumentation must also be
# enabled at compile time, not only on the link line, so fuzzer builds are
# self-contained when REFLECT_BUILD_FUZZERS=ON is set without global
# CMAKE_CXX_FLAGS. Instrument a dedicated library copy so ordinary test,
# example, and tool targets keep linking the uninstrumented archive without
# sanitizer runtime dependencies.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "REFLECT_BUILD_FUZZERS requires Clang with libFuzzer")
endif()

if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
  set(REFLECT_FUZZ_COMPILE_OPTIONS -fsanitize=fuzzer-no-link)
  set(REFLECT_FUZZ_LINK_OPTIONS -fsanitize=fuzzer)
else()
  set(REFLECT_FUZZ_COMPILE_OPTIONS
      -fsanitize=fuzzer-no-link,address,undefined)
  set(REFLECT_FUZZ_LINK_OPTIONS -fsanitize=fuzzer,address,undefined)
endif()

target_compile_options(reflect_fuzz PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})

foreach(target IN LISTS REFLECT_FUZZ_TARGETS)
  add_executable(${target} ${target}.cpp fuzz_runtime.cpp)
  target_link_libraries(${target} PRIVATE reflect_fuzz)
  target_compile_features(${target} PRIVATE cxx_std_26)
  reflect_enable_project_warnings(${target})
  target_compile_options(${target} PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})
  target_link_options(${target} PRIVATE ${REFLECT_FUZZ_LINK_OPTIONS})
endforeach()
