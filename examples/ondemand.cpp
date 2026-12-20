#include <cstddef>
#include <string>

import reflect;

int main() {
  const std::string text =
      R"({"user":{"name":"Alice","age":30,"tags":["c++","simd"]}})";
  auto doc = reflect::json::ondemand::parse(text);
  if (!doc) {
    return 1;
  }

  auto root = doc->root();
  if (root["user"]["name"].as_string() != "Alice") {
    return 1;
  }
  if (root["user"]["age"].as_int64() != 30) {
    return 1;
  }

  std::size_t count = 0;
  for (auto item : root["user"]["tags"].elements()) {
    if (!item.as_string().empty()) {
      ++count;
    }
  }
  if (count != 2) {
    return 1;
  }
  if (doc->at("/user/tags/1").as_string() != "simd") {
    return 1;
  }
  return 0;
}
