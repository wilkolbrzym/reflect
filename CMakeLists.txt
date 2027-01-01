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

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

set(
  REFLECT_INSTALL_CMAKEDIR
  "${CMAKE_INSTALL_LIBDIR}/cmake/Reflect"
  CACHE STRING "Install destination for the Reflect CMake package files"
)

option(REFLECT_BUILD_TESTS "Build the Reflect test suite" ON)
option(REFLECT_BUILD_EXAMPLES "Build the Reflect examples" ON)
option(REFLECT_BUILD_BENCHMARKS "Build the Reflect benchmarks" ON)
option(REFLECT_BUILD_FUZZERS "Build Clang libFuzzer harnesses" OFF)
option(REFLECT_BUILD_TOOLS "Build optional developer tools" OFF)
option(
  REFLECT_ENABLE_AVX2_MODULES
  "Compile the JSON scanner and parser modules and their importers with -mavx2"
  OFF
)
option(REFLECT_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
option(
  REFLECTSAN_ENABLE
  "Enable the ReflectSan sanitizer build configuration defaults"
  OFF
)
option(
  REFLECTSAN_WITNESS
  "Enable Reflect-aware witness hook calls in sanitizer builds"
  OFF
)
set(
  REFLECTSAN_MODE
  "full"
  CACHE STRING "Default ReflectSan runtime mode (fast, full, fuzz, ci)"
)
set(
  REFLECTSAN_QUARANTINE_BYTES
  "1048576"
  CACHE STRING "Default ReflectSan quarantine capacity in bytes"
)
set(
  REFLECTSAN_REPORT_LIMIT
  "256"
  CACHE STRING "Default ReflectSan report entry cap"
)
set(
  REFLECTSAN_PLUGIN
  "OFF"
  CACHE STRING "ReflectSan compiler pass plugin target (OFF or clang)"
)

if(NOT REFLECTSAN_PLUGIN MATCHES "^(OFF|clang)$")
  message(FATAL_ERROR "REFLECTSAN_PLUGIN must be OFF or clang")
endif()

function(reflectsan_validate_size_option option_name value allow_zero)
  if(NOT "${value}" MATCHES "^(0|[1-9][0-9]*)$")
    message(
      FATAL_ERROR
        "${option_name} must be a decimal integer without leading zeros"
    )
  endif()
  if(NOT allow_zero AND "${value}" STREQUAL "0")
    message(FATAL_ERROR "${option_name} must be a positive integer")
  endif()
  if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(max_value "18446744073709551615")
  else()
    set(max_value "4294967295")
  endif()
  string(LENGTH "${value}" value_length)
  string(LENGTH "${max_value}" max_length)
  if(value_length GREATER max_length OR
     (value_length EQUAL max_length AND "${value}" STRGREATER "${max_value}"))
    message(FATAL_ERROR "${option_name} exceeds the size_t range")
  endif()
endfunction()

if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
  if(NOT REFLECTSAN_MODE MATCHES "^(fast|full|fuzz|ci)$")
    message(FATAL_ERROR "REFLECTSAN_MODE must be fast, full, fuzz, or ci")
  endif()
  reflectsan_validate_size_option(
    REFLECTSAN_QUARANTINE_BYTES "${REFLECTSAN_QUARANTINE_BYTES}" TRUE
  )
  reflectsan_validate_size_option(
    REFLECTSAN_REPORT_LIMIT "${REFLECTSAN_REPORT_LIMIT}" FALSE
  )
endif()

add_library(reflect)
add_library(reflect::reflect ALIAS reflect)

set(REFLECT_MODULE_SOURCES
  src/simd/common.cppm
  src/simd/swar.cppm
  src/simd/simd.cppm
  src/engine/engine.cppm
  src/engine/reflection.cppm
  src/engine/format.cppm
  src/format/format.cppm
  src/sanitize/core.cppm
  src/sanitize/runtime.cppm
  src/sanitize/shadow.cppm
  src/sanitize/sanitize.cppm
  src/formats/json/scanner.cppm
  src/formats/json/clean.cppm
  src/formats/json/ondemand.cppm
  src/formats/json/stream.cppm
  src/formats/json/validate.cppm
  src/formats/json/lazy_scan.cppm
  src/formats/json/lexer.cppm
  src/formats/json/parser.cppm
  src/formats/json/float_format.cppm
  src/formats/json/serializer.cppm
  src/formats/json/reflect.cppm
  src/formats/json/builder.cppm
  src/formats/json/io.cppm
  src/formats/json/patch.cppm
  src/formats/json/pointer.cppm
  src/formats/json/dom.cppm
  src/formats/json/format.cppm
  src/formats/json/json.cppm
  src/formats/beve/parser.cppm
  src/formats/beve/serializer.cppm
  src/formats/beve/format.cppm
  src/formats/beve/beve.cppm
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
  # Compile x86 intrinsic kernels in private module implementation units so
  # installed module interfaces stay free of target-dependent attributes and
  # per-source compiler flags.
  set(
    REFLECT_SIMD_IMPLEMENTATION_SOURCES
    src/simd/sse2_impl.cpp
    src/simd/sse42_impl.cpp
    src/simd/avx2_impl.cpp
    src/simd/avx512_impl.cpp
  )
  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set_source_files_properties(
      src/simd/sse42_impl.cpp
      PROPERTIES COMPILE_OPTIONS "-msse4.2"
    )
    set_source_files_properties(
      src/simd/avx2_impl.cpp
      PROPERTIES COMPILE_OPTIONS "-mavx2"
    )
    set_source_files_properties(
      src/simd/avx512_impl.cpp
      PROPERTIES COMPILE_OPTIONS "-mavx512f;-mavx512bw"
    )
  endif()
  if(CMAKE_SIZEOF_VOID_P EQUAL 4 AND
     CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
    set_source_files_properties(
      src/simd/sse2_impl.cpp
      PROPERTIES COMPILE_OPTIONS "-msse2"
    )
  endif()
elseif(CMAKE_SYSTEM_PROCESSOR MATCHES "^(aarch64|arm64|ARM64|armv8.*)$")
  list(APPEND REFLECT_MODULE_SOURCES src/simd/neon.cppm)
endif()

# Dedicated fast-path coverage build: compile the JSON scanner and parser
# modules with -mavx2 so the scanner __AVX2__ event-writer and number
# validator blocks are part of the build under test. Module importers share
# the AVX calling convention, so the option propagates -mavx2 to the reflect
# target and its dependents. The default configuration leaves these blocks
# disabled and keeps the library executable on x86 hosts without AVX2.
if(REFLECT_ENABLE_AVX2_MODULES AND NOT CMAKE_SYSTEM_PROCESSOR MATCHES "^(x86_64|AMD64|amd64|i[3-6]86|X86)$")
  message(FATAL_ERROR "REFLECT_ENABLE_AVX2_MODULES requires an x86 processor")
endif()
if(REFLECT_ENABLE_AVX2_MODULES AND NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
  message(FATAL_ERROR "REFLECT_ENABLE_AVX2_MODULES requires GCC or Clang")
endif()
if(REFLECT_ENABLE_AVX2_MODULES)
  target_compile_options(reflect PUBLIC -mavx2)
endif()

# Apply Reflect's warning policy privately so project targets keep
# warnings-as-errors while consumers linking reflect::reflect do not inherit
# warning flags or -Werror as usage requirements.
function(reflect_enable_project_warnings target)
  if(MSVC)
    set(reflect_warning_options /W4 /permissive- /Zc:__cplusplus /utf-8)
    target_compile_options(
      ${target}
      PRIVATE "$<BUILD_INTERFACE:${reflect_warning_options}>"
    )
    if(REFLECT_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE "$<BUILD_INTERFACE:/WX>")
    endif()
  else()
    set(
      reflect_warning_options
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
    target_compile_options(
      ${target}
      PRIVATE "$<BUILD_INTERFACE:${reflect_warning_options}>"
    )
    if(REFLECT_WARNINGS_AS_ERRORS)
      target_compile_options(${target} PRIVATE "$<BUILD_INTERFACE:-Werror>")
    endif()
  endif()
endfunction()

# Shared configuration for the default library and the instrumented fuzzer
# build of the same sources. Keeping the source list and public build
# properties in one place ensures both targets expose identical interfaces.
function(reflect_configure_library target)
  set(module_sources "")
  foreach(source IN LISTS REFLECT_MODULE_SOURCES)
    list(APPEND module_sources "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
  endforeach()
  target_sources(
    ${target}
    PUBLIC
      FILE_SET CXX_MODULES
      FILES ${module_sources}
  )

  target_sources(
    ${target}
    PRIVATE
      "${CMAKE_CURRENT_SOURCE_DIR}/src/sanitize/runtime_impl.cpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/formats/json/scanner_impl.cpp"
      "${CMAKE_CURRENT_SOURCE_DIR}/src/formats/json/float_format_tables.cpp"
  )
  if(REFLECT_SIMD_IMPLEMENTATION_SOURCES)
    set(simd_implementation_sources "")
    foreach(source IN LISTS REFLECT_SIMD_IMPLEMENTATION_SOURCES)
      list(APPEND simd_implementation_sources
           "${CMAKE_CURRENT_SOURCE_DIR}/${source}")
    endforeach()
    target_sources(${target} PRIVATE ${simd_implementation_sources})
  endif()

  target_compile_features(${target} PUBLIC cxx_std_26)

  if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
    target_compile_definitions(
      ${target}
      PUBLIC
        REFLECTSAN_ENABLED=1
        REFLECTSAN_DEFAULT_MODE="${REFLECTSAN_MODE}"
        REFLECTSAN_QUARANTINE_BYTES=${REFLECTSAN_QUARANTINE_BYTES}ULL
        REFLECTSAN_REPORT_LIMIT=${REFLECTSAN_REPORT_LIMIT}ULL
    )
  endif()
  if(REFLECTSAN_WITNESS)
    target_compile_definitions(${target} PUBLIC REFLECTSAN_WITNESS=1)
  endif()

  reflect_enable_project_warnings(${target})

  if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU" AND
     CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
    # GCC 16 snapshot builds (PPA 16-20260315) ICE in nonnull_arg_p during
    # ealias when optimizing synthesized memcpy calls. Disabling the memcpy
    # builtin fixes the library and its dependents without affecting other
    # compilers.
    target_compile_options(${target} PUBLIC -fno-builtin-memcpy)
  endif()
endfunction()

reflect_configure_library(reflect)

if(REFLECTSAN_ENABLE OR REFLECTSAN_WITNESS)
  add_library(reflectsan_rt STATIC runtime/reflectsan_rt.cpp)
  add_library(reflect::reflectsan_rt ALIAS reflectsan_rt)
  set_target_properties(
    reflectsan_rt
    PROPERTIES
      CXX_STANDARD 17
      CXX_STANDARD_REQUIRED ON
      CXX_EXTENSIONS OFF
      CXX_SCAN_FOR_MODULES OFF
  )
  target_include_directories(
    reflectsan_rt
    PUBLIC
      "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/runtime>"
      "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>"
  )
  target_compile_definitions(
    reflectsan_rt
    PRIVATE
      REFLECTSAN_ENABLED=1
      REFLECTSAN_DEFAULT_MODE="${REFLECTSAN_MODE}"
      REFLECTSAN_QUARANTINE_BYTES=${REFLECTSAN_QUARANTINE_BYTES}ULL
      REFLECTSAN_REPORT_LIMIT=${REFLECTSAN_REPORT_LIMIT}ULL
  )
  reflect_enable_project_warnings(reflectsan_rt)
endif()

install(
  TARGETS reflect
  EXPORT ReflectTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  FILE_SET CXX_MODULES DESTINATION ${REFLECT_INSTALL_CMAKEDIR}/modules
)

if(TARGET reflectsan_rt)
  install(FILES runtime/reflectsan_rt.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
  install(
    TARGETS reflectsan_rt
    EXPORT ReflectTargets
    ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
    LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  )
endif()

configure_package_config_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ReflectConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/ReflectConfig.cmake"
  INSTALL_DESTINATION ${REFLECT_INSTALL_CMAKEDIR}
)
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/ReflectConfigVersion.cmake"
  VERSION ${PROJECT_VERSION}
  COMPATIBILITY SameMajorVersion
)
install(
  FILES
    "${CMAKE_CURRENT_BINARY_DIR}/ReflectConfig.cmake"
    "${CMAKE_CURRENT_BINARY_DIR}/ReflectConfigVersion.cmake"
  DESTINATION ${REFLECT_INSTALL_CMAKEDIR}
)
install(
  EXPORT ReflectTargets
  FILE ReflectTargets.cmake
  NAMESPACE reflect::
  DESTINATION ${REFLECT_INSTALL_CMAKEDIR}
  CXX_MODULES_DIRECTORY modules
)

if(REFLECT_BUILD_TESTS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/CMakeLists.txt")
  enable_testing()
  add_subdirectory(tests)
endif()

if(REFLECTSAN_PLUGIN STREQUAL "clang")
  add_subdirectory(tools/reflectsan_plugin)
endif()

if(REFLECT_BUILD_TOOLS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tools/CMakeLists.txt")
  add_subdirectory(tools)
endif()

if(REFLECT_BUILD_EXAMPLES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt")
  add_subdirectory(examples)
endif()

if(REFLECT_BUILD_BENCHMARKS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/benchmarks/CMakeLists.txt")
  add_subdirectory(benchmarks)
endif()

if(REFLECT_BUILD_FUZZERS AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/fuzz/CMakeLists.txt")
  add_library(reflect_fuzz)
  reflect_configure_library(reflect_fuzz)
  if(REFLECT_ENABLE_AVX2_MODULES)
    target_compile_options(reflect_fuzz PUBLIC -mavx2)
  endif()
  add_subdirectory(tests/fuzz)
endif()
