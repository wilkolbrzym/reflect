if(NOT DEFINED EXECUTABLE OR NOT DEFINED EXPECTED_FILE)
  message(FATAL_ERROR "check_example.cmake requires EXECUTABLE and EXPECTED_FILE")
endif()

file(READ "${EXPECTED_FILE}" expected)
execute_process(
  COMMAND "${EXECUTABLE}"
  RESULT_VARIABLE result
  OUTPUT_VARIABLE actual
  ERROR_VARIABLE errors
)
if(NOT result EQUAL 0)
  message(
    FATAL_ERROR
    "example failed with exit code ${result}\nstdout:\n${actual}\nstderr:\n${errors}"
  )
endif()
if(NOT actual STREQUAL expected)
  message(
    FATAL_ERROR
    "example output mismatch\nexpected:\n${expected}\nactual:\n${actual}\nstderr:\n${errors}"
  )
endif()
