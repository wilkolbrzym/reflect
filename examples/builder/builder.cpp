#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <print>
#include <string>
#include <tuple>

import reflect;

struct widget {
  int id = 0;
  std::string name;
};

auto reflect_fields(const widget&) {
  return std::tuple{
      reflect::engine::field{"id", &widget::id},
      reflect::engine::field{"name", &widget::name},
  };
}

int main() {
  reflect::json::builder_options options;
  options.duplicates = reflect::engine::format::duplicate_keys::reject;
  options.max_depth = 64;

  reflect::json::builder builder(options);
  builder.begin_object()
      .key("name")
      .string("Alice")
      .key("age")
      .integer(30)
      .key("tags")
      .begin_array()
      .string("c++")
      .string("simd")
      .end_array()
      .key("active")
      .boolean(true)
      .key("score")
      .number(9.5)
      .key("nothing")
      .null()
      .key("items")
      .begin_array()
      .value(3)
      .value("four")
      .end_array()
      .end_object();

  auto built = builder.build();
  if (!built) {
    std::println(stderr, "{}", built.error().message);
    return 1;
  }
  std::println("built={}", reflect::json::stringify(*built));

  builder.begin_object().key("id").value(42).key("name").string("widget").end_object();
  auto widget_json = builder.str();
  if (!widget_json) {
    return 1;
  }
  std::println("widget={}", *widget_json);
  auto parsed = reflect::json::parse<widget>(*widget_json);
  if (!parsed) {
    return 1;
  }
  std::println("parsed_id={} parsed_name={}", parsed->id, parsed->name);

  reflect::engine::builder low;
  low.reserve(8, 16, 4, 4);
  auto value = low.make_int64(1);
  auto root = low.make_object({{"k", value}});
  reflect::engine::document doc = low.finish(root);
  std::println("low_level={}", reflect::json::stringify(doc));
  return 0;
}
