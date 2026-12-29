function(reflect_add_example name source domain)
  set(target "reflect_example_${name}")
  add_executable(${target} ${source})
  target_link_libraries(${target} PRIVATE reflect::reflect)
  reflect_enable_project_warnings(${target})
  if(REFLECT_BUILD_TESTS)
    add_test(
      NAME "examples.${name}"
      COMMAND
        "${CMAKE_COMMAND}"
        "-DEXECUTABLE=$<TARGET_FILE:${target}>"
        "-DEXPECTED_FILE=${CMAKE_CURRENT_SOURCE_DIR}/${domain}/${name}.expected"
        -P "${CMAKE_CURRENT_SOURCE_DIR}/check_example.cmake"
    )
    set_tests_properties(
      "examples.${name}"
      PROPERTIES
        LABELS "examples;${domain}"
        TIMEOUT 60
    )
  endif()
endfunction()

reflect_add_example(dom basic/dom.cpp basic)
reflect_add_example(ondemand ondemand/ondemand.cpp ondemand)
reflect_add_example(reflection typed/reflection.cpp typed)
reflect_add_example(clean clean/clean.cpp clean)
reflect_add_example(stream stream/stream.cpp stream)
reflect_add_example(validate validate/validate.cpp validate)
reflect_add_example(patch patch/patch.cpp patch)
reflect_add_example(builder builder/builder.cpp builder)
reflect_add_example(io io/io.cpp io)
reflect_add_example(errors diagnostics/errors.cpp diagnostics)
reflect_add_example(simd simd/simd.cpp simd)
