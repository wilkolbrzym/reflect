#include <cstdio>
#include <print>
#include <string>
#include <tuple>
#include <vector>

import reflect;

struct example_book {
  std::string title;
  int year = 0;
  std::vector<std::string> tags;
};

auto reflect_fields(const example_book&) {
  return std::tuple{
      reflect::engine::field{"title", &example_book::title},
      reflect::engine::field{"year", &example_book::year},
      reflect::engine::field{"tags", &example_book::tags},
  };
}

int main() {
  const example_book book{"Reflect", 2026, {"cpp26", "modules", "json"}};
  const std::string text = reflect::json::stringify(book);
  std::println("json={}", text);

  auto parsed = reflect::json::parse<example_book>(text);
  if (!parsed) {
    std::fprintf(stderr, "parse error at %zu: %s\n", parsed.error().offset,
                 parsed.error().message.c_str());
    return 1;
  }

  std::println("title={} year={} tags={}", parsed->title, parsed->year,
               parsed->tags.size());
  return 0;
}
