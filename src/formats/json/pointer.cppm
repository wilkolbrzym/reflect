module;

#include <cstddef>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.pointer;

import reflect.engine;

// Deterministic JSON Pointer (RFC 6901) token and lookup API.
//
// Pointer syntax:
//   "" is the whole document and parses to an empty token sequence. Any other
//   pointer must start with '/'. Tokens are separated by '/' and decoded left
//   to right: "~1" becomes '/', "~0" becomes '~', and any other '~' escape
//   (including a trailing '~') is invalid. Empty tokens are preserved:
//   "/" has one empty token, "//" has two, and "/a/" has "a" and an empty
//   token. Bytes are copied unchanged, so UTF-8 sequences and embedded NUL
//   bytes are preserved without UTF-8 validation.
//
// Pointer formatting:
//   Each token is prefixed with '/' and escapes '~' as "~0" and '/' as "~1".
//   An empty token sequence formats to ""; one empty token formats to "/".
//   Parsing a formatted sequence yields the original tokens, and formatting a
//   valid pointer yields the original pointer bytes.
//
// Resolution:
//   Root validity is checked first, then pointer syntax, then traversal.
//   Traversal follows engine::document/engine::value representation:
//   object tokens are matched as exact byte keys with engine::value::find
//   (first stored member for low-level duplicate-key documents; parsed
//   documents follow the configured duplicate policy), and array tokens use
//   RFC 6901 index grammar: "0" or a nonzero ASCII digit followed by ASCII
//   digits. Leading zeros, signs, '-', non-digits, and size_t overflow are
//   invalid array indices. Numeric-looking tokens are exact object keys when
//   the current value is an object.
//
// Error contract (offset, line, and column are always 0; path is the raw
// pointer bytes):
//   missing_key     "invalid root value"                 invalid root handle
//   invalid_pointer "pointer must start with '/'"        nonempty, no leading /
//   invalid_pointer "invalid pointer escape"             bad '~' escape
//   missing_key     "missing key '<decoded key>'"        absent object key
//   invalid_pointer "invalid array index in pointer"     bad/overflowing index
//   out_of_range    "array index out of range"           index >= array size
//   type_mismatch   "pointer step into scalar value"     non-container step
//
// find returns nullopt and contains returns false for every syntax or
// resolution failure; use resolve for diagnostics.

export namespace reflect::json::pointer {

using token_sequence = std::vector<std::string>;

namespace detail {

[[nodiscard]] inline std::unexpected<engine::error> pointer_error(
    engine::error_code code, std::string message, std::string_view pointer) {
  return std::unexpected<engine::error>{engine::error{
      0, std::move(message), code, 0, 0, std::string{pointer}}};
}

[[nodiscard]] inline std::unexpected<engine::error> invalid_root_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::missing_key, "invalid root value",
                       pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> leading_slash_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::invalid_pointer,
                       "pointer must start with '/'", pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> invalid_escape_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::invalid_pointer,
                       "invalid pointer escape", pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> missing_key_error(
    std::string_view key, std::string_view pointer) {
  return pointer_error(engine::error_code::missing_key,
                       "missing key '" + std::string{key} + "'", pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> invalid_array_index_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::invalid_pointer,
                       "invalid array index in pointer", pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> array_out_of_range_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::out_of_range,
                       "array index out of range", pointer);
}

[[nodiscard]] inline std::unexpected<engine::error> scalar_step_error(
    std::string_view pointer) {
  return pointer_error(engine::error_code::type_mismatch,
                       "pointer step into scalar value", pointer);
}

// Appends one decoded token with '~' escaped as "~0" and '/' as "~1".
inline void append_escaped_token(std::string& out, std::string_view token) {
  for (const char character : token) {
    if (character == '~') {
      out += "~0";
    } else if (character == '/') {
      out += "~1";
    } else {
      out.push_back(character);
    }
  }
}

inline std::string escape_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  append_escaped_token(out, token);
  return out;
}

inline bool parse_array_index(std::string_view token,
                              std::size_t& index) noexcept {
  if (token.empty() || (token.size() > 1 && token.front() == '0')) {
    return false;
  }
  std::size_t parsed = 0;
  for (const char character : token) {
    if (character < '0' || character > '9') {
      return false;
    }
    const std::size_t digit =
        static_cast<std::size_t>(character - '0');
    if (parsed > (std::numeric_limits<std::size_t>::max() - digit) / 10U) {
      return false;
    }
    parsed = parsed * 10U + digit;
  }
  index = parsed;
  return true;
}

}  // namespace detail

// Validates pointer syntax and splits it into decoded reference tokens.
inline engine::result<token_sequence> parse(std::string_view pointer) {
  if (pointer.empty()) {
    return token_sequence{};
  }
  if (pointer.front() != '/') {
    return detail::leading_slash_error(pointer);
  }
  token_sequence tokens;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    std::string decoded;
    decoded.reserve(end - position);
    for (std::size_t i = position; i < end; ++i) {
      const char character = pointer[i];
      if (character != '~') {
        decoded.push_back(character);
        continue;
      }
      if (i + 1 >= end) {
        return detail::invalid_escape_error(pointer);
      }
      const char escape = pointer[++i];
      if (escape == '0') {
        decoded.push_back('~');
      } else if (escape == '1') {
        decoded.push_back('/');
      } else {
        return detail::invalid_escape_error(pointer);
      }
    }
    tokens.push_back(std::move(decoded));
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return tokens;
}

// Escapes and joins tokens into an RFC 6901 pointer string.
inline std::string format(const token_sequence& tokens) {
  std::size_t size = 0;
  for (const std::string& token : tokens) {
    size += token.size() + 1;
    for (const char character : token) {
      if (character == '~' || character == '/') {
        ++size;
      }
    }
  }
  std::string out;
  out.reserve(size);
  for (const std::string& token : tokens) {
    out.push_back('/');
    detail::append_escaped_token(out, token);
  }
  return out;
}

// Resolves a pointer against a value, returning a view into the document that
// owns the root value.
inline engine::result<engine::value> resolve(const engine::value& root,
                                             std::string_view pointer) {
  if (!root.valid()) {
    return detail::invalid_root_error(pointer);
  }
  engine::result<token_sequence> parsed = parse(pointer);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  engine::value current = root;
  for (const std::string& token : *parsed) {
    if (current.is_object()) {
      std::optional<engine::value> next = current.find(token);
      if (!next.has_value()) {
        return detail::missing_key_error(token, pointer);
      }
      current = *next;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!detail::parse_array_index(token, index)) {
        return detail::invalid_array_index_error(pointer);
      }
      if (index >= current.size()) {
        return detail::array_out_of_range_error(pointer);
      }
      current = current[index];
    } else {
      return detail::scalar_step_error(pointer);
    }
  }
  return current;
}

// Resolves a pointer against the document root.
inline engine::result<engine::value> resolve(const engine::document& doc,
                                             std::string_view pointer) {
  return resolve(doc.root(), pointer);
}

// Returns the resolved value, or nullopt when the root is invalid or pointer
// syntax or traversal fails.
inline std::optional<engine::value> find(const engine::value& root,
                                         std::string_view pointer) {
  engine::result<engine::value> resolved = resolve(root, pointer);
  if (!resolved) {
    return std::nullopt;
  }
  return *resolved;
}

inline std::optional<engine::value> find(const engine::document& doc,
                                         std::string_view pointer) {
  return find(doc.root(), pointer);
}

// True when resolve succeeds for the given root and pointer.
inline bool contains(const engine::value& root, std::string_view pointer) {
  return find(root, pointer).has_value();
}

inline bool contains(const engine::document& doc, std::string_view pointer) {
  return contains(doc.root(), pointer);
}

}  // namespace reflect::json::pointer
