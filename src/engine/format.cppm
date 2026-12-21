module;

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

export module reflect.engine.format;

import reflect.engine;
import reflect.engine.reflection;

export namespace reflect::engine::format {

enum class duplicate_keys : std::uint8_t {
  last_wins,
  first_wins,
  reject,
};

struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  duplicate_keys duplicates = duplicate_keys::last_wins;
};

// Hard upper bound applied to parse_options::max_depth by all format
// frontends so a caller-supplied huge limit cannot exhaust the call stack.
inline constexpr std::size_t hard_max_depth = 4096;

inline std::size_t effective_max_depth(const parse_options& options) noexcept {
  return options.max_depth < hard_max_depth ? options.max_depth
                                            : hard_max_depth;
}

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
  static_assert(
      !contains_string_view_v<T>,
      "reflect::engine::format::parse_typed<T> cannot return string_view "
      "members: the parsed document is temporary; use from_document<T> with "
      "a live document or store strings as std::string");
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
