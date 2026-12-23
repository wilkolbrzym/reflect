#include <cstdio>
#include <print>
#include <string>
#include <string_view>

import reflect;

template <class T>
bool print_result(std::string_view label, const reflect::engine::result<T>& value) {
  if (!value) {
    std::println(stderr, "{} failed: {}", label, value.error().message);
    return false;
  }
  std::println("{}={}", label, *value);
  return true;
}

int main() {
  const std::string raw =
      R"({ "users" : [ { "name" : "A" , "tags" : [ ] } ] , "meta" : null })";

  if (!print_result("minify", reflect::json::clean::minify(raw))) {
    return 1;
  }

  reflect::json::clean::pretty_options pretty_options;
  pretty_options.indent = 2;
  pretty_options.sort_keys = true;
  if (!print_result("pretty",
                    reflect::json::clean::pretty(raw, pretty_options))) {
    return 1;
  }

  reflect::json::clean::canonical_options canonical_options;
  canonical_options.duplicates =
      reflect::engine::format::duplicate_keys::reject;
  canonical_options.ascii_only = true;
  if (!print_result("canonical",
                    reflect::json::clean::canonical(raw, canonical_options))) {
    return 1;
  }

  reflect::json::clean::prune_options prune_options;
  prune_options.remove_nulls = true;
  prune_options.remove_empty_arrays = true;
  prune_options.remove_empty_objects = true;
  if (!print_result("prune",
                    reflect::json::clean::prune(raw, prune_options))) {
    return 1;
  }

  reflect::json::clean::merge_options merge_options;
  merge_options.policy = reflect::json::clean::conflict_policy::reject;
  merge_options.concat_arrays = false;
  if (!print_result(
          "merge", reflect::json::clean::merge(R"({"a":{"x":1}})",
                                               R"({"a":{"y":2}})",
                                               merge_options))) {
    return 1;
  }

  auto digest = reflect::json::clean::fingerprint(raw);
  if (!digest) {
    return 1;
  }
  std::println("fingerprint={}", digest->hex());
  std::println("fingerprint_len={}", digest->hex().size());

  if (!print_result("shape",
                    reflect::json::clean::shape(R"([{"a":1},{"a":2.5}])"))) {
    return 1;
  }
  return 0;
}
