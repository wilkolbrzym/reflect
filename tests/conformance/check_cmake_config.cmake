# Deterministic configure-time checks for Reflect's CMake build contract.
#
# Invoked by CTest through `cmake -P` with:
#   REFLECT_SOURCE_DIR      path to the Reflect source tree
#   CHECK_MODE              consumer, fuzz, reflectsan, or install
#   WORK_DIR                scratch directory for the nested project and build
#   GENERATOR               CMake generator used by the parent build
#   CXX_COMPILER            C++ compiler used by the parent build
#   C_COMPILER              C compiler used by the parent build
#   CXX_COMPILER_ID         CMake compiler id for CXX_COMPILER
#   CXX_COMPILER_VERSION    CMake compiler version for CXX_COMPILER
#   BUILD_DIR               parent build directory (install mode)
#   INSTALL_CONFIG          parent build configuration (install mode)
#   PARENT_BUILD_TYPE       parent CMAKE_BUILD_TYPE (install mode)
#   PARENT_C_FLAGS          parent CMAKE_C_FLAGS (install mode)
#   PARENT_CXX_FLAGS        parent CMAKE_CXX_FLAGS (install mode)
#   PARENT_EXE_LINKER_FLAGS parent CMAKE_EXE_LINKER_FLAGS (install mode)
#   EXPECT_REFLECTSAN       whether reflectsan_rt must be installed (install mode)

if(NOT DEFINED REFLECT_SOURCE_DIR OR NOT DEFINED CHECK_MODE OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "check_cmake_config.cmake requires REFLECT_SOURCE_DIR, CHECK_MODE, and WORK_DIR")
endif()

if(NOT CHECK_MODE MATCHES "^(consumer|fuzz|reflectsan|install)$")
  message(FATAL_ERROR "unsupported CHECK_MODE: ${CHECK_MODE}")
endif()

set(project_dir "${WORK_DIR}/project")
set(build_dir "${WORK_DIR}/build")
file(REMOVE_RECURSE "${WORK_DIR}")
file(MAKE_DIRECTORY "${project_dir}")

function(require_token label text token)
  string(FIND "${text}" "${token}" position)
  if(position EQUAL -1)
    message(FATAL_ERROR "${label}: expected compile/link option '${token}' in: ${text}")
  endif()
endfunction()

function(forbid_token label text token)
  string(FIND "${text}" "${token}" position)
  if(NOT position EQUAL -1)
    message(FATAL_ERROR "${label}: unexpected option '${token}' in: ${text}")
  endif()
endfunction()

function(find_compile_command out_var file_suffix output_fragment)
  if(NOT DEFINED compile_commands OR NOT DEFINED compile_count)
    message(FATAL_ERROR "compile_commands.json was not loaded")
  endif()
  set(index 0)
  while(index LESS compile_count)
    string(JSON entry_file GET "${compile_commands}" ${index} file)
    string(JSON entry_command GET "${compile_commands}" ${index} command)
    string(JSON entry_output ERROR_VARIABLE output_error GET "${compile_commands}" ${index} output)
    if(output_error)
      set(entry_output "")
    endif()
    if(entry_file MATCHES "${file_suffix}$")
      string(FIND "${entry_output}" "${output_fragment}" output_position)
      string(FIND "${entry_command}" "${output_fragment}" command_position)
      if(output_fragment STREQUAL "" OR NOT output_position EQUAL -1 OR NOT command_position EQUAL -1)
        set(${out_var} "${entry_command}" PARENT_SCOPE)
        return()
      endif()
    endif()
    math(EXPR index "${index} + 1")
  endwhile()
  set(${out_var} "" PARENT_SCOPE)
endfunction()

function(check_ninja_target_link_flags label target expected_token)
  set(ninja_file "${build_dir}/build.ninja")
  if(NOT EXISTS "${ninja_file}")
    message(FATAL_ERROR "${label}: build.ninja is missing")
  endif()
  file(STRINGS "${ninja_file}" ninja_lines)
  set(in_target FALSE)
  set(link_flags "")
  foreach(line IN LISTS ninja_lines)
    if(line MATCHES "^build tests/fuzz/${target}:")
      set(in_target TRUE)
    elseif(in_target)
      if(line STREQUAL "")
        set(in_target FALSE)
      elseif(line MATCHES "^  LINK_FLAGS = (.*)$")
        set(link_flags "${CMAKE_MATCH_1}")
        set(in_target FALSE)
      endif()
    endif()
  endforeach()
  if(link_flags STREQUAL "")
    message(FATAL_ERROR "${label}: no LINK_FLAGS found for ${target}")
  endif()
  require_token("${label} link flags" "${link_flags}" "${expected_token}")
endfunction()

if(CHECK_MODE STREQUAL "install")
  if(NOT DEFINED BUILD_DIR OR BUILD_DIR STREQUAL "")
    message(FATAL_ERROR "install mode requires BUILD_DIR")
  endif()
  if(NOT DEFINED EXPECT_REFLECTSAN)
    set(EXPECT_REFLECTSAN OFF)
  endif()

  set(install_prefix "${WORK_DIR}/install")
  set(install_args --install "${BUILD_DIR}" --prefix "${install_prefix}")
  if(DEFINED INSTALL_CONFIG AND NOT INSTALL_CONFIG STREQUAL "")
    list(APPEND install_args --config "${INSTALL_CONFIG}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" ${install_args}
    RESULT_VARIABLE install_result
    OUTPUT_VARIABLE install_output
    ERROR_VARIABLE install_error
  )
  if(NOT install_result EQUAL 0)
    message(FATAL_ERROR
      "install: cmake --install failed (${install_result}):\n"
      "${install_output}\n${install_error}")
  endif()

  file(
    GLOB_RECURSE
    reflect_configs
    LIST_DIRECTORIES false
    "${install_prefix}/ReflectConfig.cmake"
  )
  list(LENGTH reflect_configs reflect_config_count)
  if(NOT reflect_config_count EQUAL 1)
    message(FATAL_ERROR
      "install: expected one installed ReflectConfig.cmake, found "
      "${reflect_config_count}: ${reflect_configs}")
  endif()
  get_filename_component(reflect_package_dir "${reflect_configs}" DIRECTORY)
  if(NOT EXISTS "${reflect_package_dir}/modules/src/reflect.cppm")
    message(FATAL_ERROR
      "install: missing installed umbrella module under ${reflect_package_dir}")
  endif()

  file(
    GLOB_RECURSE
    reflectsan_headers
    LIST_DIRECTORIES false
    "${install_prefix}/reflectsan_rt.h"
  )
  list(LENGTH reflectsan_headers reflectsan_header_count)
  if(EXPECT_REFLECTSAN)
    if(NOT reflectsan_header_count EQUAL 1)
      message(FATAL_ERROR "install: expected installed reflectsan_rt.h")
    endif()
  elseif(NOT reflectsan_header_count EQUAL 0)
    message(FATAL_ERROR "install: unexpected installed reflectsan_rt.h")
  endif()

  file(
    WRITE "${project_dir}/CMakeLists.txt"
    [=[cmake_minimum_required(VERSION 4.0)
project(reflect_install_consumer LANGUAGES C CXX)
find_package(Reflect CONFIG REQUIRED)
if(NOT TARGET reflect::reflect)
  message(FATAL_ERROR "reflect::reflect target is missing")
endif()
add_executable(module_consumer module_consumer.cpp)
target_link_libraries(module_consumer PRIVATE reflect::reflect)
if(EXPECT_REFLECTSAN)
  if(NOT TARGET reflect::reflectsan_rt)
    message(FATAL_ERROR "reflect::reflectsan_rt target is missing")
  endif()
  add_executable(c_consumer c_consumer.c)
  set_target_properties(
    c_consumer
    PROPERTIES
      C_STANDARD 11
      C_STANDARD_REQUIRED ON
      C_EXTENSIONS OFF
  )
  target_link_libraries(c_consumer PRIVATE reflect::reflectsan_rt)
endif()
]=]
  )
  file(
    WRITE "${project_dir}/module_consumer.cpp"
    [=[#include <string>
import reflect;

int main() {
  const std::string input = R"({"name":"Alice","age":30})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    return 1;
  }
  return doc->root()["name"].as_string() == "Alice" &&
                 doc->root()["age"].as_int64() == 30
             ? 0
             : 1;
}
]=]
  )
  file(
    WRITE "${project_dir}/c_consumer.c"
    [=[#include "reflectsan_rt.h"

int main(void) {
  if (reflectsan_rt_abi_version() != REFLECTSAN_RT_ABI_VERSION) {
    return 1;
  }
  reflectsan_rt_mode mode = REFLECTSAN_RT_MODE_FAST;
  if (reflectsan_rt_parse_mode("full", &mode) != 1 ||
      mode != REFLECTSAN_RT_MODE_FULL) {
    return 1;
  }
  return 0;
}
]=]
  )

  set(consumer_configure_args
    -S "${project_dir}"
    -B "${build_dir}"
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
    "-DCMAKE_PREFIX_PATH=${install_prefix}"
    "-DCMAKE_RUNTIME_OUTPUT_DIRECTORY=${WORK_DIR}/bin"
    -DCMAKE_FIND_USE_PACKAGE_REGISTRY=OFF
    -DCMAKE_FIND_USE_SYSTEM_PACKAGE_REGISTRY=OFF
    "-DEXPECT_REFLECTSAN=${EXPECT_REFLECTSAN}"
  )
  if(DEFINED GENERATOR AND NOT GENERATOR STREQUAL "")
    list(APPEND consumer_configure_args -G "${GENERATOR}")
  endif()
  if(DEFINED CXX_COMPILER AND NOT CXX_COMPILER STREQUAL "")
    list(APPEND consumer_configure_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
  endif()
  if(DEFINED C_COMPILER AND NOT C_COMPILER STREQUAL "")
    list(APPEND consumer_configure_args "-DCMAKE_C_COMPILER=${C_COMPILER}")
  endif()
  if(DEFINED PARENT_BUILD_TYPE AND NOT PARENT_BUILD_TYPE STREQUAL "")
    list(APPEND consumer_configure_args "-DCMAKE_BUILD_TYPE=${PARENT_BUILD_TYPE}")
  endif()
  if(DEFINED PARENT_C_FLAGS AND NOT PARENT_C_FLAGS STREQUAL "")
    list(APPEND consumer_configure_args "-DCMAKE_C_FLAGS=${PARENT_C_FLAGS}")
  endif()
  if(DEFINED PARENT_CXX_FLAGS AND NOT PARENT_CXX_FLAGS STREQUAL "")
    list(APPEND consumer_configure_args "-DCMAKE_CXX_FLAGS=${PARENT_CXX_FLAGS}")
  endif()
  if(DEFINED PARENT_EXE_LINKER_FLAGS AND NOT PARENT_EXE_LINKER_FLAGS STREQUAL "")
    list(APPEND consumer_configure_args
      "-DCMAKE_EXE_LINKER_FLAGS=${PARENT_EXE_LINKER_FLAGS}")
  endif()

  execute_process(
    COMMAND "${CMAKE_COMMAND}" ${consumer_configure_args}
    RESULT_VARIABLE consumer_configure_result
    OUTPUT_VARIABLE consumer_configure_output
    ERROR_VARIABLE consumer_configure_error
  )
  if(NOT consumer_configure_result EQUAL 0)
    message(FATAL_ERROR
      "install: consumer configure failed (${consumer_configure_result}):\n"
      "${consumer_configure_output}\n${consumer_configure_error}")
  endif()

  set(compile_commands_path "${build_dir}/compile_commands.json")
  if(NOT EXISTS "${compile_commands_path}")
    message(FATAL_ERROR "install: compile_commands.json was not generated")
  endif()
  file(READ "${compile_commands_path}" compile_commands)
  string(JSON compile_count LENGTH "${compile_commands}")
  find_compile_command(module_command "module_consumer.cpp" "module_consumer.dir")
  if(module_command STREQUAL "")
    message(FATAL_ERROR
      "install: compile command for installed module consumer not found")
  endif()
  foreach(flag
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
      -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wformat=2
      -Wimplicit-fallthrough -Wundef -Werror /W4 /permissive- /WX)
    forbid_token("installed module consumer compile flags" "${module_command}" "${flag}")
  endforeach()
  if(DEFINED CXX_COMPILER_ID AND CXX_COMPILER_ID STREQUAL "GNU" AND
     DEFINED CXX_COMPILER_VERSION AND
     CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
    require_token("installed module consumer compile flags" "${module_command}"
                  "-fno-builtin-memcpy")
  endif()
  if(EXPECT_REFLECTSAN)
    find_compile_command(c_consumer_command "c_consumer.c" "c_consumer.dir")
    if(c_consumer_command STREQUAL "")
      message(FATAL_ERROR
        "install: compile command for installed C ABI consumer not found")
    endif()
    foreach(flag
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
        -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wformat=2
        -Wimplicit-fallthrough -Wundef -Werror /W4 /permissive- /WX)
      forbid_token("installed C ABI consumer compile flags"
                   "${c_consumer_command}" "${flag}")
    endforeach()
  endif()

  set(consumer_build_args --build "${build_dir}" --parallel)
  if(DEFINED INSTALL_CONFIG AND NOT INSTALL_CONFIG STREQUAL "")
    list(APPEND consumer_build_args --config "${INSTALL_CONFIG}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" ${consumer_build_args}
    RESULT_VARIABLE consumer_build_result
    OUTPUT_VARIABLE consumer_build_output
    ERROR_VARIABLE consumer_build_error
  )
  if(NOT consumer_build_result EQUAL 0)
    message(FATAL_ERROR
      "install: consumer build failed (${consumer_build_result}):\n"
      "${consumer_build_output}\n${consumer_build_error}")
  endif()

  set(bin_dir "${WORK_DIR}/bin")
  if(DEFINED INSTALL_CONFIG AND NOT INSTALL_CONFIG STREQUAL "" AND
     IS_DIRECTORY "${bin_dir}/${INSTALL_CONFIG}")
    set(bin_dir "${bin_dir}/${INSTALL_CONFIG}")
  endif()
  set(executable_suffix "")
  if(NOT UNIX)
    set(executable_suffix ".exe")
  endif()
  set(module_consumer "${bin_dir}/module_consumer${executable_suffix}")
  if(NOT EXISTS "${module_consumer}")
    message(FATAL_ERROR
      "install: module consumer executable not found at ${module_consumer}")
  endif()
  execute_process(
    COMMAND "${module_consumer}"
    RESULT_VARIABLE module_run_result
    OUTPUT_VARIABLE module_run_output
    ERROR_VARIABLE module_run_error
  )
  if(NOT module_run_result EQUAL 0)
    message(FATAL_ERROR
      "install: module consumer failed (${module_run_result}):\n"
      "${module_run_output}\n${module_run_error}")
  endif()
  if(EXPECT_REFLECTSAN)
    set(c_consumer "${bin_dir}/c_consumer${executable_suffix}")
    if(NOT EXISTS "${c_consumer}")
      message(FATAL_ERROR
        "install: C ABI consumer executable not found at ${c_consumer}")
    endif()
    execute_process(
      COMMAND "${c_consumer}"
      RESULT_VARIABLE c_run_result
      OUTPUT_VARIABLE c_run_output
      ERROR_VARIABLE c_run_error
    )
    if(NOT c_run_result EQUAL 0)
      message(FATAL_ERROR
        "install: C ABI consumer failed (${c_run_result}):\n"
        "${c_run_output}\n${c_run_error}")
    endif()
  endif()

  file(REMOVE_RECURSE "${WORK_DIR}")
  message(STATUS "install: installed package consumers verified")
  return()
endif()

if(CHECK_MODE STREQUAL "consumer")
  set(configure_source_dir "${project_dir}")
  file(
    WRITE "${project_dir}/CMakeLists.txt"
    "cmake_minimum_required(VERSION 4.0)\n"
    "project(reflect_consumer LANGUAGES CXX)\n"
    "add_subdirectory(\"${REFLECT_SOURCE_DIR}\" reflect-src)\n"
    "add_executable(consumer main.cpp)\n"
    "target_link_libraries(consumer PRIVATE reflect::reflect)\n"
  )
  file(WRITE "${project_dir}/main.cpp" "int main() { return 0; }\n")
else()
  set(configure_source_dir "${REFLECT_SOURCE_DIR}")
endif()

set(configure_args
  -S "${configure_source_dir}"
  -B "${build_dir}"
  -DCMAKE_BUILD_TYPE=Debug
  -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
  -DREFLECT_BUILD_TESTS=OFF
  -DREFLECT_BUILD_EXAMPLES=OFF
  -DREFLECT_BUILD_BENCHMARKS=OFF
  -DREFLECT_BUILD_TOOLS=OFF
  -DREFLECT_WARNINGS_AS_ERRORS=ON
)

if(DEFINED GENERATOR AND NOT GENERATOR STREQUAL "")
  list(APPEND configure_args -G "${GENERATOR}")
endif()
if(DEFINED CXX_COMPILER AND NOT CXX_COMPILER STREQUAL "")
  list(APPEND configure_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(DEFINED C_COMPILER AND NOT C_COMPILER STREQUAL "")
  list(APPEND configure_args "-DCMAKE_C_COMPILER=${C_COMPILER}")
endif()

if(CHECK_MODE STREQUAL "fuzz")
  list(APPEND configure_args -DREFLECT_BUILD_FUZZERS=ON)
elseif(CHECK_MODE STREQUAL "reflectsan")
  list(APPEND configure_args -DREFLECTSAN_ENABLE=ON)
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" ${configure_args}
  RESULT_VARIABLE configure_result
  OUTPUT_VARIABLE configure_output
  ERROR_VARIABLE configure_error
)
if(NOT configure_result EQUAL 0)
  message(FATAL_ERROR
    "nested configure failed for ${CHECK_MODE} (${configure_result}):\n"
    "${configure_output}\n${configure_error}")
endif()

set(compile_commands_path "${build_dir}/compile_commands.json")
if(NOT EXISTS "${compile_commands_path}")
  message(FATAL_ERROR "${CHECK_MODE}: compile_commands.json was not generated")
endif()
file(READ "${compile_commands_path}" compile_commands)
string(JSON compile_count LENGTH "${compile_commands}")

if(CHECK_MODE STREQUAL "consumer")
  find_compile_command(consumer_command "main.cpp" "consumer.dir")
  if(consumer_command STREQUAL "")
    message(FATAL_ERROR "consumer: compile command for external consumer main.cpp not found")
  endif()
  foreach(flag
      -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
      -Wold-style-cast -Wnon-virtual-dtor -Woverloaded-virtual -Wformat=2
      -Wimplicit-fallthrough -Wundef -Werror /W4 /permissive- /WX)
    forbid_token("external consumer compile flags" "${consumer_command}" "${flag}")
  endforeach()
  if(DEFINED CXX_COMPILER_ID AND CXX_COMPILER_ID STREQUAL "GNU" AND
     DEFINED CXX_COMPILER_VERSION AND
     CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16)
    require_token("external consumer compile flags" "${consumer_command}"
                  "-fno-builtin-memcpy")
  endif()

  find_compile_command(reflect_command "src/sanitize/runtime_impl.cpp" "CMakeFiles/reflect.dir")
  if(reflect_command STREQUAL "")
    message(FATAL_ERROR "consumer: compile command for reflect library source not found")
  endif()
  if(DEFINED CXX_COMPILER_ID AND CXX_COMPILER_ID MATCHES "MSVC")
    require_token("reflect project compile flags" "${reflect_command}" "/W4")
    require_token("reflect project compile flags" "${reflect_command}" "/WX")
  else()
    require_token("reflect project compile flags" "${reflect_command}" "-Wall")
    require_token("reflect project compile flags" "${reflect_command}" "-Werror")
  endif()
elseif(CHECK_MODE STREQUAL "fuzz")
  find_compile_command(shared_command "src/sanitize/runtime_impl.cpp" "CMakeFiles/reflect.dir")
  if(shared_command STREQUAL "")
    message(FATAL_ERROR "fuzz: compile command for shared reflect library source not found")
  endif()
  forbid_token("shared reflect compile flags" "${shared_command}" "-fsanitize=")

  find_compile_command(fuzz_library_command "src/sanitize/runtime_impl.cpp" "CMakeFiles/reflect_fuzz.dir")
  if(fuzz_library_command STREQUAL "")
    message(FATAL_ERROR "fuzz: compile command for reflect_fuzz source not found")
  endif()
  require_token("reflect_fuzz compile flags" "${fuzz_library_command}" "-fsanitize=fuzzer-no-link,address,undefined")

  foreach(target IN ITEMS
      fuzz_beve
      fuzz_json_dom_clean
      fuzz_json_ondemand
      fuzz_json_stream_patch
      fuzz_json_typed_builder)
    find_compile_command(harness_command "tests/fuzz/${target}.cpp" "${target}.dir")
    if(harness_command STREQUAL "")
      message(FATAL_ERROR "fuzz: compile command for ${target} not found")
    endif()
    require_token("${target} compile flags" "${harness_command}" "-fsanitize=fuzzer-no-link,address,undefined")
    if(EXISTS "${build_dir}/build.ninja")
      check_ninja_target_link_flags("${target}" "${target}" "-fsanitize=fuzzer,address,undefined")
    elseif(EXISTS "${build_dir}/tests/fuzz/CMakeFiles/${target}.dir/link.txt")
      file(READ "${build_dir}/tests/fuzz/CMakeFiles/${target}.dir/link.txt" link_command)
      require_token("${target} link flags" "${link_command}" "-fsanitize=fuzzer,address,undefined")
    else()
      message(FATAL_ERROR "fuzz: link command for ${target} not found")
    endif()
  endforeach()
elseif(CHECK_MODE STREQUAL "reflectsan")
  find_compile_command(runtime_command "runtime/reflectsan_rt.cpp" "CMakeFiles/reflectsan_rt.dir")
  if(runtime_command STREQUAL "")
    message(FATAL_ERROR "reflectsan: compile command for reflectsan_rt.cpp not found")
  endif()
  if(DEFINED CXX_COMPILER_ID AND CXX_COMPILER_ID MATCHES "MSVC")
    require_token("reflectsan_rt compile flags" "${runtime_command}" "/std:c++17")
  else()
    require_token("reflectsan_rt compile flags" "${runtime_command}" "-std=c++17")
    forbid_token("reflectsan_rt compile flags" "${runtime_command}" "-std=c++26")
    forbid_token("reflectsan_rt compile flags" "${runtime_command}" "-std=gnu++26")
  endif()
  if(EXISTS "${build_dir}/build.ninja")
    file(READ "${build_dir}/build.ninja" build_rules)
    forbid_token("reflectsan_rt module scanning" "${build_rules}" "CXX_SCAN__reflectsan_rt")
    forbid_token("reflectsan_rt module scanning" "${build_rules}" "CXX_COMPILER__reflectsan_rt_scanned")
    forbid_token("reflectsan_rt module scanning" "${build_rules}" "runtime/reflectsan_rt.cpp.o.ddi")
  endif()
endif()
