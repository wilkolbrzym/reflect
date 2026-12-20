module;

#include <expected>
#include <string>
#include <string_view>
#include <utility>

export module reflect.json.reflect;

import reflect.engine;
import reflect.engine.reflection;
import reflect.json.parser;
import reflect.json.serializer;

export namespace reflect::json {

inline engine::result<engine::document> parse(std::string_view input) {
  return parser::parse(input);
}

template <class T>
engine::result<T> parse(std::string_view input) {
  engine::result<engine::document> parsed = parser::parse(input);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  return engine::from_document<T>(*parsed);
}

template <class T>
std::string stringify(const T& input) {
  const engine::document doc = engine::to_document(input);
  return reflect::json::stringify(doc);
}

}  // namespace reflect::json
