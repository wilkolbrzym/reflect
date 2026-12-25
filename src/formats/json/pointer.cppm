module;

#include <cstddef>
#include <cstdint>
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
//
// Setter:
//   set(document/value, pointer, replacement) and
//   set(document/value, token_sequence, replacement) deep-copy the root into
//   a new engine::document and replace the value addressed by the pointer or
//   decoded token sequence. The target must already exist: missing object
//   keys, invalid/out-of-range array indices, and scalar traversal report the
//   same errors as resolve (same codes, messages, raw pointer path for the
//   pointer overload or formatted path for the token-sequence overload, and
//   zero location). Root validity is checked before pointer syntax, then
//   syntax, then traversal, then replacement validity. The empty pointer and
//   empty token sequence replace the document root. Object lookup follows
//   resolve: the first stored member with the key is replaced, all other
//   duplicate members and member order are preserved. An invalid replacement
//   handle reports type_mismatch with message "invalid replacement value".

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


namespace detail {

inline std::uint32_t emit_scalar(engine::builder& out, engine::value item) {
  switch (item.type()) {
    case engine::kind::null_value:
      return out.make_null();
    case engine::kind::boolean:
      return out.make_bool(item.as_bool());
    case engine::kind::integer:
      return out.make_int64(item.as_int64());
    case engine::kind::floating:
      return out.make_double(item.as_double());
    case engine::kind::string:
      return out.make_string(item.as_string());
    case engine::kind::array:
    case engine::kind::object:
      return out.make_null();
  }
  return out.make_null();
}

struct emit_frame {
  engine::value source;
  std::size_t depth = 0;
  std::size_t next = 0;
  bool array = false;
  std::string_view key;
  std::vector<std::uint32_t> elements;
  std::vector<engine::builder::object_entry> members;
};

inline void begin_emit_frame(std::vector<emit_frame>& stack,
                             engine::value source, std::size_t depth,
                             std::string_view key) {
  emit_frame frame;
  frame.source = source;
  frame.depth = depth;
  frame.key = key;
  frame.array = source.is_array();
  const std::size_t count = source.size();
  if (frame.array) {
    frame.elements.reserve(count);
  } else {
    frame.members.reserve(count);
  }
  stack.push_back(std::move(frame));
}

inline std::uint32_t emit_copy(engine::builder& out, engine::value root) {
  if (!root.is_array() && !root.is_object()) {
    return emit_scalar(out, root);
  }
  std::vector<emit_frame> stack;
  begin_emit_frame(stack, root, 0, {});
  std::uint32_t result = 0;
  while (!stack.empty()) {
    emit_frame& frame = stack.back();
    const std::size_t count = frame.source.size();
    if (frame.next < count) {
      const std::size_t index = frame.next++;
      engine::value child = frame.source[index];
      if (frame.array) {
        if (child.is_array() || child.is_object()) {
          begin_emit_frame(stack, child, frame.depth + 1, {});
        } else {
          frame.elements.push_back(emit_scalar(out, child));
        }
      } else {
        const std::string_view key = frame.source.key_at(index);
        if (child.is_array() || child.is_object()) {
          begin_emit_frame(stack, child, frame.depth + 1, key);
        } else {
          frame.members.push_back(
              engine::builder::object_entry{key, emit_scalar(out, child)});
        }
      }
      continue;
    }
    const bool array = frame.array;
    const std::string_view key = frame.key;
    const std::uint32_t id =
        array ? out.make_array_from(frame.elements.data(),
                                    frame.elements.size())
              : out.make_object_from(frame.members.data(),
                                     frame.members.size());
    stack.pop_back();
    if (stack.empty()) {
      result = id;
      break;
    }
    emit_frame& parent = stack.back();
    if (parent.array) {
      parent.elements.push_back(id);
    } else {
      parent.members.push_back(engine::builder::object_entry{key, id});
    }
  }
  return result;
}

struct path_step {
  bool array = false;
  std::size_t index = 0;
};

inline std::uint32_t emit_with_replacement(
    engine::builder& out, engine::value root, engine::value replacement,
    const std::vector<path_step>& steps) {
  if (steps.empty()) {
    return emit_copy(out, replacement);
  }
  std::vector<emit_frame> stack;
  begin_emit_frame(stack, root, 0, {});
  std::uint32_t result = 0;
  while (!stack.empty()) {
    emit_frame& frame = stack.back();
    const std::size_t count = frame.source.size();
    if (frame.next < count) {
      const std::size_t index = frame.next++;
      const bool target =
          frame.depth + 1 == steps.size() &&
          steps[frame.depth].index == index;
      if (target) {
        const std::string_view key =
            frame.array ? std::string_view{} : frame.source.key_at(index);
        const std::uint32_t id = emit_copy(out, replacement);
        if (frame.array) {
          frame.elements.push_back(id);
        } else {
          frame.members.push_back(
              engine::builder::object_entry{key, id});
        }
        continue;
      }
      engine::value child = frame.source[index];
      if (frame.array) {
        if (child.is_array() || child.is_object()) {
          begin_emit_frame(stack, child, frame.depth + 1, {});
        } else {
          frame.elements.push_back(emit_scalar(out, child));
        }
      } else {
        const std::string_view key = frame.source.key_at(index);
        if (child.is_array() || child.is_object()) {
          begin_emit_frame(stack, child, frame.depth + 1, key);
        } else {
          frame.members.push_back(
              engine::builder::object_entry{key, emit_scalar(out, child)});
        }
      }
      continue;
    }
    const bool array = frame.array;
    const std::string_view key = frame.key;
    const std::uint32_t id =
        array ? out.make_array_from(frame.elements.data(),
                                    frame.elements.size())
              : out.make_object_from(frame.members.data(),
                                     frame.members.size());
    stack.pop_back();
    if (stack.empty()) {
      result = id;
      break;
    }
    emit_frame& parent = stack.back();
    if (parent.array) {
      parent.elements.push_back(id);
    } else {
      parent.members.push_back(engine::builder::object_entry{key, id});
    }
  }
  return result;
}

inline engine::result<engine::document> set_impl(
    const engine::value& root, const token_sequence& tokens,
    const engine::value& replacement, std::string_view path) {
  if (!root.valid()) {
    return invalid_root_error(path);
  }
  std::vector<path_step> steps;
  steps.reserve(tokens.size());
  engine::value current = root;
  for (const std::string& token : tokens) {
    if (current.is_object()) {
      std::size_t member = 0;
      const std::size_t count = current.size();
      for (; member < count; ++member) {
        if (std::string_view{current.key_at(member)} ==
            std::string_view{token}) {
          break;
        }
      }
      if (member == count) {
        return missing_key_error(token, path);
      }
      steps.push_back(path_step{false, member});
      current = current[member];
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!parse_array_index(token, index)) {
        return invalid_array_index_error(path);
      }
      if (index >= current.size()) {
        return array_out_of_range_error(path);
      }
      steps.push_back(path_step{true, index});
      current = current[index];
    } else {
      return scalar_step_error(path);
    }
  }
  if (!replacement.valid()) {
    return pointer_error(engine::error_code::type_mismatch,
                         "invalid replacement value", path);
  }
  engine::builder out;
  const std::uint32_t root_index =
      emit_with_replacement(out, root, replacement, steps);
  return out.finish(root_index);
}

}  // namespace detail

// Deep-copies the document root and replaces the value addressed by pointer.
inline engine::result<engine::document> set(const engine::document& doc,
                                            std::string_view pointer,
                                            const engine::value& replacement) {
  if (!doc.root().valid()) {
    return detail::invalid_root_error(pointer);
  }
  engine::result<token_sequence> parsed = parse(pointer);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  return detail::set_impl(doc.root(), *parsed, replacement, pointer);
}

inline engine::result<engine::document> set(const engine::value& root,
                                            std::string_view pointer,
                                            const engine::value& replacement) {
  if (!root.valid()) {
    return detail::invalid_root_error(pointer);
  }
  engine::result<token_sequence> parsed = parse(pointer);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  return detail::set_impl(root, *parsed, replacement, pointer);
}

// Deep-copies the document root and replaces the value addressed by decoded
// tokens. Errors carry format(tokens) as their pointer path.
inline engine::result<engine::document> set(const engine::document& doc,
                                            const token_sequence& tokens,
                                            const engine::value& replacement) {
  const std::string path = format(tokens);
  return detail::set_impl(doc.root(), tokens, replacement, path);
}

inline engine::result<engine::document> set(const engine::value& root,
                                            const token_sequence& tokens,
                                            const engine::value& replacement) {
  const std::string path = format(tokens);
  return detail::set_impl(root, tokens, replacement, path);
}

}  // namespace reflect::json::pointer
