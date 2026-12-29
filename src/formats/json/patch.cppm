module;

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#define REFLECT_ALWAYS_INLINE [[gnu::always_inline]] inline
#define REFLECT_COLD [[gnu::cold]]
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#define REFLECT_ALWAYS_INLINE __forceinline
#define REFLECT_COLD
#else
#define REFLECT_NOINLINE
#define REFLECT_ALWAYS_INLINE inline
#define REFLECT_COLD
#endif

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

inline constexpr std::size_t kIndexedObjectThreshold = 16;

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

  REFLECT_ALWAYS_INLINE void build(engine::value object) {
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

  REFLECT_ALWAYS_INLINE std::size_t size() const noexcept {
    return members_.size();
  }

  REFLECT_ALWAYS_INLINE const canonical_member& operator[](
      std::size_t index) const noexcept {
    return members_[index];
  }

  REFLECT_ALWAYS_INLINE const canonical_member* find(
      std::string_view key) const {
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

REFLECT_ALWAYS_INLINE bool is_container_value(
    engine::value input) noexcept {
  const engine::kind kind = input.type();
  return kind == engine::kind::array || kind == engine::kind::object;
}

REFLECT_ALWAYS_INLINE std::uint32_t emit_value_scalar(
    engine::builder& out,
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

REFLECT_ALWAYS_INLINE std::uint32_t emit_value(
    engine::builder& out, engine::value input) {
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

REFLECT_ALWAYS_INLINE bool value_leaf_equal(
    engine::value left,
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

// Mutable working document used by apply_patch. Everything is stored in an
// engine::builder (the final document storage) plus a compact per-node table
// of kinds, scalar payloads, and container ranges. Operations mutate or
// rebuild only the containers on the affected path, so applying a patch does
// not convert the whole target document into a second node tree. Arrays that
// are edited are copied once into a mutable slot range and finalized into the
// builder as a single replacement node, avoiding a full element range copy on
// every add/remove/replace.
struct direct_node {
  engine::kind kind = engine::kind::null_value;
  bool boolean = false;
  bool mutable_array = false;
  bool mutable_object = false;
  bool dirty = false;
  std::uint32_t offset = 0;
  std::uint32_t length = 0;
  std::uint32_t capacity = 0;
  std::int64_t integer = 0;
  double floating = 0.0;
};

struct direct_member {
  std::uint32_t key_offset = 0;
  std::uint32_t key_length = 0;
  std::uint32_t value = 0;
};

struct direct_path_step {
  std::uint32_t node_id = 0;
  std::uint32_t child_index = 0;
};

using direct_path_chain = small_list<direct_path_step, 16>;

struct direct_document {
  engine::builder builder;
  std::vector<direct_node> nodes;
  std::vector<std::uint32_t> array_slots;
  std::vector<direct_member> member_slots;
  std::uint32_t root = 0;
  bool has_mutable_arrays = false;
  bool has_mutable_objects = false;

  direct_document() { nodes.emplace_back(); }

  void record(std::uint32_t id, direct_node meta) {
    if (static_cast<std::size_t>(id) >= nodes.size()) {
      nodes.resize(static_cast<std::size_t>(id) + 1);
    }
    nodes[id] = meta;
  }

  const direct_node& node(std::uint32_t id) const noexcept {
    return nodes[id];
  }

  std::uint32_t make_null() {
    const std::uint32_t id = builder.make_null();
    direct_node meta;
    meta.kind = engine::kind::null_value;
    record(id, meta);
    return id;
  }

  std::uint32_t make_bool(bool value) {
    const std::uint32_t id = builder.make_bool(value);
    direct_node meta;
    meta.kind = engine::kind::boolean;
    meta.boolean = value;
    record(id, meta);
    return id;
  }

  std::uint32_t make_int64(std::int64_t value) {
    const std::uint32_t id = builder.make_int64(value);
    direct_node meta;
    meta.kind = engine::kind::integer;
    meta.integer = value;
    record(id, meta);
    return id;
  }

  std::uint32_t make_double(double value) {
    const std::uint32_t id = builder.make_double(value);
    direct_node meta;
    meta.kind = engine::kind::floating;
    meta.floating = value;
    record(id, meta);
    return id;
  }

  std::uint32_t make_string(std::string_view value) {
    const std::uint32_t offset = builder.append_text(value);
    const std::uint32_t length =
        static_cast<std::uint32_t>(value.size());
    const std::uint32_t id = builder.make_string_range(offset, length);
    direct_node meta;
    meta.kind = engine::kind::string;
    meta.offset = offset;
    meta.length = length;
    record(id, meta);
    return id;
  }

  std::uint32_t make_string_range(std::uint32_t offset,
                                  std::uint32_t length) {
    const std::uint32_t id = builder.make_string_range(offset, length);
    direct_node meta;
    meta.kind = engine::kind::string;
    meta.offset = offset;
    meta.length = length;
    record(id, meta);
    return id;
  }

  std::uint32_t finish_array(std::size_t mark) {
    const std::uint32_t id = builder.make_array_since(mark);
    const std::size_t end = builder.element_mark();
    direct_node meta;
    meta.kind = engine::kind::array;
    meta.offset = static_cast<std::uint32_t>(mark);
    meta.length = static_cast<std::uint32_t>(end - mark);
    record(id, meta);
    return id;
  }

  std::uint32_t finish_object(std::size_t mark) {
    const std::uint32_t id = builder.make_object_since(mark);
    const std::size_t end = builder.member_mark();
    direct_node meta;
    meta.kind = engine::kind::object;
    meta.offset = static_cast<std::uint32_t>(mark);
    meta.length = static_cast<std::uint32_t>(end - mark);
    record(id, meta);
    return id;
  }
};

inline void direct_mark_dirty(direct_document& doc, std::uint32_t node_id) {
  direct_node meta = doc.node(node_id);
  if (!meta.dirty) {
    meta.dirty = true;
    doc.record(node_id, meta);
  }
}

inline void direct_mark_chain_dirty(direct_document& doc,
                                    const direct_path_chain& chain) {
  for (std::size_t index = 0; index < chain.size(); ++index) {
    direct_mark_dirty(doc, chain[index].node_id);
  }
}

inline std::uint32_t direct_array_slot_at(const direct_document& doc,
                                          bool mutable_array,
                                          std::uint32_t offset,
                                          std::size_t index) noexcept {
  const std::size_t slot = static_cast<std::size_t>(offset) + index;
  if (mutable_array) {
    return slot < doc.array_slots.size() ? doc.array_slots[slot] : 0;
  }
  return doc.builder.element_at(slot);
}

inline std::uint32_t direct_array_element(const direct_document& doc,
                                          const direct_node& array,
                                          std::size_t index) noexcept {
  return direct_array_slot_at(doc, array.mutable_array, array.offset, index);
}

// Moves an array element range out of the append-only builder store into a
// mutable slot range. Each edited array pays this copy once; subsequent edits
// update the slot range in place.
inline void direct_array_make_mutable(direct_document& doc,
                                      std::uint32_t array_id) {
  direct_node meta = doc.node(array_id);
  if (meta.mutable_array) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(meta.length);
  const std::size_t source = static_cast<std::size_t>(meta.offset);
  const std::size_t base = doc.array_slots.size();
  doc.array_slots.resize(base + count);
  for (std::size_t index = 0; index < count; ++index) {
    doc.array_slots[base + index] =
        doc.builder.element_at(source + index);
  }
  meta.mutable_array = true;
  meta.dirty = true;
  meta.offset = static_cast<std::uint32_t>(base);
  meta.length = static_cast<std::uint32_t>(count);
  meta.capacity = static_cast<std::uint32_t>(count);
  doc.record(array_id, meta);
  doc.has_mutable_arrays = true;
}

inline void direct_array_reserve(direct_document& doc, std::uint32_t array_id,
                                 std::size_t required) {
  direct_node meta = doc.node(array_id);
  if (meta.mutable_array &&
      required <= static_cast<std::size_t>(meta.capacity)) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(meta.length);
  std::size_t capacity = 0;
  if (meta.mutable_array) {
    capacity = static_cast<std::size_t>(meta.capacity) * 2;
  } else {
    capacity = count == 0 ? 4 : count * 2;
  }
  if (capacity < required) {
    capacity = required;
  }
  if (capacity < 4) {
    capacity = 4;
  }
  const std::size_t base = doc.array_slots.size();
  doc.array_slots.resize(base + capacity);
  if (meta.mutable_array) {
    const std::size_t old_base = static_cast<std::size_t>(meta.offset);
    for (std::size_t index = 0; index < count; ++index) {
      doc.array_slots[base + index] = doc.array_slots[old_base + index];
    }
  } else {
    const std::size_t source = static_cast<std::size_t>(meta.offset);
    for (std::size_t index = 0; index < count; ++index) {
      doc.array_slots[base + index] =
          doc.builder.element_at(source + index);
    }
    meta.mutable_array = true;
    meta.dirty = true;
    doc.has_mutable_arrays = true;
  }
  meta.offset = static_cast<std::uint32_t>(base);
  meta.capacity = static_cast<std::uint32_t>(capacity);
  doc.record(array_id, meta);
}

inline void direct_array_set(direct_document& doc, std::uint32_t array_id,
                             std::size_t index, std::uint32_t value_id) {
  direct_array_make_mutable(doc, array_id);
  const direct_node meta = doc.node(array_id);
  doc.array_slots[static_cast<std::size_t>(meta.offset) + index] = value_id;
}

inline void direct_array_insert(direct_document& doc, std::uint32_t array_id,
                                std::size_t index, std::uint32_t value_id) {
  direct_node meta = doc.node(array_id);
  const std::size_t count = static_cast<std::size_t>(meta.length);
  if (index > count) {
    index = count;
  }
  if (!meta.mutable_array ||
      count + 1 > static_cast<std::size_t>(meta.capacity)) {
    direct_array_reserve(doc, array_id, count + 1);
    meta = doc.node(array_id);
  }
  const std::size_t base = static_cast<std::size_t>(meta.offset);
  for (std::size_t slot = count; slot > index; --slot) {
    doc.array_slots[base + slot] = doc.array_slots[base + slot - 1];
  }
  doc.array_slots[base + index] = value_id;
  meta.length = static_cast<std::uint32_t>(count + 1);
  doc.record(array_id, meta);
}

inline std::uint32_t direct_array_remove(direct_document& doc,
                                         std::uint32_t array_id,
                                         std::size_t index) {
  direct_array_make_mutable(doc, array_id);
  direct_node meta = doc.node(array_id);
  const std::size_t count = static_cast<std::size_t>(meta.length);
  const std::size_t base = static_cast<std::size_t>(meta.offset);
  const std::uint32_t removed = doc.array_slots[base + index];
  for (std::size_t slot = index + 1; slot < count; ++slot) {
    doc.array_slots[base + slot - 1] = doc.array_slots[base + slot];
  }
  meta.length = static_cast<std::uint32_t>(count - 1);
  doc.record(array_id, meta);
  return removed;
}

inline std::uint32_t direct_object_key_offset(
    const direct_document& doc, const direct_node& object,
    std::size_t index) noexcept {
  if (object.mutable_object) {
    return doc.member_slots[static_cast<std::size_t>(object.offset) + index]
        .key_offset;
  }
  return doc.builder.member_key_offset(
      static_cast<std::size_t>(object.offset) + index);
}

inline std::uint32_t direct_object_key_length(
    const direct_document& doc, const direct_node& object,
    std::size_t index) noexcept {
  if (object.mutable_object) {
    return doc.member_slots[static_cast<std::size_t>(object.offset) + index]
        .key_length;
  }
  return doc.builder.member_key_length(
      static_cast<std::size_t>(object.offset) + index);
}

inline std::uint32_t direct_object_value(
    const direct_document& doc, const direct_node& object,
    std::size_t index) noexcept {
  if (object.mutable_object) {
    return doc.member_slots[static_cast<std::size_t>(object.offset) + index]
        .value;
  }
  return doc.builder.member_value_index(
      static_cast<std::size_t>(object.offset) + index);
}

inline std::string_view direct_object_key(const direct_document& doc,
                                          const direct_node& object,
                                          std::size_t index) noexcept {
  if (object.mutable_object) {
    const direct_member& member =
        doc.member_slots[static_cast<std::size_t>(object.offset) + index];
    return doc.builder.text_view(member.key_offset, member.key_length);
  }
  return doc.builder.member_key(
      static_cast<std::size_t>(object.offset) + index);
}

inline bool direct_object_key_equals(const direct_document& doc,
                                     const direct_node& object,
                                     std::size_t index,
                                     std::string_view key) noexcept {
  if (object.mutable_object) {
    return direct_object_key(doc, object, index) == key;
  }
  return doc.builder.member_key_equals(
      static_cast<std::size_t>(object.offset) + index, key.data(),
      key.size());
}

// Moves an object's member range out of the append-only builder store into
// mutable slots. The member keys stay in the immutable text arena; subsequent
// add/remove/replace operations update the slot range in place.
inline void direct_object_make_mutable(direct_document& doc,
                                       std::uint32_t object_id) {
  direct_node meta = doc.node(object_id);
  if (meta.mutable_object) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(meta.length);
  const std::size_t source = static_cast<std::size_t>(meta.offset);
  const std::size_t base = doc.member_slots.size();
  doc.member_slots.resize(base + count);
  for (std::size_t index = 0; index < count; ++index) {
    const std::size_t member_index = source + index;
    doc.member_slots[base + index] = direct_member{
        doc.builder.member_key_offset(member_index),
        doc.builder.member_key_length(member_index),
        doc.builder.member_value_index(member_index)};
  }
  meta.mutable_object = true;
  meta.dirty = true;
  meta.offset = static_cast<std::uint32_t>(base);
  meta.capacity = static_cast<std::uint32_t>(count);
  doc.record(object_id, meta);
  doc.has_mutable_objects = true;
}

inline void direct_object_reserve(direct_document& doc,
                                  std::uint32_t object_id,
                                  std::size_t required) {
  direct_node meta = doc.node(object_id);
  if (meta.mutable_object &&
      required <= static_cast<std::size_t>(meta.capacity)) {
    return;
  }
  const std::size_t count = static_cast<std::size_t>(meta.length);
  std::size_t capacity = 0;
  if (meta.mutable_object) {
    capacity = static_cast<std::size_t>(meta.capacity) * 2;
  } else {
    capacity = count == 0 ? 4 : count * 2;
  }
  if (capacity < required) {
    capacity = required;
  }
  if (capacity < 4) {
    capacity = 4;
  }
  const std::size_t base = doc.member_slots.size();
  doc.member_slots.resize(base + capacity);
  if (meta.mutable_object) {
    const std::size_t old_base = static_cast<std::size_t>(meta.offset);
    for (std::size_t index = 0; index < count; ++index) {
      doc.member_slots[base + index] = doc.member_slots[old_base + index];
    }
  } else {
    const std::size_t source = static_cast<std::size_t>(meta.offset);
    for (std::size_t index = 0; index < count; ++index) {
      const std::size_t member_index = source + index;
      doc.member_slots[base + index] = direct_member{
          doc.builder.member_key_offset(member_index),
          doc.builder.member_key_length(member_index),
          doc.builder.member_value_index(member_index)};
    }
    meta.mutable_object = true;
    meta.dirty = true;
    doc.has_mutable_objects = true;
  }
  meta.offset = static_cast<std::uint32_t>(base);
  meta.capacity = static_cast<std::uint32_t>(capacity);
  doc.record(object_id, meta);
}

inline void direct_object_set_value(direct_document& doc,
                                    std::uint32_t object_id,
                                    std::size_t index,
                                    std::uint32_t value_id) {
  const direct_node meta = doc.node(object_id);
  if (meta.mutable_object) {
    doc.member_slots[static_cast<std::size_t>(meta.offset) + index].value =
        value_id;
  } else {
    doc.builder.set_member_value_index(
        static_cast<std::size_t>(meta.offset) + index, value_id);
  }
}

inline void direct_object_push(direct_document& doc, std::uint32_t object_id,
                               std::uint32_t key_offset,
                               std::uint32_t key_length,
                               std::uint32_t value_id) {
  direct_node meta = doc.node(object_id);
  const std::size_t count = static_cast<std::size_t>(meta.length);
  if (!meta.mutable_object ||
      count + 1 > static_cast<std::size_t>(meta.capacity)) {
    direct_object_reserve(doc, object_id, count + 1);
    meta = doc.node(object_id);
  }
  doc.member_slots[static_cast<std::size_t>(meta.offset) + count] =
      direct_member{key_offset, key_length, value_id};
  meta.length = static_cast<std::uint32_t>(count + 1);
  doc.record(object_id, meta);
}

inline std::uint32_t direct_object_remove(direct_document& doc,
                                          std::uint32_t object_id,
                                          std::size_t index) {
  direct_object_make_mutable(doc, object_id);
  direct_node meta = doc.node(object_id);
  const std::size_t count = static_cast<std::size_t>(meta.length);
  const std::size_t base = static_cast<std::size_t>(meta.offset);
  const std::uint32_t removed = doc.member_slots[base + index].value;
  for (std::size_t slot = index + 1; slot < count; ++slot) {
    doc.member_slots[base + slot - 1] = doc.member_slots[base + slot];
  }
  meta.length = static_cast<std::uint32_t>(count - 1);
  doc.record(object_id, meta);
  return removed;
}

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
inline void direct_check_node_kind(engine::kind kind) noexcept {
  reflect::sanitize::runtime::check_patch_node_witness(
      static_cast<std::uint8_t>(kind),
      reflect::sanitize::runtime::site_patch_copy_node);
}
#endif

inline std::uint32_t direct_create_scalar(direct_document& doc,
                                          engine::value input) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  direct_check_node_kind(input.type());
#endif
  switch (input.type()) {
    case engine::kind::null_value:
      return doc.make_null();
    case engine::kind::boolean:
      return doc.make_bool(input.as_bool());
    case engine::kind::integer:
      return doc.make_int64(input.as_int64());
    case engine::kind::floating:
      return doc.make_double(input.as_double());
    case engine::kind::string:
      return doc.make_string(input.as_string());
    case engine::kind::array:
    case engine::kind::object:
      return doc.make_null();
  }
  return doc.make_null();
}

// Copies an engine value (canonicalizing duplicate object keys with the last
// value at the first key position) into the working document in one pass.
struct direct_copy_frame {
  engine::value source;
  std::string_view key;
  std::size_t next = 0;
  std::size_t count = 0;
  bool object = false;
  canonical_object_view canonical;
  small_list<std::uint32_t, 4> elements;
  small_list<engine::builder::object_entry, 8> members;
};

inline std::uint32_t copy_value_to_direct(direct_document& doc,
                                          engine::value root) {
  if (!is_container_value(root)) {
    return direct_create_scalar(doc, root);
  }
  small_stack<direct_copy_frame, 8> stack;
  direct_copy_frame root_frame;
  root_frame.source = root;
  root_frame.object = root.is_object();
  if (root_frame.object) {
    root_frame.canonical.build(root);
    root_frame.count = root_frame.canonical.size();
  } else {
    root_frame.count = root.size();
  }
  stack.push(std::move(root_frame));
  std::uint32_t root_id = 0;
  while (!stack.empty()) {
    direct_copy_frame& top = stack.top();
    if (top.next < top.count) {
      const std::size_t index = top.next++;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      reflect::sanitize::runtime::check_patch_frame_next_witness(
          top.count, top.next,
          reflect::sanitize::runtime::site_patch_frame_next);
#endif
      engine::value child;
      std::string_view key;
      if (top.object) {
        const canonical_member& member = top.canonical[index];
        key = member.key;
        child = member.value;
      } else {
        child = top.source[index];
      }
      if (is_container_value(child)) {
        direct_copy_frame child_frame;
        child_frame.source = child;
        child_frame.key = key;
        child_frame.object = child.is_object();
        if (child_frame.object) {
          child_frame.canonical.build(child);
          child_frame.count = child_frame.canonical.size();
        } else {
          child_frame.count = child.size();
        }
        stack.push(std::move(child_frame));
        continue;
      }
      const std::uint32_t child_id = direct_create_scalar(doc, child);
      if (top.object) {
        top.members.push(engine::builder::object_entry{key, child_id});
      } else {
        top.elements.push(child_id);
      }
      continue;
    }
    const bool object = top.object;
    const std::string_view completed_key = top.key;
    std::uint32_t id = 0;
    if (object) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      direct_check_node_kind(engine::kind::object);
#endif
      const std::size_t mark = doc.builder.member_mark();
      for (std::size_t index = 0; index < top.members.size(); ++index) {
        const engine::builder::object_entry& entry = top.members[index];
        doc.builder.push_member(entry.key, entry.value);
      }
      id = doc.finish_object(mark);
    } else {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      direct_check_node_kind(engine::kind::array);
#endif
      const std::size_t mark = doc.builder.element_mark();
      for (std::size_t index = 0; index < top.elements.size(); ++index) {
        doc.builder.push_element(top.elements[index]);
      }
      id = doc.finish_array(mark);
    }
    stack.pop();
    if (stack.empty()) {
      root_id = id;
      break;
    }
    direct_copy_frame& parent = stack.top();
    if (parent.object) {
      parent.members.push(
          engine::builder::object_entry{completed_key, id});
    } else {
      parent.elements.push(id);
    }
  }
  return root_id;
}

inline std::uint32_t direct_clone_scalar(direct_document& doc,
                                         const direct_node& source) {
  switch (source.kind) {
    case engine::kind::null_value:
      return doc.make_null();
    case engine::kind::boolean:
      return doc.make_bool(source.boolean);
    case engine::kind::integer:
      return doc.make_int64(source.integer);
    case engine::kind::floating:
      return doc.make_double(source.floating);
    case engine::kind::string:
      return doc.make_string_range(source.offset, source.length);
    case engine::kind::array:
    case engine::kind::object:
      return doc.make_null();
  }
  return doc.make_null();
}

struct direct_clone_frame {
  direct_node source;
  std::uint32_t parent_key_offset = 0;
  std::uint32_t parent_key_length = 0;
  std::size_t next = 0;
  bool object = false;
  small_list<std::uint32_t, 4> elements;
  small_list<engine::builder::range_entry, 8> members;
};

// Clones a working subtree into new builder nodes. String bytes and object
// keys are immutable arena ranges and are shared by offset; every container
// gets its own node and child range so later mutations stay independent.
inline std::uint32_t direct_clone_node(direct_document& doc,
                                       std::uint32_t root_id) {
  const direct_node root_meta = doc.node(root_id);
  if (root_meta.kind != engine::kind::array &&
      root_meta.kind != engine::kind::object) {
    return direct_clone_scalar(doc, root_meta);
  }
  small_stack<direct_clone_frame, 8> stack;
  direct_clone_frame root_frame;
  root_frame.source = root_meta;
  root_frame.object = root_meta.kind == engine::kind::object;
  stack.push(std::move(root_frame));
  std::uint32_t result_id = 0;
  while (!stack.empty()) {
    direct_clone_frame& top = stack.top();
    const std::size_t count =
        static_cast<std::size_t>(top.source.length);
    if (top.next < count) {
      const std::size_t index = top.next++;
      std::uint32_t key_offset = 0;
      std::uint32_t key_length = 0;
      std::uint32_t child_id = 0;
      if (top.object) {
        key_offset = direct_object_key_offset(doc, top.source, index);
        key_length = direct_object_key_length(doc, top.source, index);
        child_id = direct_object_value(doc, top.source, index);
      } else {
        child_id = direct_array_element(doc, top.source, index);
      }
      const direct_node child_meta = doc.node(child_id);
      if (child_meta.kind == engine::kind::array ||
          child_meta.kind == engine::kind::object) {
        direct_clone_frame child_frame;
        child_frame.source = child_meta;
        child_frame.parent_key_offset = key_offset;
        child_frame.parent_key_length = key_length;
        child_frame.object = child_meta.kind == engine::kind::object;
        stack.push(std::move(child_frame));
        continue;
      }
      const std::uint32_t new_child =
          direct_clone_scalar(doc, child_meta);
      if (top.object) {
        top.members.push(engine::builder::range_entry{
            key_offset, key_length, new_child});
      } else {
        top.elements.push(new_child);
      }
      continue;
    }
    const bool object = top.object;
    const std::uint32_t completed_key_offset = top.parent_key_offset;
    const std::uint32_t completed_key_length = top.parent_key_length;
    std::uint32_t id = 0;
    if (object) {
      const std::size_t mark = doc.builder.member_mark();
      for (std::size_t index = 0; index < top.members.size(); ++index) {
        const engine::builder::range_entry& entry = top.members[index];
        doc.builder.push_member_range(entry.key_offset, entry.key_length,
                                      entry.value_index);
      }
      id = doc.finish_object(mark);
    } else {
      const std::size_t mark = doc.builder.element_mark();
      for (std::size_t index = 0; index < top.elements.size(); ++index) {
        doc.builder.push_element(top.elements[index]);
      }
      id = doc.finish_array(mark);
    }
    stack.pop();
    if (stack.empty()) {
      result_id = id;
      break;
    }
    direct_clone_frame& parent = stack.top();
    if (parent.object) {
      parent.members.push(engine::builder::range_entry{
          completed_key_offset, completed_key_length, id});
    } else {
      parent.elements.push(id);
    }
  }
  return result_id;
}

inline bool direct_leaf_equal(const direct_document& doc,
                              const direct_node& left,
                              engine::value right) {
  const engine::kind left_kind = left.kind;
  const engine::kind right_kind = right.type();
  const bool left_number = left_kind == engine::kind::integer ||
                           left_kind == engine::kind::floating;
  const bool right_number = right_kind == engine::kind::integer ||
                            right_kind == engine::kind::floating;
  if (left_number && right_number) {
    if (left_kind == engine::kind::integer &&
        right_kind == engine::kind::integer) {
      return left.integer == right.as_int64();
    }
    if (left_kind == engine::kind::floating &&
        right_kind == engine::kind::floating) {
      return left.floating == right.as_double();
    }
    if (left_kind == engine::kind::integer) {
      return int_equals_double(left.integer, right.as_double());
    }
    return int_equals_double(right.as_int64(), left.floating);
  }
  if (left_kind != right_kind) {
    return false;
  }
  switch (left_kind) {
    case engine::kind::null_value:
      return true;
    case engine::kind::boolean:
      return left.boolean == right.as_bool();
    case engine::kind::string:
      return doc.builder.text_view(left.offset, left.length) ==
             right.as_string();
    case engine::kind::array:
    case engine::kind::object:
      return false;
    case engine::kind::integer:
    case engine::kind::floating:
      return false;
  }
  return false;
}

struct direct_equal_frame {
  bool object = false;
  bool left_mutable_array = false;
  bool left_mutable_object = false;
  engine::value right;
  std::uint32_t left_base = 0;
  std::uint32_t left_count = 0;
  std::size_t next = 0;
  canonical_object_view right_object;
};

inline bool direct_equal_value(const direct_document& doc,
                               std::uint32_t left_root,
                               engine::value right_root) {
  small_stack<direct_equal_frame, 16> frames;
  std::uint32_t left_id = left_root;
  engine::value right = right_root;
  for (;;) {
    const direct_node left = doc.node(left_id);
    const engine::kind left_kind = left.kind;
    const engine::kind right_kind = right.type();
    if (left_kind == engine::kind::object &&
        right_kind == engine::kind::object) {
      direct_equal_frame frame;
      frame.object = true;
      frame.right = right;
      frame.left_base = left.offset;
      frame.left_count = left.length;
      frame.left_mutable_object = left.mutable_object;
      frame.right_object.build(right);
      if (static_cast<std::size_t>(frame.left_count) !=
          frame.right_object.size()) {
        return false;
      }
      frames.push(std::move(frame));
    } else if (left_kind == engine::kind::array &&
               right_kind == engine::kind::array) {
      if (static_cast<std::size_t>(left.length) != right.size()) {
        return false;
      }
      direct_equal_frame frame;
      frame.right = right;
      frame.left_base = left.offset;
      frame.left_count = left.length;
      frame.left_mutable_array = left.mutable_array;
      frames.push(std::move(frame));
    } else if (!direct_leaf_equal(doc, left, right)) {
      return false;
    }
    bool descended = false;
    while (!frames.empty()) {
      direct_equal_frame& top = frames.top();
      if (top.next >= static_cast<std::size_t>(top.left_count)) {
        frames.pop();
        continue;
      }
      const std::size_t index = top.next++;
      std::uint32_t child_left = 0;
      engine::value child_right;
      if (top.object) {
        const direct_node object_meta{
            engine::kind::object, false, false, top.left_mutable_object,
            false, top.left_base, top.left_count, 0, 0, 0.0};
        const std::string_view key = direct_object_key(doc, object_meta, index);
        const canonical_member* other = top.right_object.find(key);
        if (other == nullptr) {
          return false;
        }
        child_left = direct_object_value(doc, object_meta, index);
        child_right = other->value;
      } else {
        child_left = direct_array_slot_at(
            doc, top.left_mutable_array, top.left_base, index);
        child_right = top.right[index];
      }
      left_id = child_left;
      right = child_right;
      descended = true;
      break;
    }
    if (!descended) {
      return true;
    }
  }
}

inline bool direct_find_member(const direct_document& doc,
                               std::uint32_t object_id,
                               std::string_view key,
                               std::size_t& out_index) {
  const direct_node object = doc.node(object_id);
  const std::size_t count = static_cast<std::size_t>(object.length);
  for (std::size_t index = 0; index < count; ++index) {
    if (direct_object_key_equals(doc, object, index, key)) {
      out_index = index;
      return true;
    }
  }
  return false;
}

inline engine::result<std::uint32_t> direct_resolve(
    const direct_document& doc, const pointer& path) {
  std::uint32_t current = doc.root;
  for (const std::string& token : path.tokens) {
    const direct_node node = doc.node(current);
    if (node.kind == engine::kind::object) {
      std::size_t index = 0;
      if (!direct_find_member(doc, current, token, index)) {
        return failure(engine::error_code::missing_key,
                       "missing key '" + token + "'", path.text);
      }
      current = direct_object_value(doc, node, index);
    } else if (node.kind == engine::kind::array) {
      std::size_t index = 0;
      if (!parse_index(token, index)) {
        return failure(engine::error_code::invalid_pointer,
                       "invalid array index in pointer", path.text);
      }
      if (index >= static_cast<std::size_t>(node.length)) {
        return failure(engine::error_code::out_of_range,
                       "array index out of range", path.text);
      }
      current = direct_array_element(doc, node, index);
    } else {
      return failure(engine::error_code::type_mismatch,
                     "pointer step into scalar value", path.text);
    }
  }
  return current;
}

inline std::optional<engine::error> direct_resolve_parent(
    const direct_document& doc, const pointer& path,
    direct_path_chain& chain) {
  chain.push(direct_path_step{doc.root, 0});
  std::uint32_t current = doc.root;
  const std::size_t parent_tokens = path.tokens.size() - 1;
  for (std::size_t token_index = 0; token_index < parent_tokens;
       ++token_index) {
    const std::string& token = path.tokens[token_index];
    const direct_node node = doc.node(current);
    if (node.kind == engine::kind::object) {
      std::size_t index = 0;
      if (!direct_find_member(doc, current, token, index)) {
        return parse_failure(engine::error_code::missing_key,
                             "missing key '" + token + "'", path.text);
      }
      current = direct_object_value(doc, node, index);
      chain.push(direct_path_step{
          current, static_cast<std::uint32_t>(index)});
    } else if (node.kind == engine::kind::array) {
      std::size_t index = 0;
      if (!parse_index(token, index)) {
        return parse_failure(engine::error_code::invalid_pointer,
                             "invalid array index in pointer", path.text);
      }
      if (index >= static_cast<std::size_t>(node.length)) {
        return parse_failure(engine::error_code::out_of_range,
                             "array index out of range", path.text);
      }
      current = direct_array_element(doc, node, index);
      chain.push(direct_path_step{
          current, static_cast<std::uint32_t>(index)});
    } else {
      return parse_failure(engine::error_code::type_mismatch,
                           "pointer step into scalar value", path.text);
    }
  }
  return std::nullopt;
}

inline std::optional<engine::error> direct_add_at(
    direct_document& doc, const pointer& path,
    std::uint32_t value_id) {
  if (path.tokens.empty()) {
    doc.root = value_id;
    return std::nullopt;
  }
  direct_path_chain chain;
  if (auto error = direct_resolve_parent(doc, path, chain)) {
    return error;
  }
  const std::uint32_t parent_id = chain[chain.size() - 1].node_id;
  const direct_node parent = doc.node(parent_id);
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    std::size_t found = 0;
    if (direct_find_member(doc, parent_id, token, found)) {
      direct_object_set_value(doc, parent_id, found, value_id);
      if (doc.node(value_id).dirty) {
        direct_mark_chain_dirty(doc, chain);
      }
      return std::nullopt;
    }
    const std::uint32_t key_offset = doc.builder.append_text(token);
    direct_object_push(doc, parent_id, key_offset,
                       static_cast<std::uint32_t>(token.size()), value_id);
    direct_mark_chain_dirty(doc, chain);
    return std::nullopt;
  }
  if (parent.kind == engine::kind::array) {
    if (token == "-") {
      direct_array_insert(doc, parent_id,
                          static_cast<std::size_t>(parent.length),
                          value_id);
      direct_mark_chain_dirty(doc, chain);
      return std::nullopt;
    }
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid array index in pointer",
                           path.text);
    }
    if (index > static_cast<std::size_t>(parent.length)) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    direct_array_insert(doc, parent_id, index, value_id);
    direct_mark_chain_dirty(doc, chain);
    return std::nullopt;
  }
  return parse_failure(engine::error_code::type_mismatch,
                       "pointer step into scalar value", path.text);
}

inline std::optional<engine::error> direct_replace_at(
    direct_document& doc, const pointer& path,
    std::uint32_t value_id) {
  if (path.tokens.empty()) {
    doc.root = value_id;
    return std::nullopt;
  }
  direct_path_chain chain;
  if (auto error = direct_resolve_parent(doc, path, chain)) {
    return error;
  }
  const std::uint32_t parent_id = chain[chain.size() - 1].node_id;
  const direct_node parent = doc.node(parent_id);
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    std::size_t found = 0;
    if (!direct_find_member(doc, parent_id, token, found)) {
      return parse_failure(engine::error_code::missing_key,
                           "missing key '" + token + "'", path.text);
    }
    direct_object_set_value(doc, parent_id, found, value_id);
    if (doc.node(value_id).dirty) {
      direct_mark_chain_dirty(doc, chain);
    }
    return std::nullopt;
  }
  if (parent.kind == engine::kind::array) {
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return parse_failure(engine::error_code::invalid_pointer,
                           "invalid array index in pointer",
                           path.text);
    }
    if (index >= static_cast<std::size_t>(parent.length)) {
      return parse_failure(engine::error_code::out_of_range,
                           "array index out of range", path.text);
    }
    direct_array_set(doc, parent_id, index, value_id);
    direct_mark_chain_dirty(doc, chain);
    return std::nullopt;
  }
  return parse_failure(engine::error_code::type_mismatch,
                       "pointer step into scalar value", path.text);
}

inline engine::result<std::uint32_t> direct_remove_at(
    direct_document& doc, const pointer& path) {
  if (path.tokens.empty()) {
    return failure(engine::error_code::invalid_pointer,
                   "cannot remove document root", path.text);
  }
  direct_path_chain chain;
  if (auto error = direct_resolve_parent(doc, path, chain)) {
    return std::unexpected<engine::error>{std::move(*error)};
  }
  const std::uint32_t parent_id = chain[chain.size() - 1].node_id;
  const direct_node parent = doc.node(parent_id);
  const std::string& token = path.tokens.back();
  if (parent.kind == engine::kind::object) {
    std::size_t found = 0;
    if (!direct_find_member(doc, parent_id, token, found)) {
      return failure(engine::error_code::missing_key,
                     "missing key '" + token + "'", path.text);
    }
    const std::uint32_t removed = direct_object_value(doc, parent, found);
    static_cast<void>(direct_object_remove(doc, parent_id, found));
    direct_mark_chain_dirty(doc, chain);
    return removed;
  }
  if (parent.kind == engine::kind::array) {
    std::size_t index = 0;
    if (!parse_index(token, index)) {
      return failure(engine::error_code::invalid_pointer,
                     "invalid array index in pointer", path.text);
    }
    if (index >= static_cast<std::size_t>(parent.length)) {
      return failure(engine::error_code::out_of_range,
                     "array index out of range", path.text);
    }
    const std::uint32_t removed =
        direct_array_remove(doc, parent_id, index);
    direct_mark_chain_dirty(doc, chain);
    return removed;
  }
  return failure(engine::error_code::type_mismatch,
                 "pointer step into scalar value", path.text);
}

inline void direct_finalize(direct_document& doc) {
  if (!doc.has_mutable_arrays && !doc.has_mutable_objects) {
    return;
  }
  const direct_node root_meta = doc.node(doc.root);
  if ((root_meta.kind != engine::kind::array &&
       root_meta.kind != engine::kind::object) ||
      !root_meta.dirty) {
    return;
  }
  const std::size_t node_count = doc.nodes.size();
  std::vector<std::uint32_t> remap(node_count, 0);
  struct finalize_frame {
    std::uint32_t node_id = 0;
    std::uint32_t next = 0;
  };
  std::vector<finalize_frame> stack;
  stack.push_back(finalize_frame{doc.root, 0});
  while (!stack.empty()) {
    const std::uint32_t node_id = stack.back().node_id;
    const direct_node node = doc.node(node_id);
    const bool object = node.kind == engine::kind::object;
    const bool array = node.kind == engine::kind::array;
    if (!object && !array) {
      stack.pop_back();
      continue;
    }
    const std::size_t count = static_cast<std::size_t>(node.length);
    if (static_cast<std::size_t>(stack.back().next) < count) {
      const std::size_t index =
          static_cast<std::size_t>(stack.back().next++);
      const std::uint32_t child_id =
          object ? direct_object_value(doc, node, index)
                 : direct_array_element(doc, node, index);
      const direct_node child = doc.node(child_id);
      if (child.dirty &&
          (child.kind == engine::kind::array ||
           child.kind == engine::kind::object)) {
        stack.push_back(finalize_frame{child_id, 0});
      }
      continue;
    }
    stack.pop_back();
    if (object) {
      if (node.mutable_object) {
        const std::size_t base = static_cast<std::size_t>(node.offset);
        const std::size_t mark = doc.builder.member_mark();
        for (std::size_t index = 0; index < count; ++index) {
          const direct_member& member = doc.member_slots[base + index];
          const std::uint32_t mapped =
              member.value < remap.size() ? remap[member.value] : 0;
          doc.builder.push_member_range(
              member.key_offset, member.key_length,
              mapped != 0 ? mapped : member.value);
        }
        const std::uint32_t new_id = doc.finish_object(mark);
        if (node_id < remap.size()) {
          remap[node_id] = new_id;
        }
      } else {
        const std::size_t base = static_cast<std::size_t>(node.offset);
        for (std::size_t index = 0; index < count; ++index) {
          const std::uint32_t child_id =
              doc.builder.member_value_index(base + index);
          const std::uint32_t mapped =
              child_id < remap.size() ? remap[child_id] : 0;
          if (mapped != 0) {
            doc.builder.set_member_value_index(base + index, mapped);
          }
        }
      }
      continue;
    }
    bool changed = node.mutable_array;
    if (!changed) {
      for (std::size_t index = 0; index < count; ++index) {
        const std::uint32_t child_id =
            direct_array_element(doc, node, index);
        if (child_id < remap.size() && remap[child_id] != 0) {
          changed = true;
          break;
        }
      }
    }
    if (!changed) {
      continue;
    }
    const std::size_t mark = doc.builder.element_mark();
    for (std::size_t index = 0; index < count; ++index) {
      const std::uint32_t child_id =
          direct_array_element(doc, node, index);
      const std::uint32_t mapped =
          child_id < remap.size() ? remap[child_id] : 0;
      doc.builder.push_element(mapped != 0 ? mapped : child_id);
    }
    const std::uint32_t new_id = doc.finish_array(mark);
    if (node_id < remap.size()) {
      remap[node_id] = new_id;
    }
  }
  if (doc.root < remap.size() && remap[doc.root] != 0) {
    doc.root = remap[doc.root];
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
  REFLECT_ALWAYS_INLINE explicit diff_emitter(engine::builder& out)
      : out_(out) {
    op_key_ = append("op");
    path_key_ = append("path");
    value_key_ = append("value");
    add_name_ = append("add");
    remove_name_ = append("remove");
    replace_name_ = append("replace");
  }

  REFLECT_ALWAYS_INLINE std::uint32_t emit(
      diff_operation_name name, std::string_view path) {
    return emit(name, path, nullptr);
  }

  REFLECT_ALWAYS_INLINE std::uint32_t emit(
      diff_operation_name name, std::string_view path, engine::value value) {
    return emit(name, path, &value);
  }

 private:
  REFLECT_ALWAYS_INLINE std::uint32_t emit(
      diff_operation_name name, std::string_view path,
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

  REFLECT_ALWAYS_INLINE text_range name_range(
      diff_operation_name name) const noexcept {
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

enum class diff_token_kind : std::uint8_t {
  none,
  key,
  index,
  dash,
};

struct diff_token {
  diff_token_kind kind = diff_token_kind::none;
  std::string_view key;
  std::size_t index = 0;
};

REFLECT_ALWAYS_INLINE std::size_t decimal_digits(
    std::size_t value) noexcept {
  std::size_t digits = 1;
  while (value >= 10) {
    value /= 10;
    ++digits;
  }
  return digits;
}

REFLECT_ALWAYS_INLINE void add_token_length(
    std::size_t& total,
                             const diff_token& token) noexcept {
  if (token.kind == diff_token_kind::none) {
    return;
  }
  ++total;
  if (token.kind == diff_token_kind::key) {
    for (const char character : token.key) {
      total += (character == '~' || character == '/') ? 2 : 1;
    }
  } else if (token.kind == diff_token_kind::index) {
    total += decimal_digits(token.index);
  } else {
    ++total;
  }
}

REFLECT_ALWAYS_INLINE char* write_token(
    char* out, const diff_token& token) noexcept {
  if (token.kind == diff_token_kind::none) {
    return out;
  }
  *out++ = '/';
  if (token.kind == diff_token_kind::key) {
    for (const char character : token.key) {
      if (character == '~') {
        *out++ = '~';
        *out++ = '0';
      } else if (character == '/') {
        *out++ = '~';
        *out++ = '1';
      } else {
        *out++ = character;
      }
    }
    return out;
  }
  if (token.kind == diff_token_kind::index) {
    std::array<char, 24> buffer{};
    std::size_t digits = 0;
    std::size_t value = token.index;
    do {
      buffer[digits++] = static_cast<char>('0' + (value % 10));
      value /= 10;
    } while (value != 0);
    while (digits > 0) {
      *out++ = buffer[--digits];
    }
    return out;
  }
  *out++ = '-';
  return out;
}

// Active comparison frame for iterative depth-first diff traversal. Path
// tokens stay on the frame stack; the pointer text is materialized only when
// an operation is emitted, so equal subtrees allocate no path storage.
inline constexpr std::size_t kDirectKeyObjectLimit = 16;

REFLECT_ALWAYS_INLINE bool object_keys_unique(
    engine::value object) noexcept {
  const std::size_t count = object.size();
  if (count > kDirectKeyObjectLimit) {
    return false;
  }
  for (std::size_t position = 0; position < count; ++position) {
    const std::string_view key = object.key_at(position);
    for (std::size_t earlier = 0; earlier < position; ++earlier) {
      if (object.key_at(earlier) == key) {
        return false;
      }
    }
  }
  return true;
}

struct diff_frame {
  engine::value left;
  engine::value right;
  std::size_t next = 0;
  bool object = false;
  bool direct_keys = false;
  diff_token token;
  std::optional<canonical_object_view> left_object;
  std::optional<canonical_object_view> right_object;
};

REFLECT_ALWAYS_INLINE void push_diff_frame(
    std::vector<diff_frame>& frames,
                            engine::value left, engine::value right,
                            const diff_token& token) {
  diff_frame& frame = frames.emplace_back();
  frame.left = left;
  frame.right = right;
  frame.token = token;
  if (left.type() == engine::kind::object) {
    frame.object = true;
    if (object_keys_unique(left) && object_keys_unique(right)) {
      frame.direct_keys = true;
    } else {
      frame.left_object.emplace();
      frame.left_object->build(left);
      frame.right_object.emplace();
      frame.right_object->build(right);
    }
  }
}

REFLECT_ALWAYS_INLINE void build_diff_path(std::string& out, std::string_view root_path,
                            const std::vector<diff_frame>& frames,
                            const diff_token& child) {
  std::size_t total = root_path.size();
  for (std::size_t index = 1; index < frames.size(); ++index) {
    add_token_length(total, frames[index].token);
  }
  add_token_length(total, child);
  out.resize(total);
  if (total == 0) {
    return;
  }
  char* position = out.data();
  if (!root_path.empty()) {
    std::copy(root_path.begin(), root_path.end(), position);
    position += root_path.size();
  }
  for (std::size_t index = 1; index < frames.size(); ++index) {
    position = write_token(position, frames[index].token);
  }
  write_token(position, child);
}

REFLECT_ALWAYS_INLINE void diff_values(
    engine::value left_root, engine::value right_root,
                        std::string_view root_path, engine::builder& out,
                        std::vector<std::uint32_t>& operation_ids) {
  std::string path_buffer;
  diff_emitter emitter{out};
  std::vector<diff_frame> frames;
  frames.reserve(8);

  const auto emit_replace = [&](const diff_token& token,
                                engine::value right) {
    build_diff_path(path_buffer, root_path, frames, token);
    operation_ids.push_back(
        emitter.emit(diff_operation_name::replace, path_buffer, right));
  };
  const auto emit_add = [&](const diff_token& token, engine::value right) {
    build_diff_path(path_buffer, root_path, frames, token);
    operation_ids.push_back(
        emitter.emit(diff_operation_name::add, path_buffer, right));
  };
  const auto emit_remove = [&](const diff_token& token) {
    build_diff_path(path_buffer, root_path, frames, token);
    operation_ids.push_back(
        emitter.emit(diff_operation_name::remove, path_buffer));
  };

  const engine::kind left_kind = left_root.type();
  const engine::kind right_kind = right_root.type();
  if (left_kind == right_kind &&
      (left_kind == engine::kind::object ||
       left_kind == engine::kind::array)) {
    push_diff_frame(frames, left_root, right_root, diff_token{});
  } else {
    if (!value_leaf_equal(left_root, right_root)) {
      emit_replace(diff_token{}, right_root);
    }
    return;
  }

  while (!frames.empty()) {
    diff_frame& top = frames.back();
    if (top.object && top.direct_keys) {
      const std::size_t left_count = top.left.size();
      const std::size_t right_count = top.right.size();
      if (top.next < left_count) {
        const std::size_t position = top.next++;
        const std::string_view key = top.left.key_at(position);
        const engine::value left_value = top.left[position];
        std::size_t right_position = right_count;
        for (std::size_t candidate = 0; candidate < right_count;
             ++candidate) {
          if (top.right.key_at(candidate) == key) {
            right_position = candidate;
            break;
          }
        }
        const diff_token token{diff_token_kind::key, key, 0};
        if (right_position == right_count) {
          emit_remove(token);
          continue;
        }
        const engine::value right_value = top.right[right_position];
        if (is_container_value(left_value) &&
            is_container_value(right_value) &&
            left_value.type() == right_value.type()) {
          push_diff_frame(frames, left_value, right_value, token);
        } else if (!value_leaf_equal(left_value, right_value)) {
          emit_replace(token, right_value);
        }
        continue;
      }
      const std::size_t right_position = top.next - left_count;
      if (right_position < right_count) {
        ++top.next;
        const std::string_view key = top.right.key_at(right_position);
        bool found = false;
        for (std::size_t candidate = 0; candidate < left_count; ++candidate) {
          if (top.left.key_at(candidate) == key) {
            found = true;
            break;
          }
        }
        if (!found) {
          const engine::value value = top.right[right_position];
          emit_add(diff_token{diff_token_kind::key, key, 0}, value);
        }
        continue;
      }
      frames.pop_back();
      continue;
    }
    if (top.object) {
      const canonical_object_view& left_object = *top.left_object;
      const canonical_object_view& right_object = *top.right_object;
      const std::size_t left_count = left_object.size();
      const std::size_t right_count = right_object.size();
      if (top.next < left_count) {
        const canonical_member& entry = left_object[top.next];
        ++top.next;
        const canonical_member* other = right_object.find(entry.key);
        const diff_token token{diff_token_kind::key, entry.key, 0};
        if (other == nullptr) {
          emit_remove(token);
          continue;
        }
        const engine::value left_value = entry.value;
        const engine::value right_value = other->value;
        if (is_container_value(left_value) &&
            is_container_value(right_value) &&
            left_value.type() == right_value.type()) {
          push_diff_frame(frames, left_value, right_value, token);
        } else if (!value_leaf_equal(left_value, right_value)) {
          emit_replace(token, right_value);
        }
        continue;
      }
      const std::size_t right_index = top.next - left_count;
      if (right_index < right_count) {
        ++top.next;
        const canonical_member& entry = right_object[right_index];
        if (left_object.find(entry.key) == nullptr) {
          const diff_token token{diff_token_kind::key, entry.key, 0};
          const engine::value value = entry.value;
          emit_add(token, value);
        }
        continue;
      }
      frames.pop_back();
      continue;
    }
    const std::size_t left_size = top.left.size();
    const std::size_t right_size = top.right.size();
    const std::size_t common =
        left_size < right_size ? left_size : right_size;
    if (top.next < common) {
      const std::size_t index = top.next++;
      const engine::value left_child = top.left[index];
      const engine::value right_child = top.right[index];
      const diff_token token{diff_token_kind::index, {}, index};
      if (is_container_value(left_child) &&
          is_container_value(right_child) &&
          left_child.type() == right_child.type()) {
        push_diff_frame(frames, left_child, right_child, token);
      } else if (!value_leaf_equal(left_child, right_child)) {
        emit_replace(token, right_child);
      }
      continue;
    }
    if (top.next < left_size) {
      const std::size_t index = left_size - 1 - (top.next - common);
      ++top.next;
      emit_remove(diff_token{diff_token_kind::index, {}, index});
      continue;
    }
    const std::size_t add_index = common + (top.next - left_size);
    if (add_index < right_size) {
      ++top.next;
      const engine::value value = top.right[add_index];
      emit_add(diff_token{diff_token_kind::dash, {}, 0}, value);
      continue;
    }
    frames.pop_back();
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
  detail::direct_document result;
  const std::size_t initial_nodes = target_doc.node_count() + 16;
  result.nodes.reserve(initial_nodes);
  result.builder.reserve(initial_nodes);
  result.root = detail::copy_value_to_direct(result, target_doc.root());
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
      const std::string_view member_name =
          operation.key_at(member_index);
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
      return detail::operation_failure(
          engine::error_code::type_mismatch, "op must be a string",
          index);
    }
    if (!path_member.has_value()) {
      return detail::operation_failure(engine::error_code::missing_key,
                                       "missing path", index);
    }
    if (!path_member->is_string()) {
      return detail::operation_failure(
          engine::error_code::type_mismatch, "path must be a string",
          index);
    }
    const std::string_view op_name = op_member->as_string();
    const std::string_view path_text = path_member->as_string();
    const detail::patch_operation kind =
        detail::classify_operation(op_name);
    if (kind == detail::patch_operation::unknown) {
      return detail::operation_failure(
          engine::error_code::syntax,
          "unknown patch operation '" + std::string{op_name} + "'",
          index);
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
        return detail::operation_failure(
            engine::error_code::missing_key, "missing from", index);
      }
      if (!from_member->is_string()) {
        return detail::operation_failure(
            engine::error_code::type_mismatch,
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
        const std::uint32_t value_id =
            detail::copy_value_to_direct(result, *value_member);
        if (auto error =
                detail::direct_add_at(result, path, value_id)) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::remove: {
        engine::result<std::uint32_t> removed =
            detail::direct_remove_at(result, path);
        if (!removed) {
          return std::unexpected<engine::error>{
              std::move(removed.error())};
        }
        break;
      }
      case detail::patch_operation::replace: {
        const std::uint32_t value_id =
            detail::copy_value_to_direct(result, *value_member);
        if (auto error =
                detail::direct_replace_at(result, path, value_id)) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::test: {
        engine::result<std::uint32_t> found =
            detail::direct_resolve(result, path);
        if (!found) {
          return std::unexpected<engine::error>{
              std::move(found.error())};
        }
        if (!detail::direct_equal_value(result, *found,
                                         *value_member)) {
          return detail::failure(engine::error_code::conflict,
                                 "test failed: values are not equal",
                                 std::string{path_text});
        }
        break;
      }
      case detail::patch_operation::move: {
        if (from.tokens == path.tokens) {
          engine::result<std::uint32_t> found =
              detail::direct_resolve(result, from);
          if (!found) {
            return std::unexpected<engine::error>{
                std::move(found.error())};
          }
          break;
        }
        bool destination_inside_source = false;
        if (from.tokens.size() < path.tokens.size()) {
          destination_inside_source = true;
          for (std::size_t token_index = 0;
               token_index < from.tokens.size(); ++token_index) {
            if (from.tokens[token_index] != path.tokens[token_index]) {
              destination_inside_source = false;
              break;
            }
          }
        }
        if (destination_inside_source) {
          return detail::failure(
              engine::error_code::conflict,
              "move destination is inside source",
              std::string{path_text});
        }
        engine::result<std::uint32_t> removed =
            detail::direct_remove_at(result, from);
        if (!removed) {
          return std::unexpected<engine::error>{
              std::move(removed.error())};
        }
        if (auto error =
                detail::direct_add_at(result, path, *removed)) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
      case detail::patch_operation::copy:
      case detail::patch_operation::unknown: {
        engine::result<std::uint32_t> found =
            detail::direct_resolve(result, from);
        if (!found) {
          return std::unexpected<engine::error>{
              std::move(found.error())};
        }
        const std::uint32_t copied =
            detail::direct_clone_node(result, *found);
        if (auto error =
                detail::direct_add_at(result, path, copied)) {
          return std::unexpected<engine::error>{std::move(*error)};
        }
        break;
      }
    }
  }
  detail::direct_finalize(result);
  return result.builder.finish(result.root);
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
