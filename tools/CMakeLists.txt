add_library(reflectsan_tool)
target_compile_features(reflectsan_tool PUBLIC cxx_std_26)
target_sources(
  reflectsan_tool
  PUBLIC
    FILE_SET CXX_MODULES
    FILES reflectsan/reflectsan.cppm
)
target_link_libraries(reflectsan_tool PUBLIC reflect::reflect)
reflect_enable_project_warnings(reflectsan_tool)

add_executable(reflectsan reflectsan/reflectsan.cpp)
target_link_libraries(reflectsan PRIVATE reflectsan_tool)
reflect_enable_project_warnings(reflectsan)

if(REFLECT_BUILD_TESTS)
  add_executable(reflectsan_tool_tests reflectsan/test_reflectsan.cpp)
  target_link_libraries(reflectsan_tool_tests PRIVATE reflectsan_tool)
  reflect_enable_project_warnings(reflectsan_tool_tests)
  add_test(
    NAME sanitize.tool.manifest
    COMMAND reflectsan_tool_tests manifest
  )
  add_test(
    NAME sanitize.tool.inspect
    COMMAND reflectsan_tool_tests inspect
  )
  add_test(
    NAME sanitize.tool.cli
    COMMAND reflectsan_tool_tests cli
  )
  add_test(
    NAME sanitize.tool.compile_run
    COMMAND reflectsan_tool_tests compile_run
  )
  set_tests_properties(
    sanitize.tool.manifest
    sanitize.tool.inspect
    sanitize.tool.cli
    sanitize.tool.compile_run
    PROPERTIES
      LABELS "unit;sanitize"
      TIMEOUT 120
  )
endif()
