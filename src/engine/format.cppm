module;

#include <concepts>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

export module reflect.engine.format;

import reflect.engine;
import reflect.engine.reflection;

export namespace reflect::engine::format {

struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
};

// A format frontend is a default-constructible tag type whose namespace
// provides three ADL customization points:
//
//   std::string_view format_name(const Tag&);
//   result<document> format_parse(const Tag&, std::string_view, parse_options);
//   std::string format_stringify(const Tag&, const document&);
//
// The tag instance is passed to every hook, so a format can live in its own
// namespace and module without specializing any engine template.
template <class Format>
concept format_frontend =
    std::default_initializable<Format> &&
    requires(const Format& tag, std::string_view input, parse_options options,
             const document& doc) {
      { format_name(tag) } -> std::convertible_to<std::string_view>;
      { format_parse(tag, input, options) } -> std::same_as<result<document>>;
      { format_stringify(tag, doc) } -> std::convertible_to<std::string>;
    };

template <class Format>
inline constexpr bool is_format_frontend_v = format_frontend<Format>;

namespace detail {

template <class Format>
constexpr std::string_view call_format_name(const Format& tag) {
  return format_name(tag);
}

template <class Format>
result<document> call_format_parse(const Format& tag, std::string_view input,
                                   parse_options options) {
  return format_parse(tag, input, options);
}

template <class Format>
std::string call_format_stringify(const Format& tag, const document& doc) {
  return format_stringify(tag, doc);
}

}  // namespace detail

// Parse input into the format-neutral document model.
template <class Format>
  requires format_frontend<Format>
result<document> parse(std::string_view input, parse_options options = {}) {
  const Format tag{};
  return detail::call_format_parse(tag, input, options);
}

// Parse and convert directly into a reflected C++ type.
template <class Format, class T>
  requires format_frontend<Format>
result<T> parse_typed(std::string_view input, parse_options options = {}) {
  result<document> parsed = parse<Format>(input, options);
  if (!parsed) {
    return std::unexpected<error>{std::move(parsed.error())};
  }
  return from_document<T>(*parsed);
}

// Serialize an engine document through the format frontend.
template <class Format>
  requires format_frontend<Format>
std::string stringify_document(const document& doc) {
  const Format tag{};
  return detail::call_format_stringify(tag, doc);
}

// Convert a C++ value to a document, then serialize it through the format.
template <class Format, class T>
  requires format_frontend<Format>
std::string stringify(const T& value) {
  const document doc = to_document(value);
  return stringify_document<Format>(doc);
}

// Format name advertised by the ADL hook.
template <class Format>
  requires format_frontend<Format>
constexpr std::string_view format_name() {
  const Format tag{};
  return detail::call_format_name(tag);
}

}  // namespace reflect::engine::format
