module;

#include <algorithm>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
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

enum class error_code : std::uint16_t {
  syntax = 0,
  unexpected_eof,
  invalid_literal,
  invalid_string,
  invalid_escape,
  invalid_utf8,
  invalid_number,
  number_out_of_range,
  max_depth,
  trailing_data,
  type_mismatch,
  missing_key,
  missing_field,
  unknown_field,
  duplicate_key,
  out_of_range,
  invalid_pointer,
  conflict,
  custom,
};

inline constexpr std::string_view error_code_name(error_code code) noexcept {
  switch (code) {
    case error_code::syntax:
      return "syntax";
    case error_code::unexpected_eof:
      return "unexpected_eof";
    case error_code::invalid_literal:
      return "invalid_literal";
    case error_code::invalid_string:
      return "invalid_string";
    case error_code::invalid_escape:
      return "invalid_escape";
    case error_code::invalid_utf8:
      return "invalid_utf8";
    case error_code::invalid_number:
      return "invalid_number";
    case error_code::number_out_of_range:
      return "number_out_of_range";
    case error_code::max_depth:
      return "max_depth";
    case error_code::trailing_data:
      return "trailing_data";
    case error_code::type_mismatch:
      return "type_mismatch";
    case error_code::missing_key:
      return "missing_key";
    case error_code::missing_field:
      return "missing_field";
    case error_code::unknown_field:
      return "unknown_field";
    case error_code::duplicate_key:
      return "duplicate_key";
    case error_code::out_of_range:
      return "out_of_range";
    case error_code::invalid_pointer:
      return "invalid_pointer";
    case error_code::conflict:
      return "conflict";
    case error_code::custom:
      return "custom";
  }
  return "custom";
}

struct error {
  std::size_t offset = 0;
  std::string message;
  error_code code = error_code::syntax;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string path;

  error() = default;
  error(std::size_t offset_value, std::string message_value)
      : offset(offset_value), message(std::move(message_value)) {}
  error(std::size_t offset_value, std::string message_value,
        error_code code_value, std::uint32_t line_value = 0,
        std::uint32_t column_value = 0, std::string path_value = {})
      : offset(offset_value),
        message(std::move(message_value)),
        code(code_value),
        line(line_value),
        column(column_value),
        path(std::move(path_value)) {}
};

// Fill line/column (1-based) from the byte offset when not already set.
inline void locate_error(std::string_view input, error& value) noexcept {
  if (value.line != 0) {
    return;
  }
  const std::size_t limit =
      value.offset > input.size() ? input.size() : value.offset;
  std::uint32_t current_line = 1;
  std::size_t line_start = 0;
  for (std::size_t i = 0; i < limit; ++i) {
    if (input[i] == '\n') {
      ++current_line;
      line_start = i + 1;
    }
  }
  const std::size_t column = limit - line_start + 1;
  constexpr std::size_t column_limit =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  value.line = current_line;
  value.column = static_cast<std::uint32_t>(
      column > column_limit ? column_limit : column);
}

// Render a compact diagnostic with line/column, byte offset, optional path,
// and a caret line. Format-neutral: the engine only locates the reported byte.
inline std::string format_error(std::string_view input, const error& value) {
  std::string out;
  if (value.line != 0) {
    out += "line ";
    out += std::to_string(value.line);
    out += ", column ";
    out += std::to_string(value.column);
    out += " (byte ";
    out += std::to_string(value.offset);
    out += "): ";
  } else {
    out += "byte ";
    out += std::to_string(value.offset);
    out += ": ";
  }
  out += value.message;
  if (!value.path.empty()) {
    out += " at ";
    out += value.path;
  }
  const std::size_t offset =
      value.offset > input.size() ? input.size() : value.offset;
  std::size_t line_start = 0;
  for (std::size_t i = 0; i < offset; ++i) {
    if (input[i] == '\n') {
      line_start = i + 1;
    }
  }
  std::size_t line_end = input.find('\n', line_start);
  if (line_end == std::string_view::npos) {
    line_end = input.size();
  }
  if (line_end > line_start) {
    out += "\n  ";
    out.append(input.substr(line_start, line_end - line_start));
    out += "\n  ";
    const std::size_t caret = offset - line_start;
    out.append(caret, ' ');
    out += '^';
  }
  return out;
}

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
  std::size_t size() const noexcept;
  bool empty() const noexcept;
  kind type() const noexcept;
  bool contains(std::string_view key) const noexcept;
  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t index) const noexcept;
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept;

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
  template <std::integral I>
    requires(!std::same_as<std::remove_cv_t<I>, bool> &&
             !std::same_as<std::remove_cv_t<I>, char>)
  value operator[](I index) const noexcept {
    return (*this)[static_cast<std::size_t>(index)];
  }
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

  // Copies source bytes into the document text arena and returns the base
  // offset. String ranges created with make_string_range and
  // push_member_range refer to this arena and stay valid while the document
  // is alive, including across moves.
  std::uint32_t bind_source(std::string_view source);
  std::uint32_t make_string_range(std::uint32_t offset,
                                  std::uint32_t length);
  std::uint32_t append_text(std::string_view text);
  std::string_view text_view(std::uint32_t offset,
                             std::uint32_t length) const noexcept;

  // Direct append APIs avoid intermediate staging vectors. Marks snapshot
  // the current element or member store; callers append entries directly
  // only when no nested container appended to the same store in between.
  std::size_t element_mark() const noexcept;
  void push_element(std::uint32_t index);
  std::uint32_t element_at(std::size_t index) const noexcept;
  std::uint32_t make_array_since(std::size_t mark);

  std::size_t member_mark() const noexcept;
  void push_member(std::string_view key, std::uint32_t value);
  void push_member_range(std::uint32_t key_offset, std::uint32_t key_length,
                         std::uint32_t value);
  std::uint32_t make_object_since(std::size_t mark);

  struct range_entry {
    std::uint32_t key_offset = 0;
    std::uint32_t key_length = 0;
    std::uint32_t value_index = 0;
  };
  std::uint32_t make_object_from_ranges(const range_entry* entries,
                                        std::size_t count);

  // Read/patch accessors for members already appended to the document.
  std::size_t member_count() const noexcept;
  std::string_view member_key(std::size_t index) const noexcept;
  std::uint32_t member_key_offset(std::size_t index) const noexcept;
  std::uint32_t member_key_length(std::size_t index) const noexcept;
  std::uint32_t member_value_index(std::size_t index) const noexcept;
  void set_member_value_index(std::size_t index,
                              std::uint32_t value) noexcept;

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
  if (doc_ == nullptr || length == 0 || doc_->text_.empty() ||
      offset > doc_->text_.size() ||
      length > doc_->text_.size() - offset) {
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
  if (count == 0 || base > doc_->members_.size() ||
      count > doc_->members_.size() - base) {
    return nullptr;
  }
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
    const auto base = static_cast<std::size_t>(node->data.range.offset);
    const auto count = node->data.range.length;
    const std::size_t total = doc_->elements_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{doc_, doc_->elements_[base + index]};
  }
  if (node->type == kind::object) {
    const auto base = static_cast<std::size_t>(node->data.range.offset);
    const auto count = node->data.range.length;
    const std::size_t total = doc_->members_.size();
    if (index >= count || base > total || count > total - base) {
      return {};
    }
    return value{doc_, doc_->members_[base + index].value_index};
  }
  return {};
}

inline std::string_view value::key_at(std::size_t index) const noexcept {
  const auto* node = raw();
  if (doc_ == nullptr || node == nullptr || node->type != kind::object) {
    return {};
  }
  const auto base = static_cast<std::size_t>(node->data.range.offset);
  const auto count = node->data.range.length;
  const std::size_t total = doc_->members_.size();
  if (index >= count || base > total || count > total - base) {
    return {};
  }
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

inline std::size_t document::size() const noexcept {
  return root().size();
}

inline bool document::empty() const noexcept {
  return size() == 0;
}

inline kind document::type() const noexcept {
  return root().type();
}

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}

inline value document::operator[](std::string_view key) const noexcept {
  return root()[key];
}

inline value document::operator[](std::size_t index) const noexcept {
  return root()[index];
}

template <std::integral I>
  requires(!std::same_as<std::remove_cv_t<I>, bool> &&
           !std::same_as<std::remove_cv_t<I>, char>)
value document::operator[](I index) const noexcept {
  return (*this)[static_cast<std::size_t>(index)];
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
  if (elements == nullptr) {
    count = 0;
  }
  const auto offset = static_cast<std::uint32_t>(doc_.elements_.size());
  if (count != 0) {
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
  if (members == nullptr) {
    count = 0;
  }
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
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

  document::node node;
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::uint32_t builder::bind_source(std::string_view source) {
  const auto base = static_cast<std::uint32_t>(doc_.text_.size());
  if (!source.empty()) {
    doc_.text_.insert(doc_.text_.end(), source.data(),
                      source.data() + source.size());
  }
  return base;
}

inline std::uint32_t builder::make_string_range(std::uint32_t offset,
                                                std::uint32_t length) {
  document::node node;
  node.type = kind::string;
  node.data.range.offset = offset;
  node.data.range.length = length;
  return push(node);
}

inline std::uint32_t builder::append_text(std::string_view text) {
  const auto offset = static_cast<std::uint32_t>(doc_.text_.size());
  if (!text.empty()) {
    doc_.text_.insert(doc_.text_.end(), text.data(), text.data() + text.size());
  }
  return offset;
}

inline std::string_view builder::text_view(std::uint32_t offset,
                                           std::uint32_t length) const noexcept {
  if (length == 0 || offset > doc_.text_.size() ||
      length > doc_.text_.size() - offset) {
    return {};
  }
  return std::string_view{doc_.text_.data() + offset, length};
}

inline std::size_t builder::element_mark() const noexcept {
  return doc_.elements_.size();
}

inline void builder::push_element(std::uint32_t index) {
  doc_.elements_.push_back(index);
}

inline std::uint32_t builder::element_at(std::size_t index) const noexcept {
  return index < doc_.elements_.size() ? doc_.elements_[index] : 0;
}

inline std::uint32_t builder::make_array_since(std::size_t mark) {
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.elements_.size() ? doc_.elements_.size() - mark : 0;
  document::node node;
  node.type = kind::array;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::size_t builder::member_mark() const noexcept {
  return doc_.members_.size();
}

inline void builder::push_member(std::string_view key, std::uint32_t value) {
  const auto key_offset = static_cast<std::uint32_t>(doc_.text_.size());
  if (!key.empty()) {
    doc_.text_.insert(doc_.text_.end(), key.data(), key.data() + key.size());
  }
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = static_cast<std::uint32_t>(key.size());
  entry.value_index = value;
  doc_.members_.push_back(entry);
}

inline void builder::push_member_range(std::uint32_t key_offset,
                                       std::uint32_t key_length,
                                       std::uint32_t value) {
  document::member entry;
  entry.key_offset = key_offset;
  entry.key_length = key_length;
  entry.value_index = value;
  doc_.members_.push_back(entry);
}

inline std::uint32_t builder::make_object_since(std::size_t mark) {
  const auto offset = static_cast<std::uint32_t>(mark);
  const std::size_t count =
      mark <= doc_.members_.size() ? doc_.members_.size() - mark : 0;
  document::node node;
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::size_t builder::member_count() const noexcept {
  return doc_.members_.size();
}

inline std::uint32_t builder::make_object_from_ranges(
    const range_entry* entries, std::size_t count) {
  if (entries == nullptr) {
    count = 0;
  }
  const auto offset = static_cast<std::uint32_t>(doc_.members_.size());
  doc_.members_.reserve(doc_.members_.size() + count);
  for (std::size_t i = 0; i < count; ++i) {
    document::member entry;
    entry.key_offset = entries[i].key_offset;
    entry.key_length = entries[i].key_length;
    entry.value_index = entries[i].value_index;
    doc_.members_.push_back(entry);
  }
  document::node node;
  node.type = kind::object;
  node.data.range.offset = offset;
  node.data.range.length = static_cast<std::uint32_t>(count);
  return push(node);
}

inline std::string_view builder::member_key(std::size_t index) const noexcept {
  if (index >= doc_.members_.size()) {
    return {};
  }
  const document::member& entry = doc_.members_[index];
  if (entry.key_length == 0 || entry.key_offset > doc_.text_.size() ||
      entry.key_length > doc_.text_.size() - entry.key_offset) {
    return {};
  }
  return std::string_view{doc_.text_.data() + entry.key_offset,
                          entry.key_length};
}

inline std::uint32_t builder::member_key_offset(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].key_offset : 0;
}

inline std::uint32_t builder::member_key_length(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].key_length : 0;
}

inline std::uint32_t builder::member_value_index(std::size_t index) const noexcept {
  return index < doc_.members_.size() ? doc_.members_[index].value_index : 0;
}

inline void builder::set_member_value_index(std::size_t index,
                                            std::uint32_t value) noexcept {
  if (index < doc_.members_.size()) {
    doc_.members_[index].value_index = value;
  }
}

inline document builder::finish(std::uint32_t root_index) {
  if (doc_.nodes_.empty()) {
    doc_.nodes_.push_back(document::node{});
  }
  doc_.root_ = root_index < doc_.nodes_.size() ? root_index : 0;
  return std::move(doc_);
}

}  // namespace reflect::engine
