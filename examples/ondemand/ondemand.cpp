#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <print>
#include <string>
#include <string_view>

import reflect;

int main() {
  const std::string text =
      R"({"user":{"name":"Alice","age":30,"tags":["c++","simd"]},"n":18446744073709551615})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(text, doc.error()));
    return 1;
  }

  auto root = doc->root();
  std::println("name={}", root["user"]["name"].as_string());
  std::println("age={}", root["user"]["age"].as_int64());

  std::size_t tag_count = 0;
  for (auto tag : root["user"]["tags"].elements()) {
    if (!tag.as_string().empty()) {
      ++tag_count;
    }
  }
  std::println("tags={}", tag_count);
  std::println("second={}", doc->at("/user/tags/1").as_string());

  auto n = root["n"];
  auto kind = n.number_type();
  if (!kind || *kind != reflect::json::ondemand::number_type::unsigned_integer) {
    return 1;
  }
  auto magnitude = n.get_uint64();
  if (!magnitude) {
    return 1;
  }
  std::println("unsigned={}", *magnitude);

  auto owned = reflect::json::ondemand::parse_owning(std::string{text});
  if (!owned) {
    return 1;
  }
  auto user_name = owned->get_path<std::string_view>("/user/name");
  if (!user_name) {
    return 1;
  }
  std::println("owned={}", *user_name);
  return 0;
}
