add_library(reflectsan_tool)
target_compile_features(reflectsan_tool PUBLIC cxx_std_26)
target_sources(
  reflectsan_tool
  PUBLIC
    FILE_SET CXX_MODULES
    FILES reflectsan/reflectsan.cppm
)
target_link_libraries(reflectsan_tool PUBLIC reflect::reflect)

add_executable(reflectsan reflectsan/reflectsan.cpp)
target_link_libraries(reflectsan PRIVATE reflectsan_tool)
