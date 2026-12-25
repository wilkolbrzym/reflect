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
  // String bytes stay owned by the source document; converted patch nodes
  // never outlive the documents they were read from.
  std::string_view string;
  std::string key;
  // Arrays hold element nodes and objects hold member nodes whose key field
  // is set. A node is never both container kinds, so one vector serves both.
  std::vector<node> children;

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
inline void copy_children(const std::vector<node>& source,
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
    if (!source_child.children.empty()) {
      target_child.children.reserve(source_child.children.size());
      stack.push(
          copy_frame{&source_child.children, &target_child.children, 0});
    }
  }
}

inline node::node(const node& other)
    : node(other, node_shallow_copy_tag{}) {
  copy_children(other.children, children);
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
  for (const node& child : root.children) {
    if (!child.children.empty()) {
      return false;
    }
  }
  return true;
}

// Tears down nested node ownership with an explicit pending-vector stack.
// Leaf children are left to the member vector destructors, which only recurse
// one bounded frame because the leaf node destructor returns immediately.
inline void destroy_nested_nodes(node& root) noexcept {
  if (root.children.empty() || children_are_leaves(root)) {
    return;
  }
  small_stack<std::vector<node>, 8> pending;
  pending.push(std::move(root.children));
  while (!pending.empty()) {
    std::vector<node> children = std::move(pending.top());
    pending.pop();
    for (node& child : children) {
      if (!child.children.empty()) {
        pending.push(std::move(child.children));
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
      out.string = input.as_string();
      return false;
    case engine::kind::array:
    case engine::kind::object:
      out.children.reserve(input.size());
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
      std::size_t member_index = top.target->children.size();
      bool found_member = false;
      if (top.use_index) {
        const auto found = top.index_by_key.find(key_view);
        if (found != top.index_by_key.end()) {
          member_index = found->second;
          found_member = true;
        }
      } else {
        for (std::size_t position = 0; position < top.target->children.size();
             ++position) {
          if (top.target->children[position].key == key_view) {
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
        node& member = top.target->children[member_index];
        set_member_value(member, std::move(child));
        child_target = &member;
        if (child_is_container) {
          push_convert_frame(stack, child_source, child_target);
        }
        continue;
      }
      node& added = top.target->children.emplace_back();
      added.key.clear();
      if (!key_view.empty()) {
        added.key.assign(key_view.data(), key_view.size());
      }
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
    node& added = top.target->children.emplace_back();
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

template <class T, std::size_t Inline>
class small_list {
 public:
  void reserve(std::size_t count) {
    if (count > Inline) {
      overflow_.reserve(count);
    }
  }

  void push(T value) {
    if (overflow_.empty() && count_ < Inline) {
      inline_[count_++] = value;
      return;
    }
    if (overflow_.empty()) {
      overflow_.reserve(Inline * 2);
      for (std::size_t index = 0; index < count_; ++index) {
        overflow_.push_back(inline_[index]);
      }
    }
    overflow_.push_back(value);
    ++count_;
  }

  T& operator[](std::size_t index) noexcept {
    return overflow_.empty() ? inline_[index] : overflow_[index];
  }
  const T& operator[](std::size_t index) const noexcept {
    return overflow_.empty() ? inline_[index] : overflow_[index];
  }

  const T* data() const noexcept {
    return overflow_.empty() ? inline_.data() : overflow_.data();
  }
  std::size_t size() const noexcept { return count_; }

 private:
  std::array<T, Inline> inline_{};
  std::vector<T> overflow_;
  std::size_t count_ = 0;
};

struct canonical_member {
  std::string_view key;
  engine::value value;
};

// Canonical view of an engine object: unique keys in first-occurrence order,
// each paired with the value of the key's last occurrence. Matches the
// canonicalization performed when converting documents to patch nodes.
class canonical_object_view {
 public:
  static constexpr std::size_t inline_capacity = 16;

  canonical_object_view() = default;
  explicit canonical_object_view(engine::value object) { build(object); }

  void build(engine::value object) {
    const std::size_t count = object.size();
    const bool use_index = count > kIndexedObjectThreshold;
    if (use_index) {
      index_.emplace();
      index_->reserve(count);
    }
    for (std::size_t position = 0; position < count; ++position) {
      const std::string_view key = object.key_at(position);
      const engine::value value = object[position];
      if (use_index) {
        const auto inserted =
            index_->try_emplace(key, members_.size());
        if (inserted.second) {
          members_.push(canonical_member{key, value});
        } else {
          members_[inserted.first->second].value = value;
        }
        continue;
      }
      bool found = false;
      for (std::size_t existing = 0; existing < members_.size();
           ++existing) {
        if (members_[existing].key == key) {
          members_[existing].value = value;
          found = true;
          break;
        }
      }
      if (!found) {
        members_.push(canonical_member{key, value});
      }
    }
  }

  std::size_t size() const noexcept { return members_.size(); }

  const canonical_member& operator[](std::size_t index) const noexcept {
    return members_[index];
  }

  const canonical_member* find(std::string_view key) const {
    if (index_) {
      const auto found = index_->find(key);
      if (found == index_->end()) {
        return nullptr;
      }
      return &members_[found->second];
    }
    for (std::size_t position = 0; position < members_.size(); ++position) {
      if (members_[position].key == key) {
        return &members_[position];
      }
    }
    return nullptr;
  }

 private:
  small_list<canonical_member, inline_capacity> members_;
  std::optional<std::unordered_map<std::string_view, std::size_t>> index_;
};

inline bool is_container_value(engine::value input) noexcept {
  const engine::kind kind = input.type();
  return kind == engine::kind::array || kind == engine::kind::object;
}

struct emit_frame {
  const node* source = nullptr;
  std::size_t next = 0;
  small_list<std::uint32_t, 4> elements;
  small_list<engine::builder::object_entry, 8> members;
};

inline void push_emit_frame(small_stack<emit_frame, 8>& stack,
                            const node* source) {
  emit_frame frame;
  frame.source = source;
  if (source->kind == engine::kind::array) {
    frame.elements.reserve(source->children.size());
  } else {
    frame.members.reserve(source->children.size());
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
    const std::size_t count = source->children.size();
    if (top.next < count) {
      const std::size_t index = top.next++;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_patch_frame_next_witness(
          count, top.next, reflect::sanitize::runtime::site_patch_emit_next);
#endif
      const node* child = &source->children[index];
      if (child->kind == engine::kind::array ||
          child->kind == engine::kind::object) {
        push_emit_frame(stack, child);
      } else {
        const std::uint32_t id = emit_scalar_node(out, *child);
        if (source->kind == engine::kind::array) {
          top.elements.push(id);
        } else {
          top.members.push(engine::builder::object_entry{child->key, id});
        }
      }
      continue;
    }
    std::uint32_t id = 0;
    const engine::kind container_kind = source->kind;
    if (container_kind == engine::kind::array) {
      id = out.make_array_from(top.elements.data(), top.elements.size());
    } else {
      id = out.make_object_from(top.members.data(), top.members.size());
    }
    const node* completed = top.source;
    stack.pop();
    if (stack.empty()) {
      root = id;
    } else {
      emit_frame& parent = stack.top();
      if (parent.source->kind == engine::kind::array) {
        parent.elements.push(id);
      } else {
        parent.members.push(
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

inline std::uint32_t emit_value_scalar(engine::builder& out,
                                       engine::value input) {
  switch (input.type()) {
    case engine::kind::null_value:
      return out.make_null();
    case engine::kind::boolean:
      return out.make_bool(input.as_bool());
    case engine::kind::integer:
      return out.make_int64(input.as_int64());
    case engine::kind::floating:
      return out.make_double(input.as_double());
    case engine::kind::string:
      return out.make_string(input.as_string());
    case engine::kind::array:
    case engine::kind::object:
      return out.make_null();
  }
  return out.make_null();
}

struct value_emit_frame {
  engine::value source;
  std::string_view key;
  std::size_t next = 0;
  small_list<std::uint32_t, 4> elements;
  small_list<engine::builder::object_entry, 8> members;
  canonical_object_view object;
};

inline void push_value_emit_frame(small_stack<value_emit_frame, 8>& stack,
                                  engine::value source,
                                  std::string_view key) {
  value_emit_frame frame;
  frame.source = source;
  frame.key = key;
  if (source.type() == engine::kind::array) {
    frame.elements.reserve(source.size());
  } else {
    frame.object.build(source);
    frame.members.reserve(frame.object.size());
  }
  stack.push(std::move(frame));
}

inline std::uint32_t emit_value(engine::builder& out, engine::value input) {
  if (!is_container_value(input)) {
    return emit_value_scalar(out, input);
  }
  small_stack<value_emit_frame, 8> stack;
  push_value_emit_frame(stack, input, {});
  std::uint32_t root = 0;
  while (!stack.empty()) {
    value_emit_frame& top = stack.top();
    const engine::kind source_kind = top.source.type();
    const std::size_t count = source_kind == engine::kind::array
                                  ? top.source.size()
                                  : top.object.size();
    if (top.next < count) {
      const std::size_t index = top.next++;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_patch_frame_next_witness(
          count, top.next, reflect::sanitize::runtime::site_patch_emit_next);
#endif
      engine::value child;
      std::string_view key;
      if (source_kind == engine::kind::array) {
        child = top.source[index];
      } else {
        const canonical_member& member = top.object[index];
        key = member.key;
        child = member.value;
      }
      if (is_container_value(child)) {
        push_value_emit_frame(stack, child, key);
      } else {
        const std::uint32_t id = emit_value_scalar(out, child);
        if (source_kind == engine::kind::array) {
          top.elements.push(id);
        } else {
          top.members.push(engine::builder::object_entry{key, id});
        }
      }
      continue;
    }
    const std::uint32_t id =
        source_kind == engine::kind::array
            ? out.make_array_from(top.elements.data(), top.elements.size())
            : out.make_object_from(top.members.data(), top.members.size());
    const std::string_view completed_key = top.key;
    stack.pop();
    if (stack.empty()) {
      root = id;
    } else {
      value_emit_frame& parent = stack.top();
      if (parent.source.type() == engine::kind::array) {
        parent.elements.push(id);
      } else {
        parent.members.push(
            engine::builder::object_entry{completed_key, id});
      }
    }
  }
  return root;
}

inline const node* find_member(const node& object, std::string_view key) {
  if (object.kind != engine::kind::object) {
    return nullptr;
  }
  for (const node& entry : object.children) {
    if (entry.key == key) {
      return &entry;
    }
  }
  return nullptr;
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
      if (left->children.size() != right->children.size()) {
        return false;
      }
      frames.push(equal_frame{left, right, 0, true});
    } else if (left->kind == engine::kind::array &&
               right->kind == engine::kind::array) {
      if (left->children.size() != right->children.size()) {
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
        if (frame.next >= frame.left->children.size()) {
          frames.pop();
          continue;
        }
        const node& entry = frame.left->children[frame.next++];
        const node* other = find_member(*frame.right, entry.key);
        if (other == nullptr) {
          return false;
        }
        left = &entry;
        right = other;
      } else {
        if (frame.next >= frame.left->children.size()) {
          frames.pop();
          continue;
        }
        const std::size_t index = frame.next++;
        left = &frame.left->children[index];
        right = &frame.right->children[index];
      }
      descended = true;
      break;
    }
    if (!descended) {
      return true;
    }
  }
}

inline bool value_leaf_equal(engine::value left,
                             engine::value right) noexcept {
  const engine::kind left_kind = left.type();
  const engine::kind right_kind = right.type();
  const bool left_number = left_kind == engine::kind::integer ||
                           left_kind == engine::kind::floating;
  const bool right_number = right_kind == engine::kind::integer ||
                            right_kind == engine::kind::floating;
  if (left_number && right_number) {
    if (left_kind == engine::kind::integer &&
        right_kind == engine::kind::integer) {
      return left.as_int64() == right.as_int64();
    }
    if (left_kind == engine::kind::floating &&
        right_kind == engine::kind::floating) {
      return left.as_double() == right.as_double();
    }
    if (left_kind == engine::kind::integer) {
      return int_equals_double(left.as_int64(), right.as_double());
    }
    return int_equals_double(right.as_int64(), left.as_double());
  }
  if (left_kind != right_kind) {
    return false;
  }
  switch (left_kind) {
    case engine::kind::null_value:
      return true;
    case engine::kind::boolean:
      return left.as_bool() == right.as_bool();
    case engine::kind::string:
      return left.as_string() == right.as_string();
    case engine::kind::array:
    case engine::kind::object:
      return false;
    case engine::kind::integer:
    case engine::kind::floating:
      return false;
  }
  return false;
}

struct value_equal_frame {
  engine::value left;
  engine::value right;
  std::size_t next = 0;
  bool object = false;
  canonical_object_view left_object;
  canonical_object_view right_object;
};

inline bool equal_values(engine::value left_root, engine::value right_root) {
  small_stack<value_equal_frame, 16> frames;
  engine::value left = left_root;
  engine::value right = right_root;
  for (;;) {
    const engine::kind left_kind = left.type();
    const engine::kind right_kind = right.type();
    if (left_kind == engine::kind::object &&
        right_kind == engine::kind::object) {
      value_equal_frame frame;
      frame.left = left;
      frame.right = right;
      frame.object = true;
      frame.left_object.build(left);
      frame.right_object.build(right);
      if (frame.left_object.size() != frame.right_object.size()) {
        return false;
      }
      frames.push(std::move(frame));
    } else if (left_kind == engine::kind::array &&
               right_kind == engine::kind::array) {
      if (left.size() != right.size()) {
        return false;
      }
      value_equal_frame frame;
      frame.left = left;
      frame.right = right;
      frames.push(std::move(frame));
    } else if (!value_leaf_equal(left, right)) {
      return false;
    }

    bool descended = false;
    while (!frames.empty()) {
      value_equal_frame& frame = frames.top();
      if (frame.object) {
        if (frame.next >= frame.left_object.size()) {
          frames.pop();
          continue;
        }
        const canonical_member& entry = frame.left_object[frame.next++];
        const canonical_member* other = frame.right_object.find(entry.key);
        if (other == nullptr) {
          return false;
        }
        left = entry.value;
        right = other->value;
      } else {
        if (frame.next >= frame.left.size()) {
          frames.pop();
          continue;
        }
        const std::size_t index = frame.next++;
        left = frame.left[index];
        right = frame.right[index];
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
  if (out.capacity() < raw.size()) {
    out.reserve(raw.size());
  }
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
  out.text.assign(raw);
  if (raw.empty()) {
    out.tokens.clear();
    return std::nullopt;
  }
  if (raw.front() != '/') {
    out.tokens.clear();
    return parse_failure(engine::error_code::invalid_pointer,
                         "pointer must start with '/'", std::string{raw});
  }
  std::size_t slashes = 0;
  for (const char character : raw) {
    if (character == '/') {
      ++slashes;
    }
  }
  if (out.tokens.capacity() < slashes) {
    out.tokens.reserve(slashes);
  }
  std::size_t token_count = 0;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = raw.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? raw.size() : slash;
    if (token_count == out.tokens.size()) {
      out.tokens.emplace_back();
    } else {
      out.tokens[token_count].clear();
    }
    std::string& token = out.tokens[token_count];
    if (!decode_token(raw.substr(position, end - position), token)) {
      out.tokens.resize(token_count);
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid pointer escape", std::string{raw});
    }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_patch_path_witness(
        token, reflect::sanitize::runtime::site_patch_path_token);
#endif
    ++token_count;
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  out.tokens.resize(token_count);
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
      if (index >= current->children.size()) {
        return failure(engine::error_code::out_of_range,
                       "array index out of range", path.text);
      }
      current = &current->children[index];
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
      for (auto& entry : current->children) {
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
      if (index >= current->children.size()) {
        return failure(engine::error_code::out_of_range,
                       "array index out of range", path.text);
      }
      current = &current->children[index];
    } else {
      return failure(engine::error_code::type_mismatch,
                     "pointer step into scalar value", path.text);
    }
  }
  return current;
}

inline std::optional<engine::error> add_at(node& root, const pointer& path,
                                           node value) {
  if (path.tokens.empty()) {
    root = std::move(value);
    return std::nullopt;
  }
  engine::result<node*> parent_result = resolve_parent(root, path);
  if (!parent_result) {
    return std::move(parent_result.error());
  }
  node& parent = **parent_result;
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    for (node& entry : parent.children) {
      if (entry.key == token) {
        set_member_value(entry, std::move(value));
        return std::nullopt;
      }
    }
    value.key = token;
    parent.children.push_back(std::move(value));
    return std::nullopt;
  }
  if (parent.kind == engine::kind::array) {
    if (token == "-") {
      parent.children.push_back(std::move(value));
      return std::nullopt;
    }
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid array index in pointer", path.text);
    }
    if (index > parent.children.size()) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    parent.children.insert(parent.children.begin() +
                               static_cast<std::ptrdiff_t>(index),
                           std::move(value));
    return std::nullopt;
  }
  return parse_failure(engine::error_code::type_mismatch,
                       "pointer step into scalar value", path.text);
}

inline std::optional<engine::error> replace_at(node& root, const pointer& path,
                                               node value) {
  if (path.tokens.empty()) {
    root = std::move(value);
    return std::nullopt;
  }
  engine::result<node*> parent_result = resolve_parent(root, path);
  if (!parent_result) {
    return std::move(parent_result.error());
  }
  node& parent = **parent_result;
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    for (node& entry : parent.children) {
      if (entry.key == token) {
        set_member_value(entry, std::move(value));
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
    if (index >= parent.children.size()) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    parent.children[index] = std::move(value);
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
    for (std::size_t index = 0; index < parent.children.size(); ++index) {
      if (parent.children[index].key == token) {
        node removed = std::move(parent.children[index]);
        removed.key.clear();
        parent.children.erase(parent.children.begin() +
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
    if (index >= parent.children.size()) {
      return failure(engine::error_code::out_of_range,
                     "array index out of range", path.text);
    }
    node removed = std::move(parent.children[index]);
    parent.children.erase(parent.children.begin() +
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

inline void build_path(const path_arena& paths, std::string_view root_path,
                       std::size_t id, std::string& out) {
  std::size_t total = root_path.size();
  for (std::size_t current = id; current != 0;
       current = paths.at(current).parent) {
    total += 1 + paths.at(current).token.size();
  }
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
}

enum class diff_operation_name : std::uint8_t {
  add,
  remove,
  replace,
};

struct text_range {
  std::uint32_t offset = 0;
  std::uint32_t length = 0;
};

class diff_emitter {
 public:
  explicit diff_emitter(engine::builder& out) : out_(out) {
    op_key_ = append("op");
    path_key_ = append("path");
    value_key_ = append("value");
    add_name_ = append("add");
    remove_name_ = append("remove");
    replace_name_ = append("replace");
  }

  std::uint32_t emit(diff_operation_name name, std::string_view path) {
    return emit(name, path, nullptr);
  }

  std::uint32_t emit(diff_operation_name name, std::string_view path,
                     engine::value value) {
    return emit(name, path, &value);
  }

 private:
  std::uint32_t emit(diff_operation_name name, std::string_view path,
                     const engine::value* value) {
    const text_range op_name = name_range(name);
    std::array<engine::builder::range_entry, 3> members{};
    members[0] = engine::builder::range_entry{
        op_key_.offset, op_key_.length,
        out_.make_string_range(op_name.offset, op_name.length)};
    members[1] = engine::builder::range_entry{
        path_key_.offset, path_key_.length, out_.make_string(path)};
    std::size_t count = 2;
    if (value != nullptr) {
      members[2] = engine::builder::range_entry{
          value_key_.offset, value_key_.length, emit_value(out_, *value)};
      count = 3;
    }
    return out_.make_object_from_ranges(members.data(), count);
  }

  text_range append(std::string_view text) {
    return text_range{out_.append_text(text),
                      static_cast<std::uint32_t>(text.size())};
  }

  text_range name_range(diff_operation_name name) const noexcept {
    switch (name) {
      case diff_operation_name::add:
        return add_name_;
      case diff_operation_name::remove:
        return remove_name_;
      case diff_operation_name::replace:
        return replace_name_;
    }
    return add_name_;
  }

  engine::builder& out_;
  text_range op_key_;
  text_range path_key_;
  text_range value_key_;
  text_range add_name_;
  text_range remove_name_;
  text_range replace_name_;
};

enum class diff_task_kind : std::uint8_t {
  compare,
  emit_remove,
  emit_add,
  emit_replace,
};

struct diff_task {
  diff_task_kind kind = diff_task_kind::compare;
  engine::value left;
  engine::value right;
  std::size_t path_id = 0;
};

inline void diff_values(engine::value left_root, engine::value right_root,
                        std::string_view root_path, engine::builder& out,
                        std::vector<std::uint32_t>& operation_ids) {
  if (equal_values(left_root, right_root)) {
    return;
  }
  path_arena paths;
  std::string path_buffer;
  diff_emitter emitter{out};
  small_stack<diff_task, 8> stack;
  stack.push(diff_task{diff_task_kind::compare, left_root, right_root, 0});
  while (!stack.empty()) {
    const diff_task task = stack.top();
    stack.pop();
    if (task.kind == diff_task_kind::emit_remove) {
      build_path(paths, root_path, task.path_id, path_buffer);
      operation_ids.push_back(emitter.emit(diff_operation_name::remove,
                                           path_buffer));
      continue;
    }
    if (task.kind == diff_task_kind::emit_add) {
      build_path(paths, root_path, task.path_id, path_buffer);
      operation_ids.push_back(emitter.emit(diff_operation_name::add,
                                           path_buffer, task.right));
      continue;
    }
    if (task.kind == diff_task_kind::emit_replace) {
      build_path(paths, root_path, task.path_id, path_buffer);
      operation_ids.push_back(emitter.emit(diff_operation_name::replace,
                                           path_buffer, task.right));
      continue;
    }
    const engine::kind left_kind = task.left.type();
    const engine::kind right_kind = task.right.type();
    if (left_kind == engine::kind::object &&
        right_kind == engine::kind::object) {
      const canonical_object_view left_object{task.left};
      const canonical_object_view right_object{task.right};
      // Push right-only adds first so left-side work executes before them.
      for (std::size_t i = right_object.size(); i-- > 0;) {
        const canonical_member& entry = right_object[i];
        if (left_object.find(entry.key) == nullptr) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(
              diff_task{diff_task_kind::emit_add, {}, entry.value, id});
        }
      }
      for (std::size_t i = left_object.size(); i-- > 0;) {
        const canonical_member& entry = left_object[i];
        const canonical_member* other = right_object.find(entry.key);
        if (other == nullptr) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(
              diff_task{diff_task_kind::emit_remove, {}, {}, id});
          continue;
        }
        const bool left_container = is_container_value(entry.value);
        const bool right_container = is_container_value(other->value);
        if (left_container && right_container &&
            entry.value.type() == other->value.type()) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(diff_task{diff_task_kind::compare, entry.value,
                               other->value, id});
        } else if (!value_leaf_equal(entry.value, other->value)) {
          const std::size_t id =
              paths.add(task.path_id, escape_token(entry.key));
          stack.push(diff_task{diff_task_kind::emit_replace, {},
                               other->value, id});
        }
      }
      continue;
    }
    if (left_kind == engine::kind::array &&
        right_kind == engine::kind::array) {
      const std::size_t left_size = task.left.size();
      const std::size_t right_size = task.right.size();
      const std::size_t common =
          left_size < right_size ? left_size : right_size;
      if (right_size > common) {
        const std::size_t add_path_id =
            paths.add(task.path_id, std::string{"-"});
        for (std::size_t i = right_size; i-- > common;) {
          stack.push(diff_task{diff_task_kind::emit_add, {},
                               task.right[i], add_path_id});
        }
      }
      for (std::size_t i = common; i < left_size; ++i) {
        const std::size_t id = paths.add(task.path_id, std::to_string(i));
        stack.push(diff_task{diff_task_kind::emit_remove, {}, {}, id});
      }
      for (std::size_t i = common; i-- > 0;) {
        const engine::value left_child = task.left[i];
        const engine::value right_child = task.right[i];
        const bool left_container = is_container_value(left_child);
        const bool right_container = is_container_value(right_child);
        if (left_container && right_container &&
            left_child.type() == right_child.type()) {
          const std::size_t id =
              paths.add(task.path_id, std::to_string(i));
          stack.push(diff_task{diff_task_kind::compare, left_child,
                               right_child, id});
        } else if (!value_leaf_equal(left_child, right_child)) {
          const std::size_t id =
              paths.add(task.path_id, std::to_string(i));
          stack.push(diff_task{diff_task_kind::emit_replace, {},
                               right_child, id});
        }
      }
      continue;
    }
    if (!value_leaf_equal(task.left, task.right)) {
      build_path(paths, root_path, task.path_id, path_buffer);
      operation_ids.push_back(emitter.emit(diff_operation_name::replace,
                                           path_buffer, task.right));
    }
  }
}

enum class patch_operation : std::uint8_t {
  add,
  remove,
  replace,
  test,
  move,
  copy,
  unknown,
};

inline patch_operation classify_operation(std::string_view name) noexcept {
  if (name == "add") {
    return patch_operation::add;
  }
  if (name == "remove") {
    return patch_operation::remove;
  }
  if (name == "replace") {
    return patch_operation::replace;
  }
  if (name == "test") {
    return patch_operation::test;
  }
  if (name == "move") {
    return patch_operation::move;
  }
  if (name == "copy") {
    return patch_operation::copy;
  }
  return patch_operation::unknown;
}

inline std::unexpected<engine::error> operation_failure(
    engine::error_code code, std::string message,
    std::size_t operation_index) {
  std::string path = "/";
  path += std::to_string(operation_index);
  return failure(code, std::move(message), std::move(path));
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
  detail::pointer path;
  detail::pointer from;
  const std::size_t operation_count = patch_root.size();
  for (std::size_t index = 0; index < operation_count; ++index) {
    const engine::value operation = patch_root[index];
    if (!operation.is_object()) {
      return detail::operation_failure(
          engine::error_code::type_mismatch,
          "operation must be an object", index);
    }
    std::optional<engine::value> op_member;
    std::optional<engine::value> path_member;
    std::optional<engine::value> value_member;
    std::optional<engine::value> from_member;
    const std::size_t member_count = operation.size();
    for (std::size_t member_index = 0; member_index < member_count;
         ++member_index) {
      const std::string_view member_name = operation.key_at(member_index);
      if (member_name == "op") {
        op_member = operation[member_index];
      } else if (member_name == "path") {
        path_member = operation[member_index];
      } else if (member_name == "value") {
        value_member = operation[member_index];
      } else if (member_name == "from") {
        from_member = operation[member_index];
      }
    }
    if (!op_member.has_value()) {
      return detail::operation_failure(engine::error_code::missing_key,
                                       "missing op", index);
    }
    if (!op_member->is_string()) {
      return detail::operation_failure(engine::error_code::type_mismatch,
                                       "op must be a string", index);
    }
    if (!path_member.has_value()) {
      return detail::operation_failure(engine::error_code::missing_key,
                                       "missing path", index);
    }
    if (!path_member->is_string()) {
      return detail::operation_failure(engine::error_code::type_mismatch,
                                       "path must be a string", index);
    }
    const std::string_view op_name = op_member->as_string();
    const std::string_view path_text = path_member->as_string();
    const detail::patch_operation kind =
        detail::classify_operation(op_name);
    if (kind == detail::patch_operation::unknown) {
      return detail::operation_failure(
          engine::error_code::syntax,
          "unknown patch operation '" + std::string{op_name} + "'", index);
    }
    const bool needs_value = kind == detail::patch_operation::add ||
                             kind == detail::patch_operation::replace ||
                             kind == detail::patch_operation::test;
    const bool needs_from = kind == detail::patch_operation::move ||
                            kind == detail::patch_operation::copy;
    if (needs_value && !value_member.has_value()) {
      return detail::operation_failure(engine::error_code::missing_key,
                                       "missing value", index);
    }
    if (needs_from) {
      if (!from_member.has_value()) {
        return detail::operation_failure(engine::error_code::missing_key,
                                         "missing from", index);
      }
      if (!from_member->is_string()) {
        return detail::operation_failure(engine::error_code::type_mismatch,
                                         "from must be a string", index);
      }
    }
    if (const auto error = detail::parse_pointer(path_text, path)) {
      return std::unexpected<engine::error>{std::move(*error)};
    }
    if (needs_from) {
      if (const auto error =
              detail::parse_pointer(from_member->as_string(), from)) {
        return std::unexpected<engine::error>{std::move(*error)};
      }
    }
    switch (kind) {
      case detail::patch_operation::add: {
        detail::node value = detail::from_value(*value_member);
        if (auto error = detail::add_at(result, path, std::move(value))) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::remove: {
        engine::result<detail::node> removed =
            detail::remove_at(result, path);
        if (!removed) {
          return std::unexpected<engine::error>{std::move(removed.error())};
        }
        break;
      }
      case detail::patch_operation::replace: {
        detail::node value = detail::from_value(*value_member);
        if (auto error =
                detail::replace_at(result, path, std::move(value))) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::test: {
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
        break;
      }
      case detail::patch_operation::move: {
        if (from.tokens == path.tokens) {
          engine::result<const detail::node*> found =
              detail::resolve(result, from);
          if (!found) {
            return std::unexpected<engine::error>{std::move(found.error())};
          }
          break;
        }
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
        if (auto error =
                detail::add_at(result, path, std::move(*removed))) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::copy:
      case detail::patch_operation::unknown: {
        engine::result<const detail::node*> found =
            detail::resolve(result, from);
        if (!found) {
          return std::unexpected<engine::error>{std::move(found.error())};
        }
        detail::node copied = **found;
        if (auto error =
                detail::add_at(result, path, std::move(copied))) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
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
  engine::builder out;
  std::vector<std::uint32_t> operation_ids;
  detail::diff_values(left.root(), right.root(), std::string_view{}, out,
                      operation_ids);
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
