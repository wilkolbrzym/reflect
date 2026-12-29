# Cross-compilation toolchain for aarch64 Linux (NEON benchmarks).
#
# Uses matching GCC 16 or newer aarch64 cross compilers. AARCH64_CC and
# AARCH64_CXX override the C and C++ drivers; otherwise versioned drivers are
# preferred over unversioned ones. GCC 14 and older are rejected because the
# archive GCC 14 cross compiler has a named-module TLS guard linking bug on
# this codebase. Binaries are linked statically so they can run under
# qemu-aarch64 without a target sysroot.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

function(reflect_aarch64_require_gcc16 driver role version_out)
  execute_process(
    COMMAND "${driver}" -dumpversion
    RESULT_VARIABLE result
    OUTPUT_VARIABLE version
    ERROR_VARIABLE error
    OUTPUT_STRIP_TRAILING_WHITESPACE
  )
  if(NOT "${result}" STREQUAL "0")
    message(
      FATAL_ERROR
      "Unable to query the aarch64 ${role} compiler '${driver}' "
      "(exit ${result}: ${error}). Set AARCH64_CC and AARCH64_CXX to GCC 16 "
      "or newer aarch64 cross compilers."
    )
  endif()
  if(NOT version MATCHES "^([0-9]+)")
    message(
      FATAL_ERROR
      "Unable to determine the aarch64 ${role} compiler version from "
      "'${driver}' (got '${version}'). Set AARCH64_CC and AARCH64_CXX to "
      "GCC 16 or newer aarch64 cross compilers."
    )
  endif()
  set(major "${CMAKE_MATCH_1}")
  if(major LESS 16)
    message(
      FATAL_ERROR
      "The aarch64 ${role} compiler '${driver}' reports GCC ${version}; "
      "GCC 16 or newer is required. GCC 14 and older fail to link named "
      "modules on this codebase. Install the GCC 16 cross toolchain or set "
      "AARCH64_CC and AARCH64_CXX to matching GCC 16 drivers."
    )
  endif()
  set("${version_out}" "${version}" PARENT_SCOPE)
  set("${version_out}_MAJOR" "${major}" PARENT_SCOPE)
endfunction()

if(DEFINED ENV{AARCH64_CXX} AND NOT "$ENV{AARCH64_CXX}" STREQUAL "")
  set(REFLECT_AARCH64_CXX "$ENV{AARCH64_CXX}")
  if(NOT IS_ABSOLUTE "${REFLECT_AARCH64_CXX}")
    find_program(_reflect_aarch64_cxx_override NAMES "${REFLECT_AARCH64_CXX}")
    if(NOT _reflect_aarch64_cxx_override)
      message(
        FATAL_ERROR
        "AARCH64_CXX='${REFLECT_AARCH64_CXX}' was not found; set it to a "
        "GCC 16 or newer aarch64 C++ cross compiler."
      )
    endif()
    set(REFLECT_AARCH64_CXX "${_reflect_aarch64_cxx_override}")
  elseif(NOT EXISTS "${REFLECT_AARCH64_CXX}")
    message(
      FATAL_ERROR
      "AARCH64_CXX='${REFLECT_AARCH64_CXX}' does not exist; set it to a "
      "GCC 16 or newer aarch64 C++ cross compiler."
    )
  endif()
else()
  find_program(
    REFLECT_AARCH64_CXX
    NAMES
      aarch64-linux-gnu-g++-16
      g++-16-aarch64-linux-gnu
      aarch64-linux-gnu-g++
  )
  if(NOT REFLECT_AARCH64_CXX)
    message(
      FATAL_ERROR
      "No aarch64 GCC 16 C++ cross compiler found. Install "
      "aarch64-linux-gnu-g++-16 (or set AARCH64_CXX to a GCC 16 or newer "
      "aarch64 C++ driver); GCC 14 and older are not supported."
    )
  endif()
endif()

if(DEFINED ENV{AARCH64_CC} AND NOT "$ENV{AARCH64_CC}" STREQUAL "")
  set(REFLECT_AARCH64_CC "$ENV{AARCH64_CC}")
  if(NOT IS_ABSOLUTE "${REFLECT_AARCH64_CC}")
    find_program(_reflect_aarch64_cc_override NAMES "${REFLECT_AARCH64_CC}")
    if(NOT _reflect_aarch64_cc_override)
      message(
        FATAL_ERROR
        "AARCH64_CC='${REFLECT_AARCH64_CC}' was not found; set it to a "
        "GCC 16 or newer aarch64 C cross compiler."
      )
    endif()
    set(REFLECT_AARCH64_CC "${_reflect_aarch64_cc_override}")
  elseif(NOT EXISTS "${REFLECT_AARCH64_CC}")
    message(
      FATAL_ERROR
      "AARCH64_CC='${REFLECT_AARCH64_CC}' does not exist; set it to a "
      "GCC 16 or newer aarch64 C cross compiler."
    )
  endif()
else()
  find_program(
    REFLECT_AARCH64_CC
    NAMES
      aarch64-linux-gnu-gcc-16
      gcc-16-aarch64-linux-gnu
      aarch64-linux-gnu-gcc
  )
  if(NOT REFLECT_AARCH64_CC)
    message(
      FATAL_ERROR
      "No aarch64 GCC 16 C cross compiler found. Install "
      "aarch64-linux-gnu-gcc-16 (or set AARCH64_CC to a GCC 16 or newer "
      "aarch64 C driver); GCC 14 and older are not supported."
    )
  endif()
endif()

reflect_aarch64_require_gcc16(
  "${REFLECT_AARCH64_CC}" "C" REFLECT_AARCH64_CC_VERSION
)
reflect_aarch64_require_gcc16(
  "${REFLECT_AARCH64_CXX}" "C++" REFLECT_AARCH64_CXX_VERSION
)

if(NOT "${REFLECT_AARCH64_CC_VERSION_MAJOR}" STREQUAL
   "${REFLECT_AARCH64_CXX_VERSION_MAJOR}")
  message(
    FATAL_ERROR
    "The aarch64 C compiler '${REFLECT_AARCH64_CC}' (GCC "
    "${REFLECT_AARCH64_CC_VERSION}) and C++ compiler "
    "'${REFLECT_AARCH64_CXX}' (GCC ${REFLECT_AARCH64_CXX_VERSION}) must use "
    "the same GCC major version. Set AARCH64_CC and AARCH64_CXX to matching "
    "GCC 16 drivers."
  )
endif()

set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CC}")
set(CMAKE_CXX_COMPILER "${REFLECT_AARCH64_CXX}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
