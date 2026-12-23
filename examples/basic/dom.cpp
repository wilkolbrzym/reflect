#include <cstdio>
#include <print>
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string input =
      R"({"name":"Alice","age":30,"tags":["c++","simd"]})";
  auto doc = reflect::json::parse(input);
  if (!doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(input, doc.error()));
    return 1;
  }

  auto root = doc->root();
  std::println("name={}", root["name"].as_string());
  std::println("age={}", root["age"].as_int64());
  std::println("tags={}", root["tags"].size());
  std::println("tag={}", root["tags"][0].as_string());

  auto age = reflect::json::get<int>(*doc, "age");
  if (!age) {
    std::println(stderr, "age error: {}", age.error().message);
    return 1;
  }
  auto missing = reflect::json::get<int>(*doc, "nickname");
  if (missing ||
      missing.error().code != reflect::engine::error_code::missing_key ||
      missing.error().path != "/nickname") {
    return 1;
  }

  std::println("compact={}", reflect::json::stringify(*doc));
  reflect::json::write_options options;
  options.pretty = true;
  options.sort_keys = true;
  std::println("pretty={}", reflect::json::stringify(*doc, options));
  return 0;
}
