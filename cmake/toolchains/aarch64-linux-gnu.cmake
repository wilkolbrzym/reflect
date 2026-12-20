# Cross-compilation toolchain for aarch64 Linux (NEON benchmarks).
#
# Selects a distro aarch64 cross compiler (aarch64-linux-gnu-g++-16,
# -14, or the unversioned driver) unless AARCH64_CXX is set in the
# environment. Binaries are linked statically so they can run under
# qemu-aarch64 without a target sysroot.

set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

if(DEFINED ENV{AARCH64_CXX} AND NOT "$ENV{AARCH64_CXX}" STREQUAL "")
  set(REFLECT_AARCH64_CXX "$ENV{AARCH64_CXX}")
else()
  find_program(REFLECT_AARCH64_CXX
    NAMES aarch64-linux-gnu-g++-16 aarch64-linux-gnu-g++-14 aarch64-linux-gnu-g++
    REQUIRED
  )
endif()

set(CMAKE_C_COMPILER "${REFLECT_AARCH64_CXX}")
set(CMAKE_CXX_COMPILER "${REFLECT_AARCH64_CXX}")
set(CMAKE_EXE_LINKER_FLAGS_INIT "-static")
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)
