#include <cstdio>
#include <print>

import reflect;

int main() {
  auto doc = reflect::json::parse(
      R"({"name":"Alice","age":30,"tags":["cpp26","modules"]})");
  if (!doc) {
    std::fprintf(stderr, "parse error at %zu: %s\n", doc.error().offset,
                 doc.error().message.c_str());
    return 1;
  }

  auto root = doc->root();
  std::println("name={} age={} tags={}", root["name"].as_string(),
               root["age"].as_int64(), root["tags"].size());
  std::println("compact={}", reflect::json::stringify(*doc));
  return 0;
}
