module;

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.json.patch;

import reflect.engine;
import reflect.engine.format;
import reflect.json.parser;

// Deterministic JSON Patch (RFC 6902) and JSON Pointer (RFC 6901) support.
//
// apply_patch(target, patch):
//   Applies an RFC 6902 operation array to a deep copy of target and returns
//   the resulting document. Operations run in array order; any failure returns
//   an error and no partial document (the caller's target is never modified).
//   Supported operations: add, remove, replace, move, copy, test.
//   Path handling follows RFC 6901: "" is the whole document, otherwise the
//   pointer starts with '/' and tokens are split on '/', with ~1 decoding to
//   '/' and ~0 decoding to '~'. Array indices are "0" or a nonzero digit
//   followed by digits; "-" appends only for add and is a literal object key
//   when the parent is an object. Array add accepts indices 0..size and
//   inserts; array remove/replace/test require an existing index. Object add
//   replaces an existing member in place or appends a new member. add at ""
//   and replace at "" replace the whole document. remove at "" fails with
//   invalid_pointer. move is remove followed by add; the source and
//   destination pointers are compared by decoded token sequence, a move whose
//   destination is a proper child of the source fails with conflict, and a
//   move to the same decoded location is a validated no-op. copy clones the
//   source value before adding it. test uses deep equality below.
//
// Deep equality (shared by test and diff):
//   null == null; booleans compare by value; numbers compare by exact
//   mathematical value (1 == 1.0, -0.0 == 0.0; integer/double comparisons are
//   exact); strings compare byte-wise; arrays compare by length and element
//   order; objects compare by key set and equal member values regardless of
//   member order. Duplicate object keys in low-level documents are
//   canonicalized before patching/diffing: the last value for a key wins at
//   the key's first position (matching the default last_wins parse policy).
//
// Error contract:
//   Parse failures from the textual overloads carry the parser's byte offset
//   and 1-based line/column. Semantic operation failures leave offset,
//   line, and column at 0 because the document model does not retain token
//   offsets. Codes and messages:
//     type_mismatch "patch must be an array" (path "")
//     type_mismatch "operation must be an object" (path "/<index>")
//     missing_key "<member>" ("missing op", "missing path", "missing value",
//                  "missing from") with path "/<index>"
//     type_mismatch "op must be a string", "path must be a string",
//                   "from must be a string" with path "/<index>"
//     syntax        "unknown patch operation '<op>'" with path "/<index>"
//     invalid_pointer "pointer must start with '/'",
//                     "invalid pointer escape",
//                     "invalid array index in pointer",
//                     "cannot remove document root" with path = pointer
//     missing_key "missing key '<key>'" with path = pointer
//     out_of_range "array index out of range" with path = pointer
//     type_mismatch "pointer step into scalar value" with path = pointer
//     conflict "test failed: values are not equal" with path = target pointer
//     conflict "move destination is inside source" with path = destination
//   Validation order per operation: operation object, "op" presence/type,
//   "path" presence/type, recognized op name, required "value"/"from"
//   presence/type, pointer syntax for "path" then "from", then execution.
//
// diff(left, right):
//   Produces a deterministic RFC 6902 patch containing only add, remove, and
//   replace operations such that applying it to left yields a document
//   semantically equal to right under the equality above. Algorithm:
//     - equal(left, right): emit nothing (an equal pair produces []).
//     - both objects: walk left members in order; keys absent from right emit
//       remove, common keys recurse; then walk right members in order and emit
//       add for keys absent from left. Member order differences alone emit
//       nothing.
//     - both arrays: recurse on the common prefix in ascending index order;
//       extra left elements emit remove in descending index order; extra right
//       elements emit add with path "-" in ascending order.
//     - otherwise emit replace with the right value.
//   Operation objects always list members in the order op, path, value (or
//   op, path for remove). Path tokens escape '~' as ~0 and '/' as ~1. The
//   output depends only on the input values, with no ordering heuristics.
//   diff on documents cannot fail; diff_json parses both inputs with the same
//   parse_options and propagates the first parse error (target, then patch
//   side order: left first, then right).

export namespace reflect::json::patch {

using parse_options = engine::format::parse_options;

namespace detail {

struct node {
  engine::kind kind = engine::kind::null_value;
  bool boolean = false;
  std::int64_t integer = 0;
  double floating = 0.0;
  std::string string;
  std::string key;
  std::vector<node> array;
  std::vector<node> object;
};

inline node make_bool_node(bool value) {
  node out;
  out.kind = engine::kind::boolean;
  out.boolean = value;
  return out;
}

inline node make_int_node(std::int64_t value) {
  node out;
  out.kind = engine::kind::integer;
  out.integer = value;
  return out;
}

inline node make_double_node(double value) {
  node out;
  out.kind = engine::kind::floating;
  out.floating = value;
  return out;
}

inline node make_string_node(std::string value) {
  node out;
  out.kind = engine::kind::string;
  out.string = std::move(value);
  return out;
}

inline node make_array_node(std::vector<node> value) {
  node out;
  out.kind = engine::kind::array;
  out.array = std::move(value);
  return out;
}

inline node make_object_node(std::vector<node> value) {
  node out;
  out.kind = engine::kind::object;
  out.object = std::move(value);
  return out;
}

inline void set_member_value(node& member, const node& value) {
  std::string preserved_key = std::move(member.key);
  member = value;
  member.key = std::move(preserved_key);
}

inline void set_member_value(node& member, node&& value) {
  std::string preserved_key = std::move(member.key);
  member = std::move(value);
  member.key = std::move(preserved_key);
}

inline bool initialize_node_from_value(node& out, const engine::value& input) {
  out.kind = input.type();
  switch (out.kind) {
    case engine::kind::null_value:
      return false;
    case engine::kind::boolean:
      out.boolean = input.as_bool();
      return false;
    case engine::kind::integer:
      out.integer = input.as_int64();
      return false;
    case engine::kind::floating:
      out.floating = input.as_double();
      return false;
    case engine::kind::string:
      out.string = std::string{input.as_string()};
      return false;
    case engine::kind::array:
      out.array.reserve(input.size());
      return true;
    case engine::kind::object:
      out.object.reserve(input.size());
      return true;
  }
  return false;
}

struct convert_frame {
  engine::value source;
  node* target = nullptr;
  std::size_t next = 0;
  bool object = false;
  std::unordered_map<std::string, std::size_t> index_by_key;
};

inline node from_value(const engine::value& input) {
  node root;
  if (!initialize_node_from_value(root, input)) {
    return root;
  }
  std::vector<convert_frame> stack;
  stack.reserve(64);
  stack.push_back(convert_frame{input, &root, 0,
                                root.kind == engine::kind::object, {}});
  if (stack.back().object) {
    stack.back().index_by_key.reserve(input.size());
  }
  while (!stack.empty()) {
    if (stack.back().next >= stack.back().source.size()) {
      stack.pop_back();
      continue;
    }
    const std::size_t index = stack.back().next;
    const engine::value child_source = stack.back().source[index];
    const bool is_object = stack.back().object;
    std::string key;
    if (is_object) {
      key = std::string{stack.back().source.key_at(index)};
    }
    ++stack.back().next;

    node child;
    const bool child_is_container =
        initialize_node_from_value(child, child_source);
    node* child_target = nullptr;
    if (is_object) {
      convert_frame& top = stack.back();
      const auto found = top.index_by_key.find(key);
      if (found != top.index_by_key.end()) {
        node& member = top.target->object[found->second];
        set_member_value(member, std::move(child));
        child_target = &member;
      } else {
        child.key = key;
        top.target->object.push_back(std::move(child));
        const std::size_t position = top.target->object.size() - 1;
        child_target = &top.target->object[position];
        top.index_by_key.emplace(key, position);
      }
    } else {
      convert_frame& top = stack.back();
      top.target->array.push_back(std::move(child));
      child_target = &top.target->array.back();
    }
    if (child_is_container) {
      convert_frame frame;
      frame.source = child_source;
      frame.target = child_target;
      frame.next = 0;
      frame.object = child_source.is_object();
      if (frame.object) {
        frame.index_by_key.reserve(child_source.size());
      }
      stack.push_back(std::move(frame));
    }
  }
  return root;
}

inline std::uint32_t emit_scalar_node(engine::builder& out,
                                      const node& input) {
  switch (input.kind) {
    case engine::kind::null_value:
      return out.make_null();
    case engine::kind::boolean:
      return out.make_bool(input.boolean);
    case engine::kind::integer:
      return out.make_int64(input.integer);
    case engine::kind::floating:
      return out.make_double(input.floating);
    case engine::kind::string:
      return out.make_string(input.string);
    case engine::kind::array:
    case engine::kind::object:
      return out.make_null();
  }
  return out.make_null();
}

struct emit_frame {
  const node* source = nullptr;
  std::size_t next = 0;
  std::vector<std::uint32_t> elements;
  std::vector<engine::builder::object_entry> members;
};

inline engine::document to_document(const node& input) {
  engine::builder out;
  if (input.kind != engine::kind::array &&
      input.kind != engine::kind::object) {
    return out.finish(emit_scalar_node(out, input));
  }
  std::vector<emit_frame> stack;
  stack.reserve(64);
  stack.push_back(emit_frame{&input, 0, {}, {}});
  std::uint32_t root = 0;
  while (!stack.empty()) {
    emit_frame& top = stack.back();
    const node* source = top.source;
    const std::size_t count = source->kind == engine::kind::array
                                  ? source->array.size()
                                  : source->object.size();
    if (top.next < count) {
      const std::size_t index = top.next++;
      const node* child = source->kind == engine::kind::array
                              ? &source->array[index]
                              : &source->object[index];
      if (child->kind == engine::kind::array ||
          child->kind == engine::kind::object) {
        stack.push_back(emit_frame{child, 0, {}, {}});
      } else {
        const std::uint32_t id = emit_scalar_node(out, *child);
        if (source->kind == engine::kind::array) {
          top.elements.push_back(id);
        } else {
          top.members.push_back(engine::builder::object_entry{child->key, id});
        }
      }
      continue;
    }
    std::uint32_t id = 0;
    const engine::kind container_kind = source->kind;
    if (container_kind == engine::kind::array) {
      id = out.make_array(std::move(top.elements));
    } else {
      id = out.make_object(std::move(top.members));
    }
    const node* completed = top.source;
    stack.pop_back();
    if (stack.empty()) {
      root = id;
    } else {
      emit_frame& parent = stack.back();
      if (parent.source->kind == engine::kind::array) {
        parent.elements.push_back(id);
      } else {
        parent.members.push_back(
            engine::builder::object_entry{completed->key, id});
      }
    }
  }
  return out.finish(root);
}

inline const node* find_member(const node& object, std::string_view key) {
  if (object.kind != engine::kind::object) {
    return nullptr;
  }
  for (const node& entry : object.object) {
    if (entry.key == key) {
      return &entry;
    }
  }
  return nullptr;
}

inline std::optional<engine::value> find_last_member(const engine::value& object,
                                                     std::string_view key) {
  if (!object.is_object()) {
    return std::nullopt;
  }
  std::optional<engine::value> found;
  const std::size_t count = object.size();
  for (std::size_t index = 0; index < count; ++index) {
    if (object.key_at(index) == key) {
      found = object[index];
    }
  }
  return found;
}

inline bool int_equals_double(std::int64_t integer, double floating) noexcept {
  constexpr double limit = 9223372036854775808.0;  // 2^63
  if (!(floating >= -limit && floating < limit)) {
    return false;
  }
  if (std::trunc(floating) != floating) {
    return false;
  }
  return static_cast<std::int64_t>(floating) == integer;
}

inline bool equal(const node& left_root, const node& right_root) {
  std::vector<std::pair<const node*, const node*>> pairs;
  pairs.reserve(64);
  pairs.emplace_back(&left_root, &right_root);
  while (!pairs.empty()) {
    const auto [left_ptr, right_ptr] = pairs.back();
    pairs.pop_back();
    const node& left = *left_ptr;
    const node& right = *right_ptr;
    const bool left_number = left.kind == engine::kind::integer ||
                             left.kind == engine::kind::floating;
    const bool right_number = right.kind == engine::kind::integer ||
                              right.kind == engine::kind::floating;
    if (left_number && right_number) {
      if (left.kind == engine::kind::integer &&
          right.kind == engine::kind::integer) {
        if (left.integer != right.integer) {
          return false;
        }
        continue;
      }
      if (left.kind == engine::kind::floating &&
          right.kind == engine::kind::floating) {
        if (left.floating != right.floating) {
          return false;
        }
        continue;
      }
      if (left.kind == engine::kind::integer) {
        if (!int_equals_double(left.integer, right.floating)) {
          return false;
        }
        continue;
      }
      if (!int_equals_double(right.integer, left.floating)) {
        return false;
      }
      continue;
    }
    if (left.kind != right.kind) {
      return false;
    }
    switch (left.kind) {
      case engine::kind::null_value:
        continue;
      case engine::kind::boolean:
        if (left.boolean != right.boolean) {
          return false;
        }
        continue;
      case engine::kind::string:
        if (left.string != right.string) {
          return false;
        }
        continue;
      case engine::kind::array:
        if (left.array.size() != right.array.size()) {
          return false;
        }
        for (std::size_t index = 0; index < left.array.size(); ++index) {
          pairs.emplace_back(&left.array[index], &right.array[index]);
        }
        continue;
      case engine::kind::object: {
        if (left.object.size() != right.object.size()) {
          return false;
        }
        std::vector<bool> matched(right.object.size(), false);
        for (const node& entry : left.object) {
          bool found = false;
          for (std::size_t index = 0; index < right.object.size();
               ++index) {
            if (matched[index] || right.object[index].key != entry.key) {
              continue;
            }
            matched[index] = true;
            pairs.emplace_back(&entry, &right.object[index]);
            found = true;
            break;
          }
          if (!found) {
            return false;
          }
        }
        continue;
      }
      case engine::kind::integer:
      case engine::kind::floating:
        return false;
    }
  }
  return true;
}

inline std::unexpected<engine::error> failure(engine::error_code code,
                                              std::string message,
                                              std::string path) {
  return std::unexpected<engine::error>{engine::error{
      0, std::move(message), code, 0, 0, std::move(path)}};
}

inline std::optional<engine::error> parse_failure(engine::error_code code,
                                                  std::string message,
                                                  std::string path) {
  return engine::error{0, std::move(message), code, 0, 0, std::move(path)};
}

struct pointer {
  std::string text;
  std::vector<std::string> tokens;
};

inline bool decode_token(std::string_view raw, std::string& out) {
  out.clear();
  out.reserve(raw.size());
  for (std::size_t index = 0; index < raw.size(); ++index) {
    if (raw[index] != '~') {
      out.push_back(raw[index]);
      continue;
    }
    if (index + 1 >= raw.size()) {
      return false;
    }
    const char code = raw[++index];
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

inline std::optional<engine::error> parse_pointer(std::string_view raw,
                                                  pointer& out) {
  out.text = std::string{raw};
  out.tokens.clear();
  if (raw.empty()) {
    return std::nullopt;
  }
  if (raw.front() != '/') {
    return parse_failure(engine::error_code::invalid_pointer,
                         "pointer must start with '/'", std::string{raw});
  }
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = raw.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? raw.size() : slash;
    std::string decoded;
    if (!decode_token(raw.substr(position, end - position), decoded)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid pointer escape", std::string{raw});
    }
    out.tokens.push_back(std::move(decoded));
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return std::nullopt;
}

inline bool parse_index(std::string_view token, std::size_t& out) noexcept {
  if (token.empty() || (token.size() > 1 && token.front() == '0')) {
    return false;
  }
  std::size_t parsed = 0;
  for (const char character : token) {
    if (character < '0' || character > '9') {
      return false;
    }
    const std::size_t digit = static_cast<std::size_t>(character - '0');
    if (parsed > (static_cast<std::size_t>(-1) - digit) / 10) {
      return false;
    }
    parsed = parsed * 10 + digit;
  }
  out = parsed;
  return true;
}

inline engine::result<const node*> resolve(const node& root,
                                           const pointer& path) {
  const node* current = &root;
  for (const std::string& token : path.tokens) {
    if (current->kind == engine::kind::object) {
      const node* next = find_member(*current, token);
      if (next == nullptr) {
        return failure(engine::error_code::missing_key,
                       "missing key '" + token + "'", path.text);
      }
      current = next;
    } else if (current->kind == engine::kind::array) {
      std::size_t index = 0;
      if (!parse_index(token, index)) {
        return failure(engine::error_code::invalid_pointer,
                       "invalid array index in pointer", path.text);
      }
      if (index >= current->array.size()) {
        return failure(engine::error_code::out_of_range,
                       "array index out of range", path.text);
      }
      current = &current->array[index];
    } else {
      return failure(engine::error_code::type_mismatch,
                     "pointer step into scalar value", path.text);
    }
  }
  return current;
}

inline engine::result<node*> resolve_parent(node& root, const pointer& path) {
  node* current = &root;
  for (std::size_t token_index = 0; token_index + 1 < path.tokens.size();
       ++token_index) {
    const std::string& token = path.tokens[token_index];
    if (current->kind == engine::kind::object) {
      node* next = nullptr;
      for (auto& entry : current->object) {
        if (entry.key == token) {
          next = &entry;
          break;
        }
      }
      if (next == nullptr) {
        return failure(engine::error_code::missing_key,
                       "missing key '" + token + "'", path.text);
      }
      current = next;
    } else if (current->kind == engine::kind::array) {
      std::size_t index = 0;
      if (!parse_index(token, index)) {
        return failure(engine::error_code::invalid_pointer,
                       "invalid array index in pointer", path.text);
      }
      if (index >= current->array.size()) {
        return failure(engine::error_code::out_of_range,
                       "array index out of range", path.text);
      }
      current = &current->array[index];
    } else {
      return failure(engine::error_code::type_mismatch,
                     "pointer step into scalar value", path.text);
    }
  }
  return current;
}

inline std::optional<engine::error> add_at(node& root, const pointer& path,
                                           const node& value) {
  if (path.tokens.empty()) {
    root = value;
    return std::nullopt;
  }
  engine::result<node*> parent_result = resolve_parent(root, path);
  if (!parent_result) {
    return std::move(parent_result.error());
  }
  node& parent = **parent_result;
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    for (node& entry : parent.object) {
      if (entry.key == token) {
        set_member_value(entry, value);
        return std::nullopt;
      }
    }
    node added = value;
    added.key = token;
    parent.object.push_back(std::move(added));
    return std::nullopt;
  }
  if (parent.kind == engine::kind::array) {
    if (token == "-") {
      parent.array.push_back(value);
      return std::nullopt;
    }
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid array index in pointer", path.text);
    }
    if (index > parent.array.size()) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    parent.array.insert(parent.array.begin() +
                            static_cast<std::ptrdiff_t>(index),
                        value);
    return std::nullopt;
  }
  return parse_failure(engine::error_code::type_mismatch,
                       "pointer step into scalar value", path.text);
}

inline std::optional<engine::error> replace_at(node& root, const pointer& path,
                                               const node& value) {
  if (path.tokens.empty()) {
    root = value;
    return std::nullopt;
  }
  engine::result<node*> parent_result = resolve_parent(root, path);
  if (!parent_result) {
    return std::move(parent_result.error());
  }
  node& parent = **parent_result;
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    for (node& entry : parent.object) {
      if (entry.key == token) {
        set_member_value(entry, value);
        return std::nullopt;
      }
    }
    return parse_failure(engine::error_code::missing_key,
                         "missing key '" + token + "'", path.text);
  }
  if (parent.kind == engine::kind::array) {
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid array index in pointer", path.text);
    }
    if (index >= parent.array.size()) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    parent.array[index] = value;
    return std::nullopt;
  }
  return parse_failure(engine::error_code::type_mismatch,
                       "pointer step into scalar value", path.text);
}

inline engine::result<node> remove_at(node& root, const pointer& path) {
  if (path.tokens.empty()) {
    return failure(engine::error_code::invalid_pointer,
                   "cannot remove document root", path.text);
  }
  engine::result<node*> parent_result = resolve_parent(root, path);
  if (!parent_result) {
    return std::unexpected<engine::error>{std::move(parent_result.error())};
  }
  node& parent = **parent_result;
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    for (std::size_t index = 0; index < parent.object.size(); ++index) {
      if (parent.object[index].key == token) {
        node removed = std::move(parent.object[index]);
        removed.key.clear();
        parent.object.erase(parent.object.begin() +
                            static_cast<std::ptrdiff_t>(index));
        return removed;
      }
    }
    return failure(engine::error_code::missing_key,
                   "missing key '" + token + "'", path.text);
  }
  if (parent.kind == engine::kind::array) {
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return failure(engine::error_code::invalid_pointer,
                     "invalid array index in pointer", path.text);
    }
    if (index >= parent.array.size()) {
      return failure(engine::error_code::out_of_range,
                     "array index out of range", path.text);
    }
    node removed = std::move(parent.array[index]);
    parent.array.erase(parent.array.begin() +
                       static_cast<std::ptrdiff_t>(index));
    return removed;
  }
  return failure(engine::error_code::type_mismatch,
                 "pointer step into scalar value", path.text);
}

inline std::string escape_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (const char character : token) {
    if (character == '~') {
      out += "~0";
    } else if (character == '/') {
      out += "~1";
    } else {
      out.push_back(character);
    }
  }
  return out;
}

inline std::string child_path(const std::string& base,
                              std::string_view token) {
  std::string out = base;
  out.push_back('/');
  out += escape_token(token);
  return out;
}

inline std::string index_path(const std::string& base, std::size_t index) {
  std::string out = base;
  out.push_back('/');
  out += std::to_string(index);
  return out;
}

inline node make_operation(const char* name, std::string path,
                           const node* value) {
  std::vector<node> members;
  members.reserve(value == nullptr ? 2 : 3);
  node op_member = make_string_node(name);
  op_member.key = "op";
  members.push_back(std::move(op_member));
  node path_member = make_string_node(std::move(path));
  path_member.key = "path";
  members.push_back(std::move(path_member));
  if (value != nullptr) {
    node value_member = *value;
    value_member.key = "value";
    members.push_back(std::move(value_member));
  }
  return make_object_node(std::move(members));
}

enum class diff_task_kind : std::uint8_t {
  compare,
  emit_remove,
  emit_add,
  emit_replace,
};

struct diff_task {
  diff_task_kind kind = diff_task_kind::compare;
  const node* left = nullptr;
  const node* right = nullptr;
  std::string path;
};

inline void diff_nodes(const node& left_root, const node& right_root,
                       const std::string& root_path,
                       std::vector<node>& operations) {
  std::vector<diff_task> stack;
  stack.reserve(64);
  stack.push_back(diff_task{diff_task_kind::compare, &left_root, &right_root,
                            root_path});
  std::vector<diff_task> pending;
  while (!stack.empty()) {
    diff_task task = std::move(stack.back());
    stack.pop_back();
    if (task.kind == diff_task_kind::emit_remove) {
      operations.push_back(
          make_operation("remove", std::move(task.path), nullptr));
      continue;
    }
    if (task.kind == diff_task_kind::emit_add) {
      operations.push_back(
          make_operation("add", std::move(task.path), task.right));
      continue;
    }
    if (task.kind == diff_task_kind::emit_replace) {
      operations.push_back(
          make_operation("replace", std::move(task.path), task.right));
      continue;
    }
    const node& left = *task.left;
    const node& right = *task.right;
    if (equal(left, right)) {
      continue;
    }
    if (left.kind == engine::kind::object &&
        right.kind == engine::kind::object) {
      pending.clear();
      for (const node& entry : left.object) {
        const std::string member_path = child_path(task.path, entry.key);
        const node* other = find_member(right, entry.key);
        if (other == nullptr) {
          pending.push_back(diff_task{diff_task_kind::emit_remove, nullptr,
                                      nullptr, member_path});
        } else {
          pending.push_back(diff_task{diff_task_kind::compare, &entry, other,
                                      member_path});
        }
      }
      for (const node& entry : right.object) {
        if (find_member(left, entry.key) == nullptr) {
          pending.push_back(diff_task{
              diff_task_kind::emit_add, nullptr, &entry,
              child_path(task.path, entry.key)});
        }
      }
      for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        stack.push_back(std::move(*it));
      }
      continue;
    }
    if (left.kind == engine::kind::array &&
        right.kind == engine::kind::array) {
      const std::size_t common =
          left.array.size() < right.array.size() ? left.array.size()
                                                 : right.array.size();
      pending.clear();
      for (std::size_t index = 0; index < common; ++index) {
        pending.push_back(diff_task{
            diff_task_kind::compare, &left.array[index],
            &right.array[index], index_path(task.path, index)});
      }
      if (left.array.size() > common) {
        for (std::size_t index = left.array.size(); index > common; --index) {
          pending.push_back(diff_task{
              diff_task_kind::emit_remove, nullptr, nullptr,
              index_path(task.path, index - 1)});
        }
      }
      for (std::size_t index = common; index < right.array.size(); ++index) {
        pending.push_back(diff_task{
            diff_task_kind::emit_add, nullptr, &right.array[index],
            task.path + "/-"});
      }
      for (auto it = pending.rbegin(); it != pending.rend(); ++it) {
        stack.push_back(std::move(*it));
      }
      continue;
    }
    operations.push_back(make_operation("replace", task.path, &right));
  }
}

}  // namespace detail

inline engine::result<engine::document> apply_patch(
    const engine::document& target_doc, const engine::document& patch_doc) {
  detail::node result = detail::from_value(target_doc.root());
  const engine::value patch_root = patch_doc.root();
  if (!patch_root.is_array()) {
    return detail::failure(engine::error_code::type_mismatch,
                           "patch must be an array", {});
  }
  const std::size_t operation_count = patch_root.size();
  for (std::size_t index = 0; index < operation_count; ++index) {
    const engine::value operation = patch_root[index];
    const std::string operation_path = "/" + std::to_string(index);
    if (!operation.is_object()) {
      return detail::failure(engine::error_code::type_mismatch,
                             "operation must be an object", operation_path);
    }
    const std::optional<engine::value> op_member = detail::find_last_member(operation, "op");
    if (!op_member.has_value()) {
      return detail::failure(engine::error_code::missing_key, "missing op",
                             operation_path);
    }
    if (!op_member->is_string()) {
      return detail::failure(engine::error_code::type_mismatch,
                             "op must be a string", operation_path);
    }
    const std::optional<engine::value> path_member = detail::find_last_member(operation, "path");
    if (!path_member.has_value()) {
      return detail::failure(engine::error_code::missing_key, "missing path",
                             operation_path);
    }
    if (!path_member->is_string()) {
      return detail::failure(engine::error_code::type_mismatch,
                             "path must be a string", operation_path);
    }
    const std::string_view op_name = op_member->as_string();
    const std::string_view path_text = path_member->as_string();
    const bool needs_value = op_name == "add" || op_name == "replace" ||
                             op_name == "test";
    const bool needs_from = op_name == "move" || op_name == "copy";
    if (!needs_value && !needs_from && op_name != "remove") {
      return detail::failure(engine::error_code::syntax,
                             "unknown patch operation '" +
                                 std::string{op_name} + "'",
                             operation_path);
    }
    std::optional<engine::value> value_member;
    if (needs_value) {
      value_member = detail::find_last_member(operation, "value");
      if (!value_member.has_value()) {
        return detail::failure(engine::error_code::missing_key,
                               "missing value", operation_path);
      }
    }
    std::optional<engine::value> from_member;
    if (needs_from) {
      from_member = detail::find_last_member(operation, "from");
      if (!from_member.has_value()) {
        return detail::failure(engine::error_code::missing_key,
                               "missing from", operation_path);
      }
      if (!from_member->is_string()) {
        return detail::failure(engine::error_code::type_mismatch,
                               "from must be a string", operation_path);
      }
    }
    detail::pointer path;
    if (const auto error = detail::parse_pointer(path_text, path)) {
      return std::unexpected<engine::error>{std::move(*error)};
    }
    detail::pointer from;
    if (needs_from) {
      if (const auto error =
              detail::parse_pointer(from_member->as_string(), from)) {
        return std::unexpected<engine::error>{std::move(*error)};
      }
    }
    if (op_name == "add") {
      const detail::node value = detail::from_value(*value_member);
      if (auto error = detail::add_at(result, path, value)) {
        return std::unexpected<engine::error>{std::move(*error)};
      }
    } else if (op_name == "remove") {
      engine::result<detail::node> removed =
          detail::remove_at(result, path);
      if (!removed) {
        return std::unexpected<engine::error>{std::move(removed.error())};
      }
    } else if (op_name == "replace") {
      const detail::node value = detail::from_value(*value_member);
      if (auto error = detail::replace_at(result, path, value)) {
        return std::unexpected<engine::error>{std::move(*error)};
      }
    } else if (op_name == "test") {
      engine::result<const detail::node*> found =
          detail::resolve(result, path);
      if (!found) {
        return std::unexpected<engine::error>{std::move(found.error())};
      }
      const detail::node value = detail::from_value(*value_member);
      if (!detail::equal(**found, value)) {
        return detail::failure(engine::error_code::conflict,
                               "test failed: values are not equal",
                               std::string{path_text});
      }
    } else if (op_name == "move") {
      if (from.tokens == path.tokens) {
        engine::result<const detail::node*> found =
            detail::resolve(result, from);
        if (!found) {
          return std::unexpected<engine::error>{std::move(found.error())};
        }
      } else {
        bool destination_inside_source = false;
        if (from.tokens.size() < path.tokens.size()) {
          destination_inside_source = true;
          for (std::size_t token_index = 0; token_index < from.tokens.size();
               ++token_index) {
            if (from.tokens[token_index] != path.tokens[token_index]) {
              destination_inside_source = false;
              break;
            }
          }
        }
        if (destination_inside_source) {
          return detail::failure(engine::error_code::conflict,
                                 "move destination is inside source",
                                 std::string{path_text});
        }
        engine::result<detail::node> removed =
            detail::remove_at(result, from);
        if (!removed) {
          return std::unexpected<engine::error>{std::move(removed.error())};
        }
        if (auto error = detail::add_at(result, path, *removed)) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
      }
    } else {
      engine::result<const detail::node*> found =
          detail::resolve(result, from);
      if (!found) {
        return std::unexpected<engine::error>{std::move(found.error())};
      }
      const detail::node copied = **found;
      if (auto error = detail::add_at(result, path, copied)) {
        return std::unexpected<engine::error>{std::move(*error)};
      }
    }
  }
  return detail::to_document(result);
}

inline engine::result<engine::document> apply_patch(
    const engine::document& target_doc, std::string_view patch_json,
    const parse_options& options = {}) {
  engine::result<engine::document> patch_document =
      parser::parse(patch_json, options);
  if (!patch_document) {
    return std::unexpected<engine::error>{std::move(patch_document.error())};
  }
  return apply_patch(target_doc, *patch_document);
}

inline engine::result<engine::document> apply_patch(
    std::string_view target_json, std::string_view patch_json,
    const parse_options& options = {}) {
  engine::result<engine::document> target = parser::parse(target_json, options);
  if (!target) {
    return std::unexpected<engine::error>{std::move(target.error())};
  }
  engine::result<engine::document> patch_document =
      parser::parse(patch_json, options);
  if (!patch_document) {
    return std::unexpected<engine::error>{std::move(patch_document.error())};
  }
  return apply_patch(*target, *patch_document);
}

inline engine::result<engine::document> diff(const engine::document& left,
                                             const engine::document& right) {
  const detail::node left_node = detail::from_value(left.root());
  const detail::node right_node = detail::from_value(right.root());
  std::vector<detail::node> operations;
  detail::diff_nodes(left_node, right_node, std::string{}, operations);
  return detail::to_document(
      detail::make_array_node(std::move(operations)));
}

inline engine::result<engine::document> diff_json(
    std::string_view left_json, std::string_view right_json,
    const parse_options& options = {}) {
  engine::result<engine::document> left = parser::parse(left_json, options);
  if (!left) {
    return std::unexpected<engine::error>{std::move(left.error())};
  }
  engine::result<engine::document> right = parser::parse(right_json, options);
  if (!right) {
    return std::unexpected<engine::error>{std::move(right.error())};
  }
  return diff(*left, *right);
}

}  // namespace reflect::json::patch
