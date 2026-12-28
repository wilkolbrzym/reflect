set(REFLECT_FUZZ_TARGETS
  fuzz_json_dom_clean
  fuzz_json_ondemand
  fuzz_json_stream_patch
  fuzz_json_typed_builder
)

# libFuzzer needs SanitizerCoverage counters in both the harnesses and the
# library code they exercise. Without fuzzer-no-link on compile steps the
# runner reports "no interesting inputs were found" and cannot guide mutations.
# Instrument a dedicated library copy so ordinary test, example, and tool
# targets keep linking the uninstrumented archive without SanitizerCoverage
# runtime dependencies.
if(NOT CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  message(FATAL_ERROR "REFLECT_BUILD_FUZZERS requires Clang with libFuzzer")
endif()
target_compile_options(reflect_fuzz PRIVATE -fsanitize=fuzzer-no-link)

foreach(target IN LISTS REFLECT_FUZZ_TARGETS)
  add_executable(${target} ${target}.cpp fuzz_runtime.cpp)
  target_link_libraries(${target} PRIVATE reflect_fuzz)
  target_compile_features(${target} PRIVATE cxx_std_26)
  target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
  if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
    target_link_options(${target} PRIVATE -fsanitize=fuzzer)
  else()
    target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
  endif()
endforeach()
