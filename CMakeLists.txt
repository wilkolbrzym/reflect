cmake_minimum_required(VERSION 4.0)

project(
  reflect
  VERSION 0.1.0
  DESCRIPTION "Experimental C++26 engine and format modules"
  LANGUAGES C CXX
)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(REFLECT_BUILD_TESTS "Build the Reflect test suite" ON)
option(REFLECT_BUILD_EXAMPLES "Build the Reflect examples" ON)
option(REFLECT_BUILD_BENCHMARKS "Build the Reflect benchmarks" ON)
option(REFLECT_BUILD_FUZZERS "Build Clang libFuzzer harnesses" OFF)
option(REFLECT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(reflect)
add_library(reflect::reflect ALIAS reflect)

set(REFLECT_MODULE_SOURCES
  src/simd/common.cppm
  src/simd/swar.cppm
  src/simd/simd.cppm
  src/engine/engine.cppm
  src/engine/reflection.cppm
  src/engine/format.cppm
  src/sanitize/core.cppm
  src/sanitize/runtime.cppm
  src/sanitize/sanitize.cppm
  src/formats/json/scanner.cppm
  src/formats/json/clean.cppm
  src/formats/json/ondemand.cppm
  src/formats/json/stream.cppm
  src/formats/json/validate.cppm
  src/formats/json/lexer.cppm
  src/formats/json/parser.cppm
  src/formats/json/serializer.cppm
  src/formats/json/reflect.cppm
  src/formats/json/builder.cppm
  src/formats/json/io.cppm
  src/formats/json/patch.cppm
  src/formats/json/json.cppm
  src/reflect.cppm
)

if(CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86|X86)$")
  list(
    APPEND
    REFLECT_MODULE_SOURCES
    src/simd/sse2.cppm
    src/simd/sse42.cppm
    src/simd/avx2.cppm
    src/simd/avx512.cppm
  )
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(
      src/simd/sse42.cppm
      PROPERTIES COMPILE_OPTIONS "-msse4.2"
    )
    set_source_files_properties(
      src/simd/avx2.cppm
      PROPERTIES COMPILE_OPTIONS "-mavx2"
    )
    set_source_files_properties(
      src/simd/avx512.cppm
      PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx512bw"
    )
  endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64|armv8.*)$")
  list(APPEND REFLECT_MODULE_SOURCES src/simd/neon.cppm)
endif()

target_sources(
  reflect
  PUBLIC
    FILE_SET CXX_MODULES
    FILES ${REFLECT_MODULE_SOURCES}
)

target_compile_features(reflect PUBLIC cxx_std_26)

if(MSVC)
  target_compile_options(reflect PUBLIC /W4 /permissive- /Zc:__cplusplus /utf-8)
  if(REFLECT_WARNINGS_AS_ERRORS)
    target_compile_options(reflect PUBLIC /WX)
  endif()
else()
  target_compile_options(
    reflect
    PUBLIC
      -Wall
      -Wextra
      -Wpedantic
      -Wconversion
      -Wsign-conversion
      -Wshadow
      -Wold-style-cast
      -Wnon-virtual-dtor
      -Woverloaded-virtual
      -Wformat=2
      -Wimplicit-fallthrough
      -Wundef
  )
  if(REFLECT_WARNINGS_AS_ERRORS)
    target_compile_options(reflect PUBLIC -Werror)
  endif()
endif()

if(REFLECT_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
  enable_testing()
  add_subdirectory(tests)
endif()

if(REFLECT_BUILD_EXAMPLES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt")
  add_subdirectory(examples)
endif()

if(REFLECT_BUILD_BENCHMARKS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt")
  add_subdirectory(benchmarks)
endif()

if(REFLECT_BUILD_FUZZERS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/CMakeLists.txt")
  add_subdirectory(tests/fuzz)
endif()
