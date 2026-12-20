cmake_minimum_required(VERSION 4.0)

project(
  reflect
  VERSION 0.1.0
  DESCRIPTION "Experimental C++26 engine and format modules"
  LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 26)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(REFLECT_BUILD_TESTS "Build the Reflect test suite" ON)
option(REFLECT_BUILD_EXAMPLES "Build the Reflect examples" ON)
option(REFLECT_BUILD_BENCHMARKS "Build the Reflect benchmarks" ON)
option(REFLECT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)

add_library(reflect)
add_library(reflect::reflect ALIAS reflect)

target_sources(
  reflect
  PUBLIC
    FILE_SET CXX_MODULES
    FILES
      src/engine/engine.cppm
      src/engine/reflection.cppm
      src/formats/json/lexer.cppm
      src/formats/json/parser.cppm
      src/formats/json/serializer.cppm
      src/formats/json/reflect.cppm
      src/formats/json/json.cppm
      src/reflect.cppm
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
