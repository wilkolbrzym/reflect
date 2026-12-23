add_executable(reflect_tests)

target_sources(
  reflect_tests
  PRIVATE
    FILE_SET CXX_MODULES
    FILES
      test_harness.cppm
)

target_sources(
  reflect_tests
  PRIVATE
    test_harness.cpp
    test_main.cpp
    test_engine.cpp
    test_lexer.cpp
    test_parser.cpp
    test_serializer.cpp
    test_reflection.cpp
    test_reflection_inheritance.cpp
    test_architecture.cpp
    test_format.cpp
    test_simd.cpp
    test_scanner.cpp
    test_ondemand.cpp
    test_stream.cpp
    test_validate.cpp
    test_clean.cpp
    test_api_modern.cpp
    test_clean_edge.cpp
    test_api_edge.cpp
    test_stability.cpp
    test_dom_api.cpp
    test_patch.cpp
    test_perf_dom.cpp
    test_perf_typed.cpp
    test_perf_simd.cpp
    test_final_edge.cpp
    test_builder.cpp
    test_io.cpp
)

target_link_libraries(reflect_tests PRIVATE reflect::reflect)

target_compile_definitions(
  reflect_tests
  PRIVATE
    REFLECT_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

# Discover focused test names from "// @test <name>" markers so CTest can
# select individual tests or suites with -R.
set(reflect_test_names "")
file(
  GLOB
  reflect_test_sources
  CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_SOURCE_DIR}/test_*.cpp"
)
foreach(source IN LISTS reflect_test_sources)
  file(STRINGS "${source}" markers REGEX "^// @test ")
  foreach(marker IN LISTS markers)
    string(REGEX REPLACE "^// @test " "" test_name "${marker}")
    if(test_name STREQUAL "")
      continue()
    endif()
    list(APPEND reflect_test_names "${test_name}")
  endforeach()
endforeach()

list(LENGTH reflect_test_names reflect_test_count)
if(reflect_test_count EQUAL 0)
  message(FATAL_ERROR "no REFLECT test markers were discovered")
endif()

set(seen_names "")
foreach(test_name IN LISTS reflect_test_names)
  list(FIND seen_names "${test_name}" existing_index)
  if(NOT existing_index EQUAL -1)
    message(FATAL_ERROR "duplicate test name discovered: ${test_name}")
  endif()
  list(APPEND seen_names "${test_name}")

  string(REGEX MATCH "^[^.]+" suite_name "${test_name}")
  add_test(
    NAME "${test_name}"
    COMMAND reflect_tests --run "${test_name}"
  )
  set_tests_properties(
    "${test_name}"
    PROPERTIES
      LABELS "unit;${suite_name}"
      TIMEOUT 120
  )
endforeach()

message(STATUS "Registered ${reflect_test_count} focused Reflect tests with CTest")
