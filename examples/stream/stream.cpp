#include <cstddef>
#include <cstdint>
#include <print>
#include <string>
#include <tuple>
#include <vector>

import reflect;

struct record {
  int id = 0;
  std::string name;
};

auto reflect_fields(const record&) {
  return std::tuple{
      reflect::engine::field{"id", &record::id},
      reflect::engine::field{"name", &record::name},
  };
}

int main() {
  const std::string ndjson =
      "{\"id\":1,\"name\":\"one\"}\n{\"id\":2,\"name\":\"two\"}\n{\"id\":3,\"name\":\"three\"}\n";

  std::size_t count = 0;
  std::int64_t sum = 0;
  auto stream = reflect::json::parse_many(ndjson);
  for (const auto& doc : stream) {
    auto id = doc.get<std::int64_t>("id");
    if (!id) {
      std::println(stderr, "{}", id.error().message);
      return 1;
    }
    ++count;
    sum += *id;
    std::println("doc={} index={} offset={} id={}", count - 1, doc.index(),
                 doc.offset(), *id);
  }
  if (stream.failed()) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(ndjson, *stream.error()));
    return 1;
  }
  std::println("count={} sum={}", count, sum);

  reflect::json::stream_options options;
  options.format = reflect::json::stream_format::newline_delimited;
  options.value_options.duplicates =
      reflect::engine::format::duplicate_keys::reject;
  auto owned = reflect::json::parse_many_owning(ndjson, options);
  std::size_t owned_count = 0;
  for (const auto& doc : owned) {
    if (doc.type() != reflect::engine::kind::object) {
      return 1;
    }
    ++owned_count;
  }
  std::println("owned_count={}", owned_count);

  auto typed = reflect::json::parse_many_typed<record>(ndjson);
  if (!typed) {
    std::println(stderr, "{}", typed.error().message);
    return 1;
  }
  std::println("typed_count={} first={} first_name={}", typed->size(),
               (*typed)[0].id, (*typed)[0].name);
  return 0;
}
