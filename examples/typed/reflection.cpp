#include <cstdio>
#include <print>
#include <string>
#include <tuple>
#include <vector>

import reflect;

enum class genre : int { fiction = 1, technical = 2 };

auto reflect_enum(const genre&) {
  return std::tuple{
      reflect::engine::enum_entry<genre>{genre::fiction, "fiction"},
      reflect::engine::enum_entry<genre>{genre::technical, "technical"},
  };
}

struct entity {
  int id = 0;
};

struct book : entity {
  std::string title;
  int year = 0;
  std::vector<std::string> tags;
  genre kind = genre::fiction;
};

constexpr auto reflect_fields(const entity&) {
  return std::tuple{reflect::engine::field{"id", &entity::id}};
}

auto reflect_fields(const book&) {
  return std::tuple{
      reflect::engine::field{"title", &book::title},
      reflect::engine::field{"year", &book::year},
      reflect::engine::field{"tags", &book::tags},
      reflect::engine::field{"kind", &book::kind},
  };
}

auto reflect_bases(const book&) {
  return std::tuple{reflect::engine::base<entity>{}};
}

int main() {
  const book input{entity{7}, "Reflect", 2026, {"cpp26", "modules"},
                   genre::technical};
  const std::string text = reflect::json::stringify(input);
  std::println("json={}", text);

  auto parsed = reflect::json::parse<book>(text);
  if (!parsed) {
    std::println(stderr, "{}",
                 reflect::engine::format_error(text, parsed.error()));
    return 1;
  }
  std::println("id={} title={} year={} tags={} kind={}", parsed->id,
               parsed->title, parsed->year, parsed->tags.size(),
               parsed->kind == genre::technical ? "technical" : "fiction");
  return 0;
}
