# Deterministic configure-time checks for Reflect's CMake build contract.
#
# Invoked by CTest through `cmake -P` with:
#   REFLECT_SOURCE_DIR  path to the Reflect source tree
#   CHECK_MODE          consumer, fuzz, or reflectsan
#   WORK_DIR            scratch directory for the nested project and build
#   GENERATOR           CMake generator used by the parent build
#   CXX_COMPILER        C++ compiler used by the parent build
#   C_COMPILER          C compiler used by the parent build
#   CXX_COMPILER_ID     CMake compiler id for CXX_COMPILER

if(NOT DEFINED REFLECT_SOURCE_DIR OR NOT DEFINED CHECK_MODE OR NOT DEFINED WORK_DIR)
  message(FATAL_ERROR "check_cmake_config.cmake requires REFLECT_SOURCE_DIR, CHECK_MODE, and WORK_DIR")
endif()

if(NOT CHECK_MODE MATCHES "^(consumer|fuzz|reflectsan)$")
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
