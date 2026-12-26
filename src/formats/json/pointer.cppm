module;

#include <array>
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
//   Escapes are validated across the raw pointer before traversal and tokens
//   are decoded on the fly without materializing a token_sequence.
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

// Validates every '~' escape in a nonempty pointer in one pass. The caller
// has already verified the leading '/'. Sets has_escape when any '~' is
// present so unescaped tokens can be looked up without decoding.
inline bool pointer_syntax_valid(std::string_view pointer,
                                 bool& has_escape) noexcept {
  has_escape = false;
  for (std::size_t i = 1; i < pointer.size(); ++i) {
    if (pointer[i] != '~') {
      continue;
    }
    has_escape = true;
    if (i + 1 >= pointer.size()) {
      return false;
    }
    const char escape = pointer[++i];
    if (escape != '0' && escape != '1') {
      return false;
    }
  }
  return true;
}

inline constexpr std::size_t inline_token_capacity = 256;

// Decodes a syntax-validated reference token. Unescaped tokens are returned
// as a view into pointer storage; escaped tokens are decoded into the stack
// buffer, or into dynamic storage when the token is longer than the buffer.
inline std::string_view decode_token(
    std::string_view raw, std::array<char, inline_token_capacity>& buffer,
    std::string& dynamic) {
  if (raw.find('~') == std::string_view::npos) {
    return raw;
  }
  char* output = buffer.data();
  if (raw.size() > buffer.size()) {
    dynamic.resize(raw.size());
    output = dynamic.data();
  }
  std::size_t length = 0;
  for (std::size_t i = 0; i < raw.size(); ++i) {
    char character = raw[i];
    if (character == '~') {
      ++i;
      character = raw[i] == '0' ? '~' : '/';
    }
    output[length++] = character;
  }
  return std::string_view{output, length};
}

// Decodes a syntax-validated token into destination storage without a
// temporary buffer.
inline void decode_token_into(std::string& token, std::string_view raw,
                              std::size_t decoded_size) {
  const char* const data = raw.data();
  const std::size_t length = raw.size();
  token.resize_and_overwrite(
      decoded_size, [data, length](char* output, std::size_t) {
        std::size_t written = 0;
        for (std::size_t i = 0; i < length; ++i) {
          char character = data[i];
          if (character == '~') {
            ++i;
            character = data[i] == '0' ? '~' : '/';
          }
          output[written++] = character;
        }
        return written;
      });
}

}  // namespace detail

// Validates pointer syntax and splits it into decoded reference tokens.
inline engine::result<token_sequence> parse(std::string_view pointer) {
  if (pointer.empty()) {
    return token_sequence{};
  }
  if (pointer.front() != '/') {
    return detail::pointer_error(engine::error_code::invalid_pointer,
                                 "pointer must start with '/'", pointer);
  }
  if (pointer.find('~') == std::string_view::npos) {
    // Fast path for pointers without escapes: count separators with a simple
    // loop that can be vectorized, then copy token bytes directly without
    // per-character escape handling.
    std::size_t token_count = 1;
    for (std::size_t i = 1; i < pointer.size(); ++i) {
      token_count += static_cast<std::size_t>(pointer[i] == '/');
    }
    token_sequence tokens;
    tokens.reserve(token_count);
    std::size_t position = 1;
    for (;;) {
      const std::size_t slash = pointer.find('/', position);
      const std::size_t end =
          slash == std::string_view::npos ? pointer.size() : slash;
      const char* raw = pointer.data() + position;
      const std::size_t length = end - position;
      tokens.emplace_back();
      tokens.back().resize_and_overwrite(
          length, [raw, length](char* output, std::size_t) {
            for (std::size_t i = 0; i < length; ++i) {
              output[i] = raw[i];
            }
            return length;
          });
      if (slash == std::string_view::npos) {
        break;
      }
      position = slash + 1;
    }
    return tokens;
  }
  // Count tokens and validate all escapes in one pass before allocating, so
  // invalid pointers return without touching the token vector.
  std::size_t token_count = 1;
  std::size_t escape_count = 0;
  for (std::size_t i = 1; i < pointer.size(); ++i) {
    const char character = pointer[i];
    if (character == '/') {
      ++token_count;
      continue;
    }
    if (character != '~') {
      continue;
    }
    if (i + 1 >= pointer.size()) {
      return detail::pointer_error(engine::error_code::invalid_pointer,
                                   "invalid pointer escape", pointer);
    }
    const char escape = pointer[++i];
    if (escape != '0' && escape != '1') {
      return detail::pointer_error(engine::error_code::invalid_pointer,
                                   "invalid pointer escape", pointer);
    }
    ++escape_count;
  }
  token_sequence tokens;
  tokens.reserve(token_count);
  if (token_count == 1) {
    tokens.emplace_back();
    detail::decode_token_into(
        tokens.back(), pointer.substr(1),
        pointer.size() - 1 - escape_count);
    return tokens;
  }
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    tokens.emplace_back();
    detail::decode_token_into(tokens.back(),
                              pointer.substr(position, end - position),
                              end - position);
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
  out.resize_and_overwrite(size, [&tokens](char* data, std::size_t) {
    char* cursor = data;
    for (const std::string& token : tokens) {
      *cursor++ = '/';
      const char* source = token.data();
      const char* const end = source + token.size();
      while (source != end) {
        const char character = *source++;
        if (character == '~') {
          *cursor++ = '~';
          *cursor++ = '0';
        } else if (character == '/') {
          *cursor++ = '~';
          *cursor++ = '1';
        } else {
          *cursor++ = character;
        }
      }
    }
    return static_cast<std::size_t>(cursor - data);
  });
  return out;
}

// Resolves a pointer against a value, returning a view into the document that
// owns the root value. Syntax is validated before traversal and tokens are
// decoded on the fly without materializing a token_sequence.
inline engine::result<engine::value> resolve(const engine::value& root,
                                             std::string_view pointer) {
  if (!root.valid()) {
    return detail::pointer_error(engine::error_code::missing_key,
                                 "invalid root value", pointer);
  }
  if (pointer.empty()) {
    return root;
  }
  if (pointer.front() != '/') {
    return detail::pointer_error(engine::error_code::invalid_pointer,
                                 "pointer must start with '/'", pointer);
  }
  bool has_escape = false;
  if (!detail::pointer_syntax_valid(pointer, has_escape)) {
    return detail::pointer_error(engine::error_code::invalid_pointer,
                                 "invalid pointer escape", pointer);
  }
  engine::value current = root;
  std::array<char, detail::inline_token_capacity> token_buffer;
  std::string dynamic_token;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    std::string_view token = pointer.substr(position, end - position);
    if (has_escape) {
      token = detail::decode_token(token, token_buffer, dynamic_token);
    }
    if (current.is_object()) {
      std::optional<engine::value> next = current.find(token);
      if (!next.has_value()) {
        std::string message;
        message.reserve(std::size_t{14} + token.size());
        message += "missing key '";
        message.append(token);
        message.push_back('\'');
        return detail::pointer_error(engine::error_code::missing_key,
                                     std::move(message), pointer);
      }
      current = *next;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!detail::parse_array_index(token, index)) {
        return detail::pointer_error(engine::error_code::invalid_pointer,
                                     "invalid array index in pointer",
                                     pointer);
      }
      if (index >= current.size()) {
        return detail::pointer_error(engine::error_code::out_of_range,
                                     "array index out of range", pointer);
      }
      current = current[index];
    } else {
      return detail::pointer_error(engine::error_code::type_mismatch,
                                   "pointer step into scalar value", pointer);
    }
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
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
