#include <cstdio>
#include <print>
#include <string>

import reflect;

int main() {
  const std::string malformed = "{\n  \"a\": 1,\n}";
  auto parsed = reflect::json::parse(malformed);
  if (parsed) {
    return 1;
  }
  std::println("code={}",
               reflect::engine::error_code_name(parsed.error().code));
  std::println("line={} column={} byte={}", parsed.error().line,
               parsed.error().column, parsed.error().offset);
  std::println("{}",
               reflect::engine::format_error(malformed, parsed.error()));

  reflect::json::parse_options options;
  options.duplicates = reflect::engine::format::duplicate_keys::reject;
  options.max_depth = 64;
  auto duplicate =
      reflect::json::parse(R"({"a":1,"a":2})", options);
  if (duplicate) {
    return 1;
  }
  std::println("duplicate_code={}",
               reflect::engine::error_code_name(duplicate.error().code));

  auto doc = reflect::json::parse(R"({"user":{"name":"Alice"}})");
  if (!doc) {
    return 1;
  }
  auto missing = reflect::json::get<int>(*doc, "age");
  if (missing) {
    return 1;
  }
  std::println("missing_code={} missing_path={}",
               reflect::engine::error_code_name(missing.error().code),
               missing.error().path);
  std::println("{}",
               reflect::engine::format_error("", missing.error()));
  return 0;
}
