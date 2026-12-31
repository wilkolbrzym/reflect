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

enum class syntax_status : std::uint8_t {
  ok,
  missing_slash,
  invalid_escape,
};

struct syntax_result {
  syntax_status status = syntax_status::ok;
  std::size_t token_count = 0;
};

// Validates the complete pointer before traversal and counts reference tokens.
inline syntax_result scan_pointer_syntax(std::string_view pointer) noexcept {
  if (pointer.empty()) {
    return {};
  }
  if (pointer.front() != '/') {
    return {syntax_status::missing_slash, 0};
  }
  std::size_t token_count = 0;
  for (std::size_t i = 0; i < pointer.size(); ++i) {
    const char character = pointer[i];
    if (character == '/') {
      ++token_count;
    } else if (character == '~') {
      if (i + 1 >= pointer.size() ||
          (pointer[i + 1] != '0' && pointer[i + 1] != '1')) {
        return {syntax_status::invalid_escape, 0};
      }
      ++i;
    }
  }
  return {syntax_status::ok, token_count};
}

// Visits decoded tokens after scan_pointer_syntax returned ok and pointer is
// nonempty. Unescaped tokens are passed as views into pointer; escaped tokens
// use one reusable scratch buffer, avoiding per-token allocations. visit
// returns false to stop early.
template <class Visit>
inline void visit_pointer_tokens(std::string_view pointer, Visit&& visit) {
  std::string decoded;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    const std::string_view raw =
        pointer.substr(position, end - position);
    if (raw.find('~') == std::string_view::npos) {
      if (!visit(raw)) {
        return;
      }
    } else {
      decoded.clear();
      decoded.reserve(raw.size());
      for (std::size_t i = 0; i < raw.size(); ++i) {
        const char character = raw[i];
        if (character != '~') {
          decoded.push_back(character);
          continue;
        }
        const char escape = raw[++i];
        decoded.push_back(escape == '0' ? '~' : '/');
      }
      if (!visit(std::string_view{decoded})) {
        return;
      }
    }
    if (slash == std::string_view::npos) {
      return;
    }
    position = slash + 1;
  }
}

// Shared RFC 6901 traversal for engine and on-demand value handles. The
// failure callback constructs the caller's error with the same code, message,
// and failing value, preserving both zero-location and located contracts.
template <class Value, class Fail>
inline engine::result<Value> walk_pointer_tokens(
    const Value& root, std::string_view pointer, Fail&& fail) {
  if (!root.valid()) {
    return fail(root, engine::error_code::missing_key,
                std::string{"invalid root value"});
  }
  const syntax_result syntax = scan_pointer_syntax(pointer);
  if (syntax.status == syntax_status::missing_slash) {
    return fail(root, engine::error_code::invalid_pointer,
                std::string{"pointer must start with '/'"});
  }
  if (syntax.status == syntax_status::invalid_escape) {
    return fail(root, engine::error_code::invalid_pointer,
                std::string{"invalid pointer escape"});
  }
  if (pointer.empty()) {
    return root;
  }
  Value current = root;
  std::optional<engine::error> failure;
  visit_pointer_tokens(pointer, [&](std::string_view token) {
    if (current.is_object()) {
      std::optional<Value> next = current.find(token);
      if (!next.has_value()) {
        failure.emplace(fail(current, engine::error_code::missing_key,
                             "missing key '" + std::string{token} + "'")
                           .error());
        return false;
      }
      current = *next;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!parse_array_index(token, index)) {
        failure.emplace(
            fail(current, engine::error_code::invalid_pointer,
                 std::string{"invalid array index in pointer"})
                .error());
        return false;
      }
      if (index >= current.size()) {
        failure.emplace(fail(current, engine::error_code::out_of_range,
                             std::string{"array index out of range"})
                            .error());
        return false;
      }
      current = current[index];
    } else {
      failure.emplace(fail(current, engine::error_code::type_mismatch,
                           std::string{"pointer step into scalar value"})
                          .error());
      return false;
    }
    return true;
  });
  if (failure) {
    return std::unexpected<engine::error>{std::move(*failure)};
  }
  return current;
}

}  // namespace detail

// Validates pointer syntax and splits it into decoded reference tokens.
inline engine::result<token_sequence> parse(std::string_view pointer) {
  if (pointer.empty()) {
    return token_sequence{};
  }
  const detail::syntax_result syntax = detail::scan_pointer_syntax(pointer);
  if (syntax.status == detail::syntax_status::missing_slash) {
    return detail::leading_slash_error(pointer);
  }
  if (syntax.status == detail::syntax_status::invalid_escape) {
    return detail::invalid_escape_error(pointer);
  }
  token_sequence tokens;
  tokens.reserve(syntax.token_count);
  detail::visit_pointer_tokens(pointer, [&](std::string_view token) {
    tokens.emplace_back(token);
    return true;
  });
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
// owns the root value. Traversal uses the shared allocation-free token walker.
inline engine::result<engine::value> resolve(const engine::value& root,
                                             std::string_view pointer) {
  return detail::walk_pointer_tokens(
      root, pointer,
      [&](const engine::value&, engine::error_code code,
          std::string message) {
        return detail::pointer_error(code, std::move(message), pointer);
      });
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
  bool on_path = false;
  std::string_view key;
  std::vector<std::uint32_t> elements;
  std::vector<engine::builder::object_entry> members;
};

inline void begin_emit_frame(std::vector<emit_frame>& stack,
                             engine::value source, std::size_t depth,
                             std::string_view key, bool on_path = false) {
  emit_frame frame;
  frame.source = source;
  frame.depth = depth;
  frame.key = key;
  frame.array = source.is_array();
  frame.on_path = on_path;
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
  begin_emit_frame(stack, root, 0, {}, true);
  std::uint32_t result = 0;
  while (!stack.empty()) {
    emit_frame& frame = stack.back();
    const std::size_t count = frame.source.size();
    if (frame.next < count) {
      const std::size_t index = frame.next++;
      const bool selected =
          frame.on_path && frame.depth < steps.size() &&
          steps[frame.depth].index == index;
      if (selected && frame.depth + 1 == steps.size()) {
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
          begin_emit_frame(stack, child, frame.depth + 1, {}, selected);
        } else {
          frame.elements.push_back(emit_scalar(out, child));
        }
      } else {
        const std::string_view key = frame.source.key_at(index);
        if (child.is_array() || child.is_object()) {
          begin_emit_frame(stack, child, frame.depth + 1, key, selected);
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
