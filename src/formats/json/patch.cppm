module;

#include <algorithm>
#include <array>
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.core;
import reflect.sanitize.runtime;
#endif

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

// LIFO stack with inline storage for the common shallow case and a heap
// overflow for deep documents. Keeps iterative traversals stack-safe without
// allocating on every small conversion.
template <class T, std::size_t Inline>
class small_stack {
 public:
  bool empty() const noexcept { return count_ == 0 && overflow_.empty(); }
  T& top() noexcept {
    return overflow_.empty() ? *slots_[count_ - 1] : overflow_.back();
  }

  void push(T value) {
    if (overflow_.empty() && count_ < Inline) {
      slots_[count_].emplace(std::move(value));
      ++count_;
      return;
    }
    overflow_.push_back(std::move(value));
  }

  void pop() noexcept {
    if (!overflow_.empty()) {
      overflow_.pop_back();
      return;
    }
    --count_;
    slots_[count_].reset();
  }

 private:
  std::array<std::optional<T>, Inline> slots_{};
  std::size_t count_ = 0;
  std::vector<T> overflow_;
};

struct node_shallow_copy_tag {};

struct node {
  engine::kind kind = engine::kind::null_value;
  bool boolean = false;
  std::int64_t integer = 0;
  double floating = 0.0;
  std::string string;
  std::string key;
  std::vector<node> array;
  std::vector<node> object;

  node() = default;
  node(const node& other);
  node(const node& other, node_shallow_copy_tag);
  node(node&&) noexcept;
  node& operator=(const node& other);
  node& operator=(node&&) noexcept;
  ~node() noexcept;
};

inline node::node(const node& source, node_shallow_copy_tag)
    : kind(source.kind),
      boolean(source.boolean),
      integer(source.integer),
      floating(source.floating),
      string(source.string),
      key(source.key) {}

struct copy_frame {
  const std::vector<node>* source = nullptr;
  std::vector<node>* target = nullptr;
  std::size_t next = 0;
};

// Copies nested containers with an explicit frame stack so deep value copies
// never grow the call stack once per nesting level.
inline void copy_child_vectors(const std::vector<node>& source,
                               std::vector<node>& target) {
  if (source.empty()) {
    return;
  }
  target.reserve(source.size());
  small_stack<copy_frame, 8> stack;
  stack.push(copy_frame{&source, &target, 0});
  while (!stack.empty()) {
    copy_frame& frame = stack.top();
    if (frame.next >= frame.source->size()) {
      stack.pop();
      continue;
    }
    const std::size_t index = frame.next++;
    const node& source_child = (*frame.source)[index];
    frame.target->emplace_back(source_child, node_shallow_copy_tag{});
    node& target_child = frame.target->back();
    if (!source_child.array.empty()) {
      target_child.array.reserve(source_child.array.size());
      stack.push(copy_frame{&source_child.array, &target_child.array, 0});
    }
    if (!source_child.object.empty()) {
      target_child.object.reserve(source_child.object.size());
      stack.push(copy_frame{&source_child.object, &target_child.object, 0});
    }
  }
}

inline node::node(const node& other)
    : node(other, node_shallow_copy_tag{}) {
  copy_child_vectors(other.array, array);
  copy_child_vectors(other.object, object);
}

inline node::node(node&&) noexcept = default;

inline node& node::operator=(const node& other) {
  if (this == &other) {
    return *this;
  }
  // Build the copy before moving it into place so allocation failure leaves
  // the target unchanged.
  node copy{other};
  *this = std::move(copy);
  return *this;
}

inline node& node::operator=(node&&) noexcept = default;

inline bool children_are_leaves(const node& root) noexcept {
  for (const node& child : root.array) {
    if (!child.array.empty() || !child.object.empty()) {
      return false;
    }
  }
  for (const node& child : root.object) {
    if (!child.array.empty() || !child.object.empty()) {
      return false;
    }
  }
  return true;
}

// Tears down nested node ownership with an explicit pending-vector stack.
// Leaf children are left to the member vector destructors, which only recurse
// one bounded frame because the leaf node destructor returns immediately.
inline void destroy_nested_nodes(node& root) noexcept {
  if (root.array.empty() && root.object.empty()) {
    return;
  }
  if (children_are_leaves(root)) {
    return;
  }
  small_stack<std::vector<node>, 8> pending;
  if (!root.array.empty()) {
    pending.push(std::move(root.array));
  }
  if (!root.object.empty()) {
    pending.push(std::move(root.object));
  }
  while (!pending.empty()) {
    std::vector<node> children = std::move(pending.top());
    pending.pop();
    for (node& child : children) {
      if (!child.array.empty()) {
        pending.push(std::move(child.array));
      }
      if (!child.object.empty()) {
        pending.push(std::move(child.object));
      }
    }
  }
}

inline node::~node() noexcept { destroy_nested_nodes(*this); }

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

inline constexpr std::size_t kIndexedObjectThreshold = 16;

struct convert_frame {
  engine::value source;
  node* target = nullptr;
  std::size_t next = 0;
  bool object = false;
  bool use_index = false;
  std::unordered_map<std::string_view, std::size_t> index_by_key;
};

inline bool frame_uses_index(bool object, std::size_t member_count) noexcept {
  return object && member_count > kIndexedObjectThreshold;
}

inline void configure_convert_frame(convert_frame& frame) {
  frame.use_index = frame_uses_index(frame.object, frame.source.size());
  if (frame.use_index) {
    frame.index_by_key.reserve(frame.source.size());
  }
}

inline void push_convert_frame(small_stack<convert_frame, 8>& stack,
                               const engine::value& source, node* target) {
  convert_frame frame;
  frame.source = source;
  frame.target = target;
  frame.next = 0;
  frame.object = source.is_object();
  configure_convert_frame(frame);
  stack.push(std::move(frame));
}

inline node from_value(const engine::value& input) {
  node root;
  if (!initialize_node_from_value(root, input)) {
    return root;
  }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_patch_node_witness(
      static_cast<std::uint8_t>(root.kind),
      reflect::sanitize::runtime::site_patch_copy_node);
#endif
  small_stack<convert_frame, 8> stack;
  push_convert_frame(stack, input, &root);
  while (!stack.empty()) {
    convert_frame& top = stack.top();
    if (top.next >= top.source.size()) {
      stack.pop();
      continue;
    }
    const std::size_t index = top.next++;
    const engine::value child_source = top.source[index];
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_patch_frame_next_witness(
        top.source.size(), top.next,
        reflect::sanitize::runtime::site_patch_frame_next);
#endif
    node* child_target = nullptr;
    if (top.object) {
      const std::string_view key_view = top.source.key_at(index);
      std::size_t member_index = top.target->object.size();
      bool found_member = false;
      if (top.use_index) {
        const auto found = top.index_by_key.find(key_view);
        if (found != top.index_by_key.end()) {
          member_index = found->second;
          found_member = true;
        }
      } else {
        for (std::size_t position = 0; position < top.target->object.size();
             ++position) {
          if (top.target->object[position].key == key_view) {
            member_index = position;
            found_member = true;
            break;
          }
        }
      }
      if (found_member) {
        node child;
        const bool child_is_container =
            initialize_node_from_value(child, child_source);
        node& member = top.target->object[member_index];
        set_member_value(member, std::move(child));
        child_target = &member;
        if (child_is_container) {
          push_convert_frame(stack, child_source, child_target);
        }
        continue;
      }
      node& added = top.target->object.emplace_back();
      added.key.assign(key_view.data(), key_view.size());
      const bool child_is_container =
          initialize_node_from_value(added, child_source);
      child_target = &added;
      if (top.use_index) {
        top.index_by_key.emplace(key_view, member_index);
      }
      if (child_is_container) {
        push_convert_frame(stack, child_source, child_target);
      }
      continue;
    }
    node& added = top.target->array.emplace_back();
    const bool child_is_container =
        initialize_node_from_value(added, child_source);
    child_target = &added;
    if (child_is_container) {
      push_convert_frame(stack, child_source, child_target);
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

inline void push_emit_frame(small_stack<emit_frame, 8>& stack,
                            const node* source) {
  emit_frame frame;
  frame.source = source;
  if (source->kind == engine::kind::array) {
    frame.elements.reserve(source->array.size());
  } else {
    frame.members.reserve(source->object.size());
  }
  stack.push(std::move(frame));
}

inline std::uint32_t emit_node(engine::builder& out, const node& input) {
  if (input.kind != engine::kind::array &&
      input.kind != engine::kind::object) {
    return emit_scalar_node(out, input);
  }
  small_stack<emit_frame, 8> stack;
  push_emit_frame(stack, &input);
  std::uint32_t root = 0;
  while (!stack.empty()) {
    emit_frame& top = stack.top();
    const node* source = top.source;
    const std::size_t count = source->kind == engine::kind::array
                                  ? source->array.size()
                                  : source->object.size();
    if (top.next < count) {
      const std::size_t index = top.next++;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_patch_frame_next_witness(
          count, top.next, reflect::sanitize::runtime::site_patch_emit_next);
#endif
      const node* child = source->kind == engine::kind::array
                              ? &source->array[index]
                              : &source->object[index];
      if (child->kind == engine::kind::array ||
          child->kind == engine::kind::object) {
        push_emit_frame(stack, child);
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
    stack.pop();
    if (stack.empty()) {
      root = id;
    } else {
      emit_frame& parent = stack.top();
      if (parent.source->kind == engine::kind::array) {
        parent.elements.push_back(id);
      } else {
        parent.members.push_back(
            engine::builder::object_entry{completed->key, id});
      }
    }
  }
  return root;
}

inline engine::document to_document(const node& input) {
  engine::builder out;
  return out.finish(emit_node(out, input));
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

inline bool leaf_equal(const node& left, const node& right) noexcept {
  const bool left_number = left.kind == engine::kind::integer ||
                           left.kind == engine::kind::floating;
  const bool right_number = right.kind == engine::kind::integer ||
                            right.kind == engine::kind::floating;
  if (left_number && right_number) {
    if (left.kind == engine::kind::integer &&
        right.kind == engine::kind::integer) {
      return left.integer == right.integer;
    }
    if (left.kind == engine::kind::floating &&
        right.kind == engine::kind::floating) {
      return left.floating == right.floating;
    }
    if (left.kind == engine::kind::integer) {
      return int_equals_double(left.integer, right.floating);
    }
    return int_equals_double(right.integer, left.floating);
  }
  if (left.kind != right.kind) {
    return false;
  }
  switch (left.kind) {
    case engine::kind::null_value:
      return true;
    case engine::kind::boolean:
      return left.boolean == right.boolean;
    case engine::kind::string:
      return left.string == right.string;
    case engine::kind::array:
    case engine::kind::object:
      return false;
    case engine::kind::integer:
    case engine::kind::floating:
      return false;
  }
  return false;
}

struct equal_frame {
  const node* left = nullptr;
  const node* right = nullptr;
  std::size_t next = 0;
  bool object = false;
};

inline bool equal(const node& left_root, const node& right_root) {
  small_stack<equal_frame, 16> frames;
  const node* left = &left_root;
  const node* right = &right_root;
  for (;;) {
    if (left->kind == engine::kind::object &&
        right->kind == engine::kind::object) {
      if (left->object.size() != right->object.size()) {
        return false;
      }
      frames.push(equal_frame{left, right, 0, true});
    } else if (left->kind == engine::kind::array &&
               right->kind == engine::kind::array) {
      if (left->array.size() != right->array.size()) {
        return false;
      }
      frames.push(equal_frame{left, right, 0, false});
    } else if (!leaf_equal(*left, *right)) {
      return false;
    }

    bool descended = false;
    while (!frames.empty()) {
      equal_frame& frame = frames.top();
      if (frame.object) {
        if (frame.next >= frame.left->object.size()) {
          frames.pop();
          continue;
        }
        const node& entry = frame.left->object[frame.next++];
        const node* other = find_member(*frame.right, entry.key);
        if (other == nullptr) {
          return false;
        }
        left = &entry;
        right = other;
      } else {
        if (frame.next >= frame.left->array.size()) {
          frames.pop();
          continue;
        }
        const std::size_t index = frame.next++;
        left = &frame.left->array[index];
        right = &frame.right->array[index];
      }
      descended = true;
      break;
    }
    if (!descended) {
      return true;
    }
  }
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_patch_path_witness(
        decoded, reflect::sanitize::runtime::site_patch_path_token);
#endif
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

struct path_node {
  std::size_t parent = 0;
  std::string token;
};

// Append-only path table. Tasks store an index instead of copying the full
// pointer text at every level, keeping deep diff paths linear in total token
// bytes. The inline slots avoid heap allocation for small documents.
class path_arena {
 public:
  std::size_t add(std::size_t parent, std::string token) {
    path_node node{parent, std::move(token)};
    if (total_ < inline_capacity) {
      slots_[total_] = std::move(node);
      return ++total_;
    }
    overflow_.push_back(std::move(node));
    return ++total_;
  }

  const path_node& at(std::size_t id) const noexcept {
    const std::size_t index = id - 1;
    if (index < inline_capacity) {
      return slots_[index];
    }
    return overflow_[index - inline_capacity];
  }

 private:
  static constexpr std::size_t inline_capacity = 16;
  std::array<path_node, inline_capacity> slots_{};
  std::size_t total_ = 0;
  std::vector<path_node> overflow_;
};

inline std::string build_path(const path_arena& paths,
                              std::string_view root_path, std::size_t id) {
  std::size_t total = root_path.size();
  for (std::size_t current = id; current != 0;
       current = paths.at(current).parent) {
    total += 1 + paths.at(current).token.size();
  }
  std::string out;
  out.resize(total);
  std::copy(root_path.begin(), root_path.end(), out.begin());
  std::size_t position = total;
  for (std::size_t current = id; current != 0;
       current = paths.at(current).parent) {
    const std::string& token = paths.at(current).token;
    position -= token.size();
    std::copy(token.begin(), token.end(),
              out.begin() + static_cast<std::ptrdiff_t>(position));
    --position;
    out[position] = '/';
  }
  return out;
}

inline std::uint32_t emit_operation(engine::builder& out, const char* name,
                                    const std::string& path,
                                    const node* value) {
  std::vector<engine::builder::object_entry> members;
  members.reserve(value == nullptr ? 2 : 3);
  members.push_back(engine::builder::object_entry{"op", out.make_string(name)});
  members.push_back(
      engine::builder::object_entry{"path", out.make_string(path)});
  if (value != nullptr) {
    members.push_back(
        engine::builder::object_entry{"value", emit_node(out, *value)});
  }
  return out.make_object(std::move(members));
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
  std::size_t path_id = 0;
};

inline void diff_nodes(const node& left_root, const node& right_root,
                       const std::string& root_path, engine::builder& out,
                       std::vector<std::uint32_t>& operation_ids) {
  if (equal(left_root, right_root)) {
    return;
  }
  path_arena paths;
  small_stack<diff_task, 8> stack;
  stack.push(diff_task{diff_task_kind::compare, &left_root, &right_root, 0});
  while (!stack.empty()) {
    const diff_task task = stack.top();
    stack.pop();
    if (task.kind == diff_task_kind::emit_remove) {
      operation_ids.push_back(emit_operation(
          out, "remove", build_path(paths, root_path, task.path_id), nullptr));
      continue;
    }
    if (task.kind == diff_task_kind::emit_add) {
      operation_ids.push_back(emit_operation(
          out, "add", build_path(paths, root_path, task.path_id), task.right));
      continue;
    }
    if (task.kind == diff_task_kind::emit_replace) {
      operation_ids.push_back(emit_operation(
          out, "replace", build_path(paths, root_path, task.path_id),
          task.right));
      continue;
    }
    const node& left = *task.left;
    const node& right = *task.right;
    if (left.kind == engine::kind::object &&
        right.kind == engine::kind::object) {
      // Push right-only adds first so left-side work executes before them.
      for (std::size_t i = right.object.size(); i-- > 0;) {
        const node& entry = right.object[i];
        if (find_member(left, entry.key) == nullptr) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(diff_task{diff_task_kind::emit_add, nullptr, &entry, id});
        }
      }
      for (std::size_t i = left.object.size(); i-- > 0;) {
        const node& entry = left.object[i];
        const node* other = find_member(right, entry.key);
        if (other == nullptr) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(
              diff_task{diff_task_kind::emit_remove, nullptr, nullptr, id});
          continue;
        }
        const bool left_container = entry.kind == engine::kind::array ||
                                    entry.kind == engine::kind::object;
        const bool right_container = other->kind == engine::kind::array ||
                                     other->kind == engine::kind::object;
        if (left_container && right_container &&
            entry.kind == other->kind) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(
              diff_task{diff_task_kind::compare, &entry, other, id});
        } else if (!leaf_equal(entry, *other)) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(
              diff_task{diff_task_kind::emit_replace, nullptr, other, id});
        }
      }
      continue;
    }
    if (left.kind == engine::kind::array &&
        right.kind == engine::kind::array) {
      const std::size_t common =
          left.array.size() < right.array.size() ? left.array.size()
                                                 : right.array.size();
      if (right.array.size() > common) {
        const std::size_t add_path_id =
            paths.add(task.path_id, std::string{"-"});
        for (std::size_t i = right.array.size(); i-- > common;) {
          stack.push(diff_task{diff_task_kind::emit_add, nullptr,
                               &right.array[i], add_path_id});
        }
      }
      for (std::size_t i = common; i < left.array.size(); ++i) {
        const std::size_t id = paths.add(task.path_id, std::to_string(i));
        stack.push(
            diff_task{diff_task_kind::emit_remove, nullptr, nullptr, id});
      }
      for (std::size_t i = common; i-- > 0;) {
        const node& left_child = left.array[i];
        const node& right_child = right.array[i];
        const bool left_container = left_child.kind == engine::kind::array ||
                                    left_child.kind == engine::kind::object;
        const bool right_container = right_child.kind == engine::kind::array ||
                                     right_child.kind == engine::kind::object;
        if (left_container && right_container &&
            left_child.kind == right_child.kind) {
          const std::size_t id =
              paths.add(task.path_id, std::to_string(i));
          stack.push(diff_task{diff_task_kind::compare, &left_child,
                               &right_child, id});
        } else if (!leaf_equal(left_child, right_child)) {
          const std::size_t id =
              paths.add(task.path_id, std::to_string(i));
          stack.push(diff_task{diff_task_kind::emit_replace, nullptr,
                               &right_child, id});
        }
      }
      continue;
    }
    if (!leaf_equal(left, right)) {
      operation_ids.push_back(emit_operation(
          out, "replace", build_path(paths, root_path, task.path_id), &right));
    }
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
  engine::builder out;
  std::vector<std::uint32_t> operation_ids;
  detail::diff_nodes(left_node, right_node, std::string{}, out, operation_ids);
  return out.finish(out.make_array(std::move(operation_ids)));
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
