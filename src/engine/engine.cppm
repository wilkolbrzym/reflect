module;

#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.engine;

export namespace reflect::engine {

enum class kind : std::uint8_t {
  null_value,
  boolean,
  integer,
  floating,
  string,
  array,
  object,
};

struct error {
  std::size_t offset = 0;
  std::string message;
};

template <class T>
using result = std::expected<T, error>;

class value;

class document {
 public:
  document() = default;
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  value root() const noexcept;
  std::size_t node_count() const noexcept;
  std::size_t capacity() const noexcept;

 private:
  friend class builder;
  friend class value;

  struct slice {
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
  };

  union payload {
    std::int64_t integer;
    double floating;
    slice range;
    payload() noexcept : integer(0) {}
  };

  struct node {
    payload data;
    kind type = kind::null_value;
    bool flag = false;
  };

  static_assert(sizeof(node) <= 16, "document node must stay compact");

  struct member {
    std::uint32_t key_offset = 0;
    std::uint32_t key_length = 0;
    std::uint32_t value_index = 0;
  };

  std::vector<node> nodes_;
  std::vector<std::uint32_t> elements_;
  std::vector<member> members_;
  std::vector<char> text_;
  std::uint32_t root_ = 0;
};

class value {
 public:
  value() noexcept = default;

  kind type() const noexcept;
  bool is_null() const noexcept;
  bool is_bool() const noexcept;
  bool is_int64() const noexcept;
  bool is_double() const noexcept;
  bool is_number() const noexcept;
  bool is_string() const noexcept;
  bool is_array() const noexcept;
  bool is_object() const noexcept;

  bool as_bool() const noexcept;
  std::int64_t as_int64() const noexcept;
  double as_double() const noexcept;
  std::string_view as_string() const noexcept;

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t index) const noexcept;
  std::string_view key_at(std::size_t index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;

 private:
  friend class document;
  friend class builder;

  value(const document* doc, std::uint32_t index) noexcept
      : doc_(doc), index_(index) {}

  const document::node* raw() const noexcept;
  std::string_view string_view_for(std::uint32_t offset, std::uint32_t length) const noexcept;
  std::string_view key_view(const document::member& member) const noexcept;
  const document::member* find_member(std::string_view key) const noexcept;

  const document* doc_ = nullptr;
  std::uint32_t index_ = 0;
};

class builder {
 public:
  builder();

  std::uint32_t make_null();
  std::uint32_t make_bool(bool value);
  std::uint32_t make_int64(std::int64_t value);
  std::uint32_t make_double(double value);
  std::uint32_t make_string(std::string_view value);

  struct object_entry {
    std::string_view key;
    std::uint32_t value;
  };

  void reserve(std::size_t nodes, std::size_t text_bytes = 0,
               std::size_t elements = 0, std::size_t members = 0);

  std::uint32_t make_array(std::vector<std::uint32_t> elements);
  std::uint32_t make_array_from(const std::uint32_t* elements,
                                std::size_t count);
  std::uint32_t make_object(std::vector<object_entry> members);
  std::uint32_t make_object_from(const object_entry* members,
                                 std::size_t count);

  document finish(std::uint32_t root_index);

 private:
  std::uint32_t push(document::node node);

  document doc_;
};

inline const document::node* value::raw() const noexcept {
  if (doc_ == nullptr || index_ >= doc_->nodes_.size()) {
    return nullptr;
  }
  return &doc_->nodes_[index_];
}

inline std::string_view value::string_view_for(std::uint32_t offset, std::uint32_t length) const noexcept {
  if (doc_ == nullptr || length == 0) {
    return {};
  }
  return std::string_view{doc_->text_.data() + offset, length};
}

inline std::string_view value::key_view(const document::member& member) const noexcept {
  return string_view_for(member.key_offset, member.key_length);
}

inline const document::member* value::find_member(std::string_view key) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return nullptr;
  }
  const auto base = static_cast<std::size_t>(node->data.range.offset);
  const auto count = node->data.range.length;
  const auto* entries = doc_->members_.data() + base;
  for (std::uint32_t i = 0; i < count; ++i) {
    const auto& member = entries[i];
    if (member.key_length != key.size()) {
      continue;
    }
    if (member.key_length == 0 || key_view(member) == key) {
      return &member;
    }
  }
  return nullptr;
}

inline kind value::type() const noexcept {
  const auto* node = raw();
  return node == nullptr ? kind::null_value : node->type;
}

inline bool value::is_null() const noexcept {
  return type() == kind::null_value;
}

inline bool value::is_bool() const noexcept {
  return type() == kind::boolean;
}

inline bool value::is_int64() const noexcept {
  return type() == kind::integer;
}

inline bool value::is_double() const noexcept {
  return type() == kind::floating;
}

inline bool value::is_number() const noexcept {
  const auto current = type();
  return current == kind::integer || current == kind::floating;
}

inline bool value::is_string() const noexcept {
  return type() == kind::string;
}

inline bool value::is_array() const noexcept {
  return type() == kind::array;
}

inline bool value::is_object() const noexcept {
  return type() == kind::object;
}

inline bool value::as_bool() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::boolean && node->flag;
}

inline std::int64_t value::as_int64() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::integer ? node->data.integer : 0;
}

inline double value::as_double() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0.0;
  }
  if (node->type == kind::floating) {
    return node->data.floating;
  }
  if (node->type == kind::integer) {
    return static_cast<double>(node->data.integer);
  }
  return 0.0;
}

inline std::string_view value::as_string() const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::string) {
    return {};
  }
  return string_view_for(node->data.range.offset, node->data.range.length);
}

inline std::size_t value::size() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0;
  }
  if (node->type == kind::array || node->type == kind::object || node->type == kind::string) {
    return node->data.range.length;
  }
  return 0;
}

inline bool value::empty() const noexcept {
  return size() == 0;
}

inline bool value::contains(std::string_view key) const noexcept {
  return find_member(key) != nullptr;
}

inline value value::operator[](std::string_view key) const noexcept {
  if (const auto* member = find_member(key)) {
    return value{doc_, member->value_index};
  }
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return {};
  }
  return value{doc_, 0};
}

inline value value::operator[](std::size_t index) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr) {
    return {};
  }
  if (node->type == kind::array) {
    if (index >= node->data.range.length) {
      return {};
    }
    const auto base = static_cast<std::size_t>(node->data.range.offset);
    return value{doc_, doc_->elements_[base + index]};
  }
  if (node->type == kind::object) {
    if (index >= node->data.range.length) {
      return {};
    }
    const auto base = static_cast<std::size_t>(node->data.range.offset);
    return value{doc_, doc_->members_[base + index].value_index};
  }
  return {};
}

inline std::string_view value::key_at(std::size_t index) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object ||
      index >= node->data.range.length) {
    return {};
  }
  const auto base = static_cast<std::size_t>(node->data.range.offset);
  return key_view(doc_->members_[base + index]);
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  if (const auto* member = find_member(key)) {
    return value{doc_, member->value_index};
  }
  return std::nullopt;
}

inline value document::root() const noexcept {
  if (nodes_.empty()) {
    return {};
  }
  return value{this, root_};
}

inline std::size_t document::node_count() const noexcept {
  return nodes_.size();
}

inline std::size_t document::capacity() const noexcept {
  return nodes_.capacity();
}

inline builder::builder() {
  doc_.nodes_.push_back(document::node{});
}

inline void builder::reserve(std::size_t nodes, std::size_t text_bytes,
                             std::size_t elements, std::size_t members) {
  if (nodes > doc_.nodes_.capacity()) {
    doc_.nodes_.reserve(nodes);
  }
  if (text_bytes > doc_.text_.capacity()) {
    doc_.text_.reserve(text_bytes);
  }
  if (elements > doc_.elements_.capacity()) {
    doc_.elements_.reserve(elements);
  }
  if (members > doc_.members_.capacity()) {
    doc_.members_.reserve(members);
  }
}

inline std::uint32_t builder::push(document::node node) {
  if (doc_.nodes_.empty()) {
    doc_.nodes_.push_back(document::node{});
  }
  doc_.nodes_.push_back(node);
  return static_cast<std::uint32_t>(doc_.nodes_.size() - 1);
}

inline std::uint32_t builder::make_null() {
  return push(document::node{});
}

inline std::uint32_t builder::make_bool(bool value) {
  document::node node;
  node.type = kind::boolean;
  node.flag = value;
  return push(node);
}

inline std::uint32_t builder::make_int64(std::int64_t value) {
  document::node node;
  node.type = kind::integer;
  node.data.integer = value;
  return push(node);
}

inline std::uint32_t builder::make_double(double value) {
  document::node node;
  node.type = kind::floating;
  node.data.floating = value;
  return push(node);
}

inline std::uint32_t builder::make_string(std::string_view value) {
  const auto offset = static_cast<std::uint32_t>(doc_.text_.size());
  if (!value.empty()) {
    doc_.text_.insert(doc_.text_.end(), value.data(), value.data() + value.size());
  }

  document::node node;
  node.type = kind::string;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(value.size());
  return push(node);
}

inline std::uint32_t builder::make_array(std::vector<std::uint32_t> elements) {
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  const auto count = elements.size();
  if (doc_.elements_.empty() && elements.capacity() > doc_.elements_.capacity()) {
    doc_.elements_ = std::move(elements);
  } else if (!elements.empty()) {
    doc_.elements_.insert(doc_.elements_.end(), elements.begin(), elements.end());
  }

  document::node node;
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::make_object(std::vector<object_entry> members) {
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  for (const auto& entry : members) {
    const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
    if (!entry.key.empty()) {
      doc_.text_.insert(doc_.text_.end(), entry.key.data(), entry.key.data() + entry.key.size());
    }
    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(entry.key.size());
    member.value_index = entry.value;
    doc_.members_.push_back(member);
  }

  document::node node;
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(members.size());
  return push(node);
}

inline std::uint32_t builder::make_array_from(const std::uint32_t* elements,
                                              std::size_t count) {
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  if (count != 0 && elements != nullptr) {
    doc_.elements_.insert(doc_.elements_.end(), elements, elements + count);
  }

  document::node node;
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::make_object_from(const object_entry* members,
                                               std::size_t count) {
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  if (members != nullptr) {
    for (std::size_t i = 0; i < count; ++i) {
      const object_entry& entry = members[i];
      const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
      if (!entry.key.empty()) {
        doc_.text_.insert(doc_.text_.end(), entry.key.data(),
                          entry.key.data() + entry.key.size());
      }
      document::member member;
      member.key_offset = key_offset;
      member.key_length = static_cast<std::uint32_t>(entry.key.size());
      member.value_index = entry.value;
      doc_.members_.push_back(member);
    }
  }

  document::node node;
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline document builder::finish(std::uint32_t root_index) {
  if (doc_.nodes_.empty()) {
    doc_.nodes_.push_back(document::node{});
  }
  doc_.root_ = root_index < doc_.nodes_.size() ? root_index : 0;
  return std::move(doc_);
}

}  // namespace reflect::engine
