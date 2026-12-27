set(REFLECT_FUZZ_TARGETS
  fuzz_json_dom_clean
  fuzz_json_ondemand
  fuzz_json_stream_patch
  fuzz_json_typed_builder
)

foreach(target IN LISTS REFLECT_FUZZ_TARGETS)
  add_executable(${target} ${target}.cpp fuzz_runtime.cpp)
  target_link_libraries(${target} PRIVATE reflect::reflect)
  target_compile_features(${target} PRIVATE cxx_std_26)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
      target_compile_options(${target} PRIVATE -fsanitize=fuzzer-no-link)
      target_link_options(${target} PRIVATE -fsanitize=fuzzer)
    else()
      target_link_options(${target} PRIVATE -fsanitize=fuzzer,address,undefined)
    endif()
  else()
    message(FATAL_ERROR "REFLECT_BUILD_FUZZERS requires Clang with libFuzzer")
  endif()
endforeach()
