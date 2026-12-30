# Configure-time regression tests for ReflectSan size option validation.

if(NOT DEFINED REFLECT_SOURCE_DIR OR NOT DEFINED TEST_BINARY_ROOT OR
   NOT DEFINED TEST_GENERATOR OR NOT DEFINED TEST_C_COMPILER OR
   NOT DEFINED TEST_CXX_COMPILER OR NOT DEFINED TEST_MAX_SIZE_T OR
   NOT DEFINED TEST_CONFIGURED)
  message(FATAL_ERROR "missing option-test inputs")
endif()
if(NOT TEST_CONFIGURED)
  message(
    FATAL_ERROR
      "cmake.reflectsan_options must be configured with REFLECTSAN_ENABLE=ON"
  )
endif()

function(run_configure case_name expected_substring)
  set(build_dir "${TEST_BINARY_ROOT}/${case_name}")
  file(REMOVE_RECURSE "${build_dir}")
  execute_process(
    COMMAND
      "${CMAKE_COMMAND}" -S "${REFLECT_SOURCE_DIR}" -B "${build_dir}"
      -G "${TEST_GENERATOR}" "-DCMAKE_BUILD_TYPE=Release"
      "-DCMAKE_C_COMPILER=${TEST_C_COMPILER}"
      "-DCMAKE_CXX_COMPILER=${TEST_CXX_COMPILER}"
      -DREFLECT_BUILD_TESTS=OFF -DREFLECT_BUILD_EXAMPLES=OFF
      -DREFLECT_BUILD_BENCHMARKS=OFF -DREFLECT_BUILD_TOOLS=OFF
      -DREFLECTSAN_ENABLE=ON ${ARGN}
    RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE error
  )
  set(combined "${output}\n${error}")
  string(FIND "${combined}" "${expected_substring}" position)
  if(NOT position GREATER -1)
    message(
      FATAL_ERROR
        "${case_name}: expected '${expected_substring}' in configure output:\n${combined}"
    )
  endif()
  if("${expected_substring}" STREQUAL "Configuring done")
    if(NOT result EQUAL 0)
      message(FATAL_ERROR "${case_name}: configure failed with ${result}")
    endif()
    if(case_name STREQUAL "max_size_t")
      execute_process(
        COMMAND "${CMAKE_COMMAND}" --build "${build_dir}" --target
                reflectsan_rt
        RESULT_VARIABLE build_result OUTPUT_VARIABLE build_output
        ERROR_VARIABLE build_error
      )
      if(NOT build_result EQUAL 0)
        message(
          FATAL_ERROR
            "${case_name}: build failed with ${build_result}:\n${build_output}\n${build_error}"
        )
      endif()
    endif()
  elseif(result EQUAL 0)
    message(FATAL_ERROR "${case_name}: configure unexpectedly succeeded")
  endif()
  file(REMOVE_RECURSE "${build_dir}")
endfunction()

run_configure(default_success "Configuring done")
run_configure(
  valid_custom "Configuring done"
  -DREFLECTSAN_QUARANTINE_BYTES=12345 -DREFLECTSAN_REPORT_LIMIT=7
)
run_configure(
  max_size_t "Configuring done"
  "-DREFLECTSAN_QUARANTINE_BYTES=${TEST_MAX_SIZE_T}"
  "-DREFLECTSAN_REPORT_LIMIT=${TEST_MAX_SIZE_T}"
)
run_configure(zero_quarantine "Configuring done"
              -DREFLECTSAN_QUARANTINE_BYTES=0)
run_configure(leading_zero_quarantine
              "must be a decimal integer without leading zeros"
              -DREFLECTSAN_QUARANTINE_BYTES=010)
run_configure(invalid_octal_quarantine
              "must be a decimal integer without leading zeros"
              -DREFLECTSAN_QUARANTINE_BYTES=08)
run_configure(overflow_quarantine "exceeds the size_t range"
              -DREFLECTSAN_QUARANTINE_BYTES=99999999999999999999999999)
run_configure(zero_report_limit "must be a positive integer"
              -DREFLECTSAN_REPORT_LIMIT=0)
run_configure(leading_zero_report_limit
              "must be a decimal integer without leading zeros"
              -DREFLECTSAN_REPORT_LIMIT=0256)
run_configure(overflow_report_limit "exceeds the size_t range"
              -DREFLECTSAN_REPORT_LIMIT=99999999999999999999999999)
