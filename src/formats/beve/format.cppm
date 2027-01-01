module;

#include <string>
#include <string_view>

export module reflect.beve.format;

import reflect.engine;
import reflect.engine.format;
import reflect.beve.parser;
import reflect.beve.serializer;

export namespace reflect::beve {

struct tag {};

inline constexpr tag frontend{};

inline constexpr std::string_view format_name(const tag&) noexcept {
  return "beve";
}

inline engine::result<engine::document> format_parse(
    const tag&, std::string_view input,
    engine::format::parse_options options) {
  return parser::parse(input, options);
}

inline std::string format_stringify(const tag&,
                                    const engine::document& document) {
  return serializer::stringify(document);
}

}  // namespace reflect::beve
