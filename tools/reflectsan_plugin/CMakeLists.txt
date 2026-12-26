# ReflectSan compiler pass prototype (optional, never built by default).

find_package(LLVM REQUIRED CONFIG)
if(NOT LLVM_PACKAGE_VERSION MATCHES "^23\\.")
  message(
    FATAL_ERROR
      "REFLECTSAN_PLUGIN=clang requires LLVM 23 headers, found ${LLVM_PACKAGE_VERSION}"
  )
endif()
message(
  STATUS
    "ReflectSan plugin: using LLVM ${LLVM_PACKAGE_VERSION} from ${LLVM_DIR}"
)

find_program(
  REFLECTSAN_CLANGXX
  NAMES clang++-23
  HINTS "${LLVM_TOOLS_BINARY_DIR}" /usr/bin
)
if(NOT REFLECTSAN_CLANGXX)
  message(FATAL_ERROR "REFLECTSAN_PLUGIN=clang requires clang++-23")
endif()

separate_arguments(REFLECTSAN_LLVM_DEFINITIONS NATIVE_COMMAND
                   "${LLVM_DEFINITIONS}")

add_library(reflectsan_plugin MODULE reflectsan_pass.cpp)
set_target_properties(
  reflectsan_plugin
  PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
target_include_directories(reflectsan_plugin SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS})
target_compile_options(
  reflectsan_plugin PRIVATE ${REFLECTSAN_LLVM_DEFINITIONS}
)
if(MSVC)
  target_compile_options(reflectsan_plugin PRIVATE /W4 /WX)
else()
  target_compile_options(
    reflectsan_plugin
    PRIVATE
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
      -Werror
  )
endif()
target_link_libraries(reflectsan_plugin PRIVATE LLVM)

add_library(
  reflectsan_plugin_rt STATIC
  runtime/reflectsan_plugin_rt.cpp
)
set_target_properties(
  reflectsan_plugin_rt
  PROPERTIES
    CXX_STANDARD 17
    CXX_STANDARD_REQUIRED ON
    CXX_EXTENSIONS OFF
)
if(MSVC)
  target_compile_options(reflectsan_plugin_rt PRIVATE /W4 /WX)
else()
  target_compile_options(
    reflectsan_plugin_rt
    PRIVATE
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
      -Werror
  )
endif()

if(REFLECT_BUILD_TESTS)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(
    NAME sanitize.plugin.check
    COMMAND
      "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_SOURCE_DIR}/tests/check_plugin.py"
      --clang "${REFLECTSAN_CLANGXX}"
      --plugin "$<TARGET_FILE:reflectsan_plugin>"
      --runtime "$<TARGET_FILE:reflectsan_plugin_rt>"
      --fixture "${CMAKE_CURRENT_SOURCE_DIR}/tests/fixture.cpp"
      --work-dir "${CMAKE_CURRENT_BINARY_DIR}/check"
  )
  set_tests_properties(
    sanitize.plugin.check
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 180
  )
endif()
