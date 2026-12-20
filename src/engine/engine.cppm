module;

#include <cstddef>
#include <cstdint>
#include <expected>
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

 private:
  friend class builder;
  friend class value;

  struct node {
    kind type = kind::null_value;
    bool boolean = false;
    std::int64_t integer = 0;
    double floating = 0.0;
    std::uint32_t offset = 0;
    std::uint32_t length = 0;
  };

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

 private:
  friend class document;
  friend class builder;

  value(const document* doc, std::uint32_t index) noexcept
      : doc_(doc), index_(index) {}

  const document::node* raw() const noexcept;
  std::string_view string_view_for(std::uint32_t offset, std::uint32_t length) const noexcept;
  std::string_view key_view(const document::member& member) const noexcept;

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

  std::uint32_t make_array(std::vector<std::uint32_t> elements);
  std::uint32_t make_object(std::vector<object_entry> members);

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
  return node != nullptr && node->type == kind::boolean && node->boolean;
}

inline std::int64_t value::as_int64() const noexcept {
  const auto* node = raw();
  return node != nullptr && node->type == kind::integer ? node->integer : 0;
}

inline double value::as_double() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0.0;
  }
  if (node->type == kind::floating) {
    return node->floating;
  }
  if (node->type == kind::integer) {
    return static_cast<double>(node->integer);
  }
  return 0.0;
}

inline std::string_view value::as_string() const noexcept {
  const auto* node = raw();
  if (node == nullptr || node->type != kind::string) {
    return {};
  }
  return string_view_for(node->offset, node->length);
}

inline std::size_t value::size() const noexcept {
  const auto* node = raw();
  if (node == nullptr) {
    return 0;
  }
  if (node->type == kind::array || node->type == kind::object || node->type == kind::string) {
    return node->length;
  }
  return 0;
}

inline bool value::empty() const noexcept {
  return size() == 0;
}

inline bool value::contains(std::string_view key) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return false;
  }
  const auto base = static_cast<std::size_t>(node->offset);
  for (std::uint32_t i = 0; i < node->length; ++i) {
    if (key_view(doc_->members_[base + i]) == key) {
      return true;
    }
  }
  return false;
}

inline value value::operator[](std::string_view key) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return {};
  }
  const auto base = static_cast<std::size_t>(node->offset);
  for (std::uint32_t i = 0; i < node->length; ++i) {
    const auto& member = doc_->members_[base + i];
    if (key_view(member) == key) {
      return value{doc_, member.value_index};
    }
  }
  return value{doc_, 0};
}

inline value value::operator[](std::size_t index) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || index >= node->length) {
    return {};
  }
  if (node->type == kind::array) {
    return value{doc_, doc_->elements_[static_cast<std::size_t>(node->offset) + index]};
  }
  if (node->type == kind::object) {
    return value{doc_, doc_->members_[static_cast<std::size_t>(node->offset) + index].value_index};
  }
  return {};
}

inline std::string_view value::key_at(std::size_t index) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object || index >= node->length) {
    return {};
  }
  return key_view(doc_->members_[static_cast<std::size_t>(node->offset) + index]);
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

inline builder::builder() {
  doc_.nodes_.push_back(document::node{});
}

inline std::uint32_t builder::push(document::node node) {
  doc_.nodes_.push_back(node);
  return static_cast<std::uint32_t>(doc_.nodes_.size() - 1);
}

inline std::uint32_t builder::make_null() {
  return push(document::node{});
}

inline std::uint32_t builder::make_bool(bool value) {
  document::node node;
  node.type = kind::boolean;
  node.boolean = value;
  return push(node);
}

inline std::uint32_t builder::make_int64(std::int64_t value) {
  document::node node;
  node.type = kind::integer;
  node.integer = value;
  return push(node);
}

inline std::uint32_t builder::make_double(double value) {
  document::node node;
  node.type = kind::floating;
  node.floating = value;
  return push(node);
}

inline std::uint32_t builder::make_string(std::string_view value) {
  const auto offset = static_cast<std::uint32_t>(doc_.text_.size());
  doc_.text_.insert(doc_.text_.end(), value.begin(), value.end());

  document::node node;
  node.type = kind::string;
  node.offset = offset;
  node.length = static_cast<std::uint32_t>(value.size());
  return push(node);
}

inline std::uint32_t builder::make_array(std::vector<std::uint32_t> elements) {
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  doc_.elements_.insert(doc_.elements_.end(), elements.begin(), elements.end());

  document::node node;
  node.type = kind::array;
  node.offset = offset;
  node.length = static_cast<std::uint32_t>(elements.size());
  return push(node);
}

inline std::uint32_t builder::make_object(std::vector<object_entry> members) {
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  for (const auto& entry : members) {
    const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
    doc_.text_.insert(doc_.text_.end(), entry.key.begin(), entry.key.end());

    document::member member;
    member.key_offset = key_offset;
    member.key_length = static_cast<std::uint32_t>(entry.key.size());
    member.value_index = entry.value;
    doc_.members_.push_back(member);
  }

  document::node node;
  node.type = kind::object;
  node.offset = offset;
  node.length = static_cast<std::uint32_t>(members.size());
  return push(node);
}

inline document builder::finish(std::uint32_t root_index) {
  doc_.root_ = root_index < doc_.nodes_.size() ? root_index : 0;
  return std::move(doc_);
}

}  // namespace reflect::engine
