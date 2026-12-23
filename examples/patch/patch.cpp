#include <cstdio>
#include <print>
#include <string>

import reflect;

int main() {
  const std::string target = R"({"name":"Alice","tags":["c++"]})";
  const std::string patch_text = R"([
    {"op":"add","path":"/age","value":30},
    {"op":"add","path":"/tags/-","value":"simd"},
    {"op":"test","path":"/name","value":"Alice"},
    {"op":"replace","path":"/name","value":"Bob"}
  ])";

  auto patched = reflect::json::patch::apply_patch(target, patch_text);
  if (!patched) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(patch_text, patched.error()));
    return 1;
  }
  std::println("patched={}", reflect::json::stringify(*patched));

  auto diff = reflect::json::patch::diff_json(R"({"a":1,"b":2})",
                                              R"({"a":1,"b":3})");
  if (!diff) {
    return 1;
  }
  std::println("diff={}", reflect::json::stringify(*diff));

  auto failed = reflect::json::patch::apply_patch(
      R"({"a":1})", R"([{"op":"test","path":"/a","value":2}])");
  if (failed) {
    return 1;
  }
  std::println("failure_code={} failure_path={}",
               reflect::engine::error_code_name(failed.error().code),
               failed.error().path);
  return 0;
}
