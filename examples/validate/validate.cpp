#include <cstddef>
#include <cstdio>
#include <print>
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string valid_input = R"({"name":"Alice","scores":[1,2,3]})";
  auto valid = reflect::json::validate(valid_input);
  std::println("valid={}", valid.has_value());
  std::println("is_valid={}", reflect::json::is_valid(valid_input));

  const std::string invalid_input = R"({"name":})";
  auto invalid = reflect::json::validate(invalid_input);
  if (invalid) {
    return 1;
  }
  std::println("invalid_code={}",
               reflect::engine::error_code_name(invalid.error().code));
  std::println("invalid_line={} invalid_column={} invalid_byte={}",
               invalid.error().line, invalid.error().column,
               invalid.error().offset);

  const std::string ndjson = "{\"id\":1}\n{\"id\":2}\n{\"id\":3}\n";
  auto count = reflect::json::validate_many(
      ndjson, reflect::json::stream_format::whitespace_delimited);
  if (!count) {
    return 1;
  }
  std::println("many_count={}", *count);
  std::println("is_valid_many={}",
               reflect::json::is_valid_many(
                   ndjson, reflect::json::stream_format::whitespace_delimited));
  return 0;
}
