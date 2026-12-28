module;

#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <initializer_list>
#include <limits>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

export module reflect.json.reflect;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.ondemand;
import reflect.json.parser;
export import reflect.json.serializer;

export namespace reflect::json {

using parse_options = engine::format::parse_options;
using document = engine::document;
using value = engine::value;

namespace detail {

inline std::string escape_pointer_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (const char c : token) {
    if (c == '~') {
      out += "~0";
    } else if (c == '/') {
      out += "~1";
    } else {
      out.push_back(c);
    }
  }
  return out;
}

inline bool decode_pointer_segment(std::string_view raw, std::string& out) {
  out.clear();
  out.reserve(raw.size());
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '~') {
      out.push_back(raw[i]);
      continue;
    }
    if (i + 1 >= raw.size()) {
      return false;
    }
    const char code = raw[++i];
    if (code == '0') {
      out.push_back('~');
    } else if (code == '1') {
      out.push_back('/');
    } else {
      return false;
    }
  }
  return true;
}

inline bool pointer_escapes_valid(std::string_view pointer) noexcept {
  for (std::size_t i = 0; i < pointer.size(); ++i) {
    if (pointer[i] != '~') {
      continue;
    }
    if (i + 1 >= pointer.size() ||
        (pointer[i + 1] != '0' && pointer[i + 1] != '1')) {
      return false;
    }
    ++i;
  }
  return true;
}

inline bool parse_pointer_index(std::string_view segment,
                                std::size_t& out) noexcept {
  if (segment.empty() || (segment.size() > 1 && segment.front() == '0')) {
    return false;
  }
  std::size_t parsed = 0;
  for (const char c : segment) {
    if (c < '0' || c > '9') {
      return false;
    }
    const std::size_t digit = static_cast<std::size_t>(c - '0');
    if (parsed > (std::numeric_limits<std::size_t>::max() - digit) / 10) {
      return false;
    }
    parsed = parsed * 10 + digit;
  }
  out = parsed;
  return true;
}

[[nodiscard]] inline std::unexpected<engine::error> pointer_failure(
    engine::error_code code, std::string message, std::string path) {
  return std::unexpected<engine::error>{
      engine::error{0, std::move(message), code, 0, 0, std::move(path)}};
}

}  // namespace detail

// Escape one JSON Pointer reference token per RFC 6901: `~` becomes `~0` and
// `/` becomes `~1`, preserving all other bytes unchanged.
[[nodiscard]] inline std::string escape_pointer_token(std::string_view token) {
  return detail::escape_pointer_token(token);
}

// Decode one JSON Pointer reference token per RFC 6901: `~1` becomes `/` and
// `~0` becomes `~`, decoded left to right. Returns nullopt when the token
// contains a `~` not followed by `0` or `1`, including a trailing `~`.
[[nodiscard]] inline std::optional<std::string> unescape_pointer_token(
    std::string_view token) {
  std::string out;
  if (!detail::decode_pointer_segment(token, out)) {
    return std::nullopt;
  }
  return out;
}

// Build a canonical JSON Pointer from reference tokens. Each token is escaped
// with escape_pointer_token and prefixed with `/`. An empty token sequence
// yields the empty pointer; any nonempty sequence yields a pointer starting
// with `/`. Tokens are arbitrary byte strings; embedded NUL bytes and UTF-8
// byte sequences are copied unchanged without validation.
template <class Tokens>
  requires std::ranges::contiguous_range<Tokens> &&
           std::convertible_to<std::ranges::range_value_t<Tokens>,
                               std::string_view>
[[nodiscard]] inline std::string build_pointer(const Tokens& tokens) {
  std::string out;
  if constexpr (std::ranges::sized_range<Tokens>) {
    out.reserve(static_cast<std::size_t>(std::ranges::size(tokens)));
  }
  for (const auto& token : tokens) {
    out.push_back('/');
    out += escape_pointer_token(token);
  }
  return out;
}

[[nodiscard]] inline std::string build_pointer(
    std::initializer_list<std::string_view> tokens) {
  std::string out;
  out.reserve(tokens.size());
  for (const std::string_view token : tokens) {
    out.push_back('/');
    out += escape_pointer_token(token);
  }
  return out;
}

// Split a valid RFC 6901 pointer into decoded reference tokens. The empty
// pointer yields an empty token list. A nonempty pointer must start with '/';
// splitting preserves empty tokens ("/" yields one empty token, "/a/" yields
// "a" and an empty token). Each token is decoded left to right (~1 to '/',
// ~0 to '~'). Invalid syntax returns invalid_pointer with the raw pointer as
// path and message "pointer must start with '/'" or "invalid pointer escape".
// Parsing validates pointer syntax only and does not classify numeric-looking
// tokens as array indices or object keys. Bytes other than '~' and '/' are
// copied unchanged, including embedded NUL and UTF-8 bytes.
[[nodiscard]] inline engine::result<std::vector<std::string>>
parse_pointer_tokens(std::string_view pointer) {
  std::vector<std::string> tokens;
  if (pointer.empty()) {
    return tokens;
  }
  if (pointer.front() != '/') {
    return detail::pointer_failure(engine::error_code::invalid_pointer,
                                   "pointer must start with '/'",
                                   std::string{pointer});
  }
  if (!detail::pointer_escapes_valid(pointer)) {
    return detail::pointer_failure(engine::error_code::invalid_pointer,
                                   "invalid pointer escape",
                                   std::string{pointer});
  }
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    std::string decoded;
    if (!detail::decode_pointer_segment(
            pointer.substr(position, end - position), decoded)) {
      return detail::pointer_failure(engine::error_code::invalid_pointer,
                                     "invalid pointer escape",
                                     std::string{pointer});
    }
    tokens.push_back(std::move(decoded));
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return tokens;
}

inline engine::result<engine::document> parse(std::string_view input) {
  return parser::parse(input);
}

inline engine::result<engine::document> parse(
    std::string_view input, const parse_options& options) {
  return parser::parse(input, options);
}

template <class T>
engine::result<T> parse(std::string_view input, const parse_options& options) {
  static_assert(
      !engine::contains_string_view_v<T>,
      "reflect::json::parse<T> cannot return string_view members: the parsed "
      "document is temporary; use from_document<T>/get with a live document "
      "or store strings as std::string");
  using bare_t = std::remove_cvref_t<T>;
  if constexpr (std::is_same_v<bare_t, float> ||
                std::is_same_v<bare_t, double>) {
    const char* const begin = input.data();
    const char* const end = begin + input.size();
    const engine::detail::fast_decimal_parse_result parsed =
        engine::detail::parse_fast_decimal(begin, end);
    if (parsed.ok && parsed.end == end && std::isfinite(parsed.value)) {
      const bare_t narrowed = static_cast<bare_t>(parsed.value);
      if (std::isfinite(static_cast<double>(narrowed))) {
        return narrowed;
      }
    }
  }
  T direct{};
  if (reflect::json::ondemand::detail::direct_parse(input, options, direct)) {
    return direct;
  }
  engine::result<engine::document> parsed = parser::parse(input, options);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  return engine::from_document<T>(*parsed);
}

template <class T>
engine::result<T> parse(std::string_view input) {
  return parse<T>(input, parse_options{});
}

// Typed document conversion and checked typed access to the root or value.
template <class T>
engine::document to_document(const T& input) {
  return engine::to_document(input);
}

template <class T>
engine::result<engine::document> try_to_document(const T& input) {
  return engine::try_to_document(input);
}

template <class T>
engine::result<T> from_document(const engine::document& doc) {
  return engine::from_document<T>(doc);
}

template <class T>
engine::result<T> from_value(const engine::value& input) {
  return engine::from_value<T>(input);
}

template <class T>
engine::result<T> get(const engine::document& doc) {
  return engine::from_document<T>(doc);
}

template <class T>
engine::result<T> get(const engine::value& input) {
  return engine::from_value<T>(input);
}

template <class T>
engine::result<T> get(const engine::value& input, std::string_view key) {
  const std::string path = "/" + detail::escape_pointer_token(key);
  if (!input.is_object()) {
    return detail::pointer_failure(engine::error_code::type_mismatch,
                                   "expected object", path);
  }
  std::optional<engine::value> found = input.find(key);
  if (!found.has_value()) {
    return detail::pointer_failure(engine::error_code::missing_key,
                                   "missing key '" + std::string{key} + "'",
                                   path);
  }
  engine::result<T> parsed = engine::from_value<T>(*found);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = path + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> get(const engine::document& doc, std::string_view key) {
  return get<T>(doc.root(), key);
}

// Checked scalar and container accessors mirroring the on-demand names.
// Failures report type_mismatch with an empty path; get_double reports
// number_out_of_range for non-finite values. string_view and value handles
// stay valid while the underlying document is alive.
inline engine::result<engine::value> get_array(const engine::value& input) {
  if (!input.is_array()) {
    return detail::pointer_failure(engine::error_code::type_mismatch,
                                   "expected array", {});
  }
  return input;
}

inline engine::result<engine::value> get_object(const engine::value& input) {
  if (!input.is_object()) {
    return detail::pointer_failure(engine::error_code::type_mismatch,
                                   "expected object", {});
  }
  return input;
}

inline engine::result<bool> get_bool(const engine::value& input) {
  return input.get_bool();
}

inline engine::result<std::int64_t> get_int64(const engine::value& input) {
  return input.get_int64();
}

inline engine::result<double> get_double(const engine::value& input) {
  return input.get_double();
}

inline engine::result<std::string_view> get_string(const engine::value& input) {
  return input.get_string();
}

inline engine::result<engine::value> get_array(const engine::document& doc) {
  return get_array(doc.root());
}

inline engine::result<engine::value> get_object(const engine::document& doc) {
  return get_object(doc.root());
}

inline engine::result<bool> get_bool(const engine::document& doc) {
  return doc.get_bool();
}

inline engine::result<std::int64_t> get_int64(const engine::document& doc) {
  return doc.get_int64();
}

inline engine::result<double> get_double(const engine::document& doc) {
  return doc.get_double();
}

inline engine::result<std::string_view> get_string(
    const engine::document& doc) {
  return doc.get_string();
}

// Container arity: element or member count for arrays and objects, 0 for
// scalars (including strings).
inline std::size_t count_elements(const engine::value& input) noexcept {
  return input.is_array() || input.is_object() ? input.size() : 0;
}

inline std::size_t count_elements(const engine::document& doc) noexcept {
  return count_elements(doc.root());
}

// Checked pointer lookup: validates pointer syntax and reports the failing
// step with a code and pointer path.
inline engine::result<engine::value> find_path(const engine::value& root,
                                               std::string_view pointer) {
  if (!root.valid()) {
    return detail::pointer_failure(engine::error_code::missing_key,
                                   "invalid root value",
                                   std::string{pointer});
  }
  if (pointer.empty()) {
    return root;
  }
  if (pointer.front() != '/') {
    return detail::pointer_failure(engine::error_code::invalid_pointer,
                                   "pointer must start with '/'",
                                   std::string{pointer});
  }
  if (!detail::pointer_escapes_valid(pointer)) {
    return detail::pointer_failure(engine::error_code::invalid_pointer,
                                   "invalid pointer escape",
                                   std::string{pointer});
  }
  engine::value current = root;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    const std::string_view raw_segment =
        pointer.substr(position, end - position);
    std::string decoded;
    if (!detail::decode_pointer_segment(raw_segment, decoded)) {
      return detail::pointer_failure(engine::error_code::invalid_pointer,
                                     "invalid pointer escape",
                                     std::string{pointer});
    }
    if (current.is_object()) {
      std::optional<engine::value> found = current.find(decoded);
      if (!found.has_value()) {
        return detail::pointer_failure(engine::error_code::missing_key,
                                       "missing key '" + decoded + "'",
                                       std::string{pointer});
      }
      current = *found;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!detail::parse_pointer_index(decoded, index)) {
        return detail::pointer_failure(engine::error_code::invalid_pointer,
                                       "invalid array index in pointer",
                                       std::string{pointer});
      }
      if (index >= current.size()) {
        return detail::pointer_failure(engine::error_code::out_of_range,
                                       "array index out of range",
                                       std::string{pointer});
      }
      current = current[index];
    } else {
      return detail::pointer_failure(engine::error_code::type_mismatch,
                                     "pointer step into scalar value",
                                     std::string{pointer});
    }
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return current;
}

inline engine::result<engine::value> find_path(const engine::document& doc,
                                               std::string_view pointer) {
  return find_path(doc.root(), pointer);
}

template <class T>
engine::result<T> get_path(const engine::value& root,
                           std::string_view pointer) {
  engine::result<engine::value> resolved = find_path(root, pointer);
  if (!resolved) {
    return std::unexpected<engine::error>{std::move(resolved.error())};
  }
  engine::result<T> parsed = engine::from_value<T>(*resolved);
  if (!parsed) {
    engine::error problem = std::move(parsed.error());
    problem.path = std::string{pointer} + problem.path;
    return std::unexpected<engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
engine::result<T> get_path(const engine::document& doc,
                           std::string_view pointer) {
  return get_path<T>(doc.root(), pointer);
}

}  // namespace reflect::json
