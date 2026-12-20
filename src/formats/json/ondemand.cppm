module;

#include <charconv>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

export module reflect.json.ondemand;

import reflect.engine;
import reflect.engine.reflection;
import reflect.json.scanner;
import reflect.simd;

export namespace reflect::json::ondemand {

class document;
class value;
class array_view;
class object_view;

namespace detail {
template <class T>
engine::result<T> read_ondemand(const value& input);
}

namespace detail {

template <class T>
inline constexpr bool unsupported = false;

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
struct optional_traits : std::false_type {};

template <class T>
struct optional_traits<std::optional<T>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_optional_v = optional_traits<T>::value;

template <class T>
struct vector_traits : std::false_type {};

template <class T, class Allocator>
struct vector_traits<std::vector<T, Allocator>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_vector_v = vector_traits<T>::value;

template <class T>
concept reflectable = requires(const T& value_ref) { reflect_fields(value_ref); };

template <class T>
using bare_t = std::remove_cvref_t<T>;

[[nodiscard]] inline std::unexpected<engine::error> failure(std::size_t offset,
                                                            std::string message) {
  return std::unexpected<engine::error>{
      engine::error{offset, std::move(message)}};
}

inline bool has_fraction_or_exponent(std::string_view lexeme) noexcept {
  for (const char c : lexeme) {
    if (c == '.' || c == 'e' || c == 'E') {
      return true;
    }
  }
  return false;
}

inline double parse_double_lexeme(std::string_view lexeme) noexcept {
  if (lexeme.empty()) {
    return 0.0;
  }
  std::int64_t integer = 0;
  if (!has_fraction_or_exponent(lexeme) &&
      reflect::simd::parse_i64_fast(lexeme.data(), lexeme.size(), integer)) {
    return static_cast<double>(integer);
  }
  double parsed = 0.0;
  const char* const first = lexeme.data();
  const char* const last = first + lexeme.size();
  const std::from_chars_result result =
      std::from_chars(first, last, parsed, std::chars_format::general);
  if (result.ec == std::errc{} && result.ptr == last) {
    return parsed;
  }
  if (result.ec == std::errc::result_out_of_range) {
    const bool negative = lexeme.front() == '-';
    bool underflow = false;
    const std::size_t exponent = lexeme.find_first_of("eE");
    if (exponent != std::string_view::npos) {
      if (exponent + 1 < lexeme.size() && lexeme[exponent + 1] == '-') {
        underflow = true;
      }
    } else if (lexeme.size() > 2 &&
               (lexeme[0] == '0' ||
                (lexeme[0] == '-' && lexeme.size() > 3 && lexeme[1] == '0')) &&
               lexeme.find('.') != std::string_view::npos) {
      underflow = true;
    }
    if (underflow) {
      return negative ? -0.0 : 0.0;
    }
    return negative ? -std::numeric_limits<double>::infinity()
                    : std::numeric_limits<double>::infinity();
  }
  return 0.0;
}

}  // namespace detail

// Convenience alias so callers may write `using reflect::json::ondemand::field`.
template <class T>
using field = reflect::engine::field<T>;

class document {
 public:
  document() = default;
  document(document&&) noexcept = default;
  document& operator=(document&&) noexcept = default;
  document(const document&) = delete;
  document& operator=(const document&) = delete;

  // Validate the full input and build a compact structural tape. No DOM
  // nodes or unescaped string copies are allocated.
  static engine::result<document> parse(std::string_view input);

  // Internal: used by owning_document after moving its backing storage.
  void rebind_input(std::string_view input) noexcept { input_ = input; }

  std::string_view input() const noexcept { return input_; }
  std::size_t size() const noexcept { return input_.size(); }
  bool empty() const noexcept { return input_.empty(); }
  bool valid() const noexcept { return !index_.empty(); }

  value root() const noexcept;
  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t index) const noexcept;
  value at(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;

  engine::kind type() const noexcept;
  std::string_view raw() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> to() const;

  const scanner::structural_index& index() const noexcept { return index_; }
  std::size_t token_count() const noexcept { return index_.size(); }

 private:
  friend class value;
  friend class array_view;
  friend class object_view;
  friend class owning_document;

  const scanner::token* token_at(std::uint32_t token_index) const noexcept {
    if (token_index >= index_.size()) {
      return nullptr;
    }
    return &index_.at(token_index);
  }

  std::string_view slice(const scanner::token& item) const noexcept {
    return input_.substr(item.begin,
                         static_cast<std::size_t>(item.end - item.begin));
  }

  std::string_view decode_token(const scanner::token& item) const;
  std::string_view string_content(const scanner::token& item) const;

  std::string_view input_;
  scanner::structural_index index_;
  mutable std::deque<std::string> scratch_;
};

class value {
 public:
  value() noexcept = default;
  value(const document* doc, std::uint32_t token_index) noexcept
      : doc_(doc), index_(token_index) {}

  bool valid() const noexcept { return token() != nullptr; }
  bool failed() const noexcept { return !valid(); }
  std::size_t offset() const noexcept;

  engine::kind type() const noexcept;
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

  engine::result<std::string_view> get_string() const;
  engine::result<std::int64_t> get_int64() const;
  engine::result<double> get_double() const;

  std::string_view raw() const noexcept;
  std::string_view raw_string() const noexcept;
  std::string_view raw_json_token() const noexcept { return raw(); }

  std::size_t size() const noexcept;
  bool empty() const noexcept;
  bool contains(std::string_view key) const noexcept;

  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t element_index) const noexcept;
  value at(std::string_view pointer) const noexcept;
  std::string_view key_at(std::size_t member_index) const noexcept;
  std::optional<value> find(std::string_view key) const noexcept;

  array_view elements() const noexcept;
  object_view members() const noexcept;
  object_view items() const noexcept;

  template <class T>
  engine::result<T> get() const;
  template <class T>
  engine::result<T> to() const;

 private:
  friend class document;
  friend class array_view;
  friend class object_view;
  friend struct member_view;

  const scanner::token* token() const noexcept;

  const document* doc_ = nullptr;
  std::uint32_t index_ = 0;
};

struct member_view {
  std::string_view key;
  reflect::json::ondemand::value value;
};

class array_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    value operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return doc_ == other.doc_ && index_ == other.index_ &&
             end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class array_view;
    iterator(const document* doc, std::uint32_t index,
             std::uint32_t end) noexcept
        : doc_(doc), index_(index), end_(end) {}
    const document* doc_ = nullptr;
    std::uint32_t index_ = 0;
    std::uint32_t end_ = 0;
  };

  array_view() noexcept = default;
  iterator begin() const noexcept {
    return iterator(doc_, first_, end_);
  }
  iterator end() const noexcept { return iterator(doc_, end_, end_); }
  std::size_t size() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }

 private:
  friend class value;
  array_view(const document* doc, std::uint32_t first, std::uint32_t end,
             std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  std::uint32_t first_ = 0;
  std::uint32_t end_ = 0;
  std::uint32_t count_ = 0;
};

class object_view {
 public:
  class iterator {
   public:
    iterator() noexcept = default;

    member_view operator*() const noexcept;
    iterator& operator++() noexcept;
    bool operator==(const iterator& other) const noexcept {
      return doc_ == other.doc_ && key_ == other.key_ && end_ == other.end_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class object_view;
    iterator(const document* doc, std::uint32_t key,
             std::uint32_t end) noexcept
        : doc_(doc), key_(key), end_(end) {}
    const document* doc_ = nullptr;
    std::uint32_t key_ = 0;
    std::uint32_t end_ = 0;
  };

  object_view() noexcept = default;
  iterator begin() const noexcept {
    return iterator(doc_, first_, end_);
  }
  iterator end() const noexcept { return iterator(doc_, end_, end_); }
  std::size_t size() const noexcept { return count_; }
  bool empty() const noexcept { return count_ == 0; }

 private:
  friend class value;
  object_view(const document* doc, std::uint32_t first, std::uint32_t end,
              std::uint32_t count) noexcept
      : doc_(doc), first_(first), end_(end), count_(count) {}
  const document* doc_ = nullptr;
  std::uint32_t first_ = 0;
  std::uint32_t end_ = 0;
  std::uint32_t count_ = 0;
};

class owning_document {
 public:
  owning_document() = default;
  owning_document(const owning_document&) = delete;
  owning_document& operator=(const owning_document&) = delete;
  owning_document(owning_document&& other) noexcept
      : storage_(std::move(other.storage_)),
        document_(std::move(other.document_)) {
    document_.rebind_input(storage_);
  }
  owning_document& operator=(owning_document&& other) noexcept {
    if (this != &other) {
      storage_ = std::move(other.storage_);
      document_ = std::move(other.document_);
      document_.rebind_input(storage_);
    }
    return *this;
  }

  std::string_view input() const noexcept { return storage_; }
  std::size_t size() const noexcept { return storage_.size(); }
  bool empty() const noexcept { return storage_.empty(); }
  value root() const noexcept { return document_.root(); }
  value operator[](std::string_view key) const noexcept {
    return document_[key];
  }
  value operator[](std::size_t index) const noexcept {
    return document_[index];
  }
  value at(std::string_view pointer) const noexcept {
    return document_.at(pointer);
  }
  bool contains(std::string_view key) const noexcept {
    return document_.contains(key);
  }
  engine::kind type() const noexcept { return document_.type(); }
  std::string_view raw() const noexcept { return document_.raw(); }
  template <class T>
  engine::result<T> get() const {
    return document_.template get<T>();
  }
  template <class T>
  engine::result<T> to() const {
    return document_.template get<T>();
  }
  const document& as_document() const noexcept { return document_; }
  document& as_document() noexcept { return document_; }

 private:
  friend engine::result<owning_document> parse_owning(std::string input);
  std::string storage_;
  document document_;
};

// ---------------------------------------------------------------------------
// value definitions

inline const scanner::token* value::token() const noexcept {
  if (doc_ == nullptr) {
    return nullptr;
  }
  return doc_->token_at(index_);
}

inline std::size_t value::offset() const noexcept {
  const scanner::token* item = token();
  return item == nullptr ? 0 : static_cast<std::size_t>(item->begin);
}

inline engine::kind value::type() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr) {
    return engine::kind::null_value;
  }
  switch (item->kind) {
    case scanner::token_kind::null_value:
      return engine::kind::null_value;
    case scanner::token_kind::false_value:
    case scanner::token_kind::true_value:
      return engine::kind::boolean;
    case scanner::token_kind::number: {
      const std::string_view text = doc_->slice(*item);
      if (!detail::has_fraction_or_exponent(text)) {
        std::int64_t parsed = 0;
        if (reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
          return engine::kind::integer;
        }
      }
      return engine::kind::floating;
    }
    case scanner::token_kind::string:
    case scanner::token_kind::string_escaped:
      return engine::kind::string;
    case scanner::token_kind::array:
      return engine::kind::array;
    case scanner::token_kind::object:
      return engine::kind::object;
  }
  return engine::kind::null_value;
}

inline bool value::is_null() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::null_value;
}

inline bool value::is_bool() const noexcept {
  const scanner::token* item = token();
  return item != nullptr &&
         (item->kind == scanner::token_kind::true_value ||
          item->kind == scanner::token_kind::false_value);
}

inline bool value::is_int64() const noexcept {
  return type() == engine::kind::integer;
}

inline bool value::is_double() const noexcept {
  return type() == engine::kind::floating;
}

inline bool value::is_number() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::number;
}

inline bool value::is_string() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->is_string();
}

inline bool value::is_array() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::array;
}

inline bool value::is_object() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::object;
}

inline bool value::as_bool() const noexcept {
  const scanner::token* item = token();
  return item != nullptr && item->kind == scanner::token_kind::true_value;
}

inline std::int64_t value::as_int64() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0;
  }
  const std::string_view text = doc_->slice(*item);
  std::int64_t parsed = 0;
  if (!reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
    return 0;
  }
  return parsed;
}

inline double value::as_double() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return 0.0;
  }
  return detail::parse_double_lexeme(doc_->slice(*item));
}

inline std::string_view value::as_string() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || !item->is_string()) {
    return {};
  }
  return doc_->string_content(*item);
}

inline engine::result<std::string_view> value::get_string() const {
  if (!is_string()) {
    return detail::failure(offset(), "expected string");
  }
  return as_string();
}

inline engine::result<std::int64_t> value::get_int64() const {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::number) {
    return detail::failure(offset(), "expected integer");
  }
  const std::string_view text = doc_->slice(*item);
  if (detail::has_fraction_or_exponent(text)) {
    return detail::failure(static_cast<std::size_t>(item->begin),
                           "expected integer");
  }
  std::int64_t parsed = 0;
  if (!reflect::simd::parse_i64_fast(text.data(), text.size(), parsed)) {
    return detail::failure(static_cast<std::size_t>(item->begin),
                           "integer out of range");
  }
  return parsed;
}

inline engine::result<double> value::get_double() const {
  if (!is_number()) {
    return detail::failure(offset(), "expected number");
  }
  const double parsed = as_double();
  if (!std::isfinite(parsed)) {
    return detail::failure(offset(), "number out of range");
  }
  return parsed;
}

inline std::string_view value::raw() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr) {
    return {};
  }
  return doc_->slice(*item);
}

inline std::string_view value::raw_string() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || !item->is_string()) {
    return {};
  }
  return doc_->input_.substr(
      item->begin + 1, static_cast<std::size_t>(item->end - item->begin - 2));
}

inline std::size_t value::size() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || !item->is_container()) {
    return 0;
  }
  return item->count;
}

inline bool value::empty() const noexcept { return size() == 0; }

inline value value::operator[](std::string_view key) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  const std::uint32_t end = item->subtree_end;
  while (current < end) {
    const scanner::token* key_token = doc_->token_at(current);
    const scanner::token* value_token = doc_->token_at(current + 1);
    if (key_token == nullptr || value_token == nullptr) {
      return {};
    }
    bool matches = false;
    if (key_token->kind == scanner::token_kind::string) {
      const std::string_view stored = doc_->input_.substr(
          key_token->begin + 1,
          static_cast<std::size_t>(key_token->end - key_token->begin - 2));
      matches = stored == key;
    } else {
      matches = doc_->string_content(*key_token) == key;
    }
    if (matches) {
      return value(doc_, current + 1);
    }
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  return {};
}

inline value value::operator[](std::size_t element_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array ||
      element_index >= item->count) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  for (std::size_t i = 0; i < element_index; ++i) {
    const scanner::token* child = doc_->token_at(current);
    if (child == nullptr) {
      return {};
    }
    current = child->is_container() ? child->subtree_end : current + 1;
  }
  return value(doc_, current);
}

inline bool value::contains(std::string_view key) const noexcept {
  return find(key).has_value();
}

inline std::optional<value> value::find(std::string_view key) const noexcept {
  value found = (*this)[key];
  if (!found.valid()) {
    return std::nullopt;
  }
  return found;
}

inline value value::at(std::string_view pointer) const noexcept {
  if (!valid()) {
    return {};
  }
  if (pointer.empty()) {
    return *this;
  }
  if (pointer.front() != '/') {
    return {};
  }
  value current = *this;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end =
        slash == std::string_view::npos ? pointer.size() : slash;
    const std::string_view raw_segment =
        pointer.substr(position, end - position);
    std::string decoded;
    std::string_view segment = raw_segment;
    if (raw_segment.find('~') != std::string_view::npos) {
      decoded.reserve(raw_segment.size());
      for (std::size_t i = 0; i < raw_segment.size(); ++i) {
        if (raw_segment[i] == '~') {
          if (i + 1 >= raw_segment.size()) {
            return {};
          }
          const char code = raw_segment[++i];
          if (code == '0') {
            decoded.push_back('~');
          } else if (code == '1') {
            decoded.push_back('/');
          } else {
            return {};
          }
        } else {
          decoded.push_back(raw_segment[i]);
        }
      }
      segment = decoded;
    }
    if (current.is_object()) {
      current = current[segment];
    } else if (current.is_array()) {
      if (segment.empty() ||
          (segment.size() > 1 && segment.front() == '0')) {
        return {};
      }
      std::size_t element_index = 0;
      for (const char c : segment) {
        if (c < '0' || c > '9') {
          return {};
        }
        const std::size_t digit = static_cast<std::size_t>(c - '0');
        if (element_index >
            (std::numeric_limits<std::size_t>::max() - digit) / 10) {
          return {};
        }
        element_index = element_index * 10 + digit;
      }
      current = current[element_index];
    } else {
      return {};
    }
    if (!current.valid()) {
      return {};
    }
    if (slash == std::string_view::npos) {
      break;
    }
    position = slash + 1;
  }
  return current;
}

inline std::string_view value::key_at(
    std::size_t member_index) const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object ||
      member_index >= item->count) {
    return {};
  }
  std::uint32_t current = index_ + 1;
  for (std::size_t i = 0; i < member_index; ++i) {
    const scanner::token* value_token = doc_->token_at(current + 1);
    if (value_token == nullptr) {
      return {};
    }
    current = value_token->is_container() ? value_token->subtree_end
                                          : current + 2;
  }
  const scanner::token* key_token = doc_->token_at(current);
  if (key_token == nullptr) {
    return {};
  }
  return doc_->string_content(*key_token);
}

inline array_view value::elements() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::array) {
    return array_view{};
  }
  return array_view(doc_, index_ + 1, item->subtree_end, item->count);
}

inline object_view value::members() const noexcept {
  const scanner::token* item = token();
  if (item == nullptr || item->kind != scanner::token_kind::object) {
    return object_view{};
  }
  return object_view(doc_, index_ + 1, item->subtree_end, item->count);
}

inline object_view value::items() const noexcept { return members(); }

inline value array_view::iterator::operator*() const noexcept {
  return value(doc_, index_);
}

inline array_view::iterator& array_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && index_ < end_) {
    const scanner::token* item = doc_->token_at(index_);
    if (item != nullptr && item->is_container()) {
      index_ = item->subtree_end;
    } else {
      ++index_;
    }
  }
  return *this;
}

inline member_view object_view::iterator::operator*() const noexcept {
  const scanner::token* key_token = doc_->token_at(key_);
  const std::string_view key =
      key_token == nullptr ? std::string_view{} : doc_->string_content(*key_token);
  return member_view{key, value(doc_, key_ + 1)};
}

inline object_view::iterator& object_view::iterator::operator++() noexcept {
  if (doc_ != nullptr && key_ < end_) {
    const scanner::token* value_token = doc_->token_at(key_ + 1);
    if (value_token == nullptr) {
      key_ = end_;
    } else if (value_token->is_container()) {
      key_ = value_token->subtree_end;
    } else {
      key_ += 2;
    }
  }
  return *this;
}

template <class T>
engine::result<T> value::get() const {
  return detail::read_ondemand<T>(*this);
}

template <class T>
engine::result<T> value::to() const {
  return detail::read_ondemand<T>(*this);
}

// ---------------------------------------------------------------------------
// document definitions

inline std::string_view document::decode_token(
    const scanner::token& item) const {
  const std::string_view body = input_.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
  scratch_.emplace_back();
  std::string& storage = scratch_.back();
  storage.reserve(body.size());
  engine::error error;
  if (!scanner::decode_string(body, static_cast<std::size_t>(item.begin) + 1,
                              storage, error)) {
    scratch_.pop_back();
    return {};
  }
  return storage;
}

inline std::string_view document::string_content(
    const scanner::token& item) const {
  if (item.kind == scanner::token_kind::string_escaped) {
    return decode_token(item);
  }
  return input_.substr(
      item.begin + 1,
      static_cast<std::size_t>(item.end - item.begin - 2));
}

inline engine::result<document> document::parse(std::string_view input) {
  engine::result<scanner::structural_index> built = scanner::build(input);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  document doc;
  doc.input_ = input;
  doc.index_ = std::move(*built);
  return doc;
}

inline value document::root() const noexcept {
  if (index_.empty()) {
    return {};
  }
  return value(this, 0);
}

inline value document::operator[](std::string_view key) const noexcept {
  return root()[key];
}

inline value document::operator[](std::size_t index) const noexcept {
  return root()[index];
}

inline value document::at(std::string_view pointer) const noexcept {
  return root().at(pointer);
}

inline bool document::contains(std::string_view key) const noexcept {
  return root().contains(key);
}

inline engine::kind document::type() const noexcept { return root().type(); }

inline std::string_view document::raw() const noexcept { return root().raw(); }

template <class T>
engine::result<T> document::get() const {
  return root().template get<T>();
}

template <class T>
engine::result<T> document::to() const {
  return root().template get<T>();
}

inline engine::result<document> parse(std::string_view input) {
  return document::parse(input);
}

inline engine::result<owning_document> parse_owning(std::string input) {
  engine::result<document> parsed = document::parse(std::string_view{input});
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  owning_document out;
  out.storage_ = std::move(input);
  out.document_ = std::move(*parsed);
  out.document_.rebind_input(out.storage_);
  return out;
}

// ---------------------------------------------------------------------------
// Typed extraction

namespace detail {

template <class T>
engine::result<T> read_ondemand(const value& input) {
  using bare = bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (!input.is_bool()) {
      return failure(input.offset(), "expected boolean");
    }
    return static_cast<T>(input.as_bool());
  } else if constexpr (std::is_integral_v<bare> &&
                       !std::is_same_v<bare, bool>) {
    engine::result<std::int64_t> raw_result = input.get_int64();
    if (!raw_result) {
      return failure(raw_result.error().offset, raw_result.error().message);
    }
    const std::int64_t raw = *raw_result;
    if constexpr (std::is_signed_v<bare>) {
      if (raw < static_cast<std::int64_t>(std::numeric_limits<bare>::min()) ||
          raw > static_cast<std::int64_t>(std::numeric_limits<bare>::max())) {
        return failure(input.offset(), "integer out of range");
      }
    } else {
      if (raw < 0 ||
          static_cast<std::uint64_t>(raw) >
              static_cast<std::uint64_t>(std::numeric_limits<bare>::max())) {
        return failure(input.offset(), "integer out of range");
      }
    }
    return static_cast<T>(raw);
  } else if constexpr (std::is_floating_point_v<bare>) {
    engine::result<double> raw_result = input.get_double();
    if (!raw_result) {
      return failure(raw_result.error().offset, raw_result.error().message);
    }
    const bare narrowed = static_cast<bare>(*raw_result);
    if (!std::isfinite(static_cast<double>(narrowed))) {
      return failure(input.offset(), "number out of range");
    }
    return narrowed;
  } else if constexpr (std::is_same_v<bare, std::string>) {
    if (!input.is_string()) {
      return failure(input.offset(), "expected string");
    }
    return T{input.as_string()};
  } else if constexpr (std::is_same_v<bare, std::string_view>) {
    if (!input.is_string()) {
      return failure(input.offset(), "expected string");
    }
    return T{input.as_string()};
  } else if constexpr (is_optional_v<bare>) {
    using inner_type = typename optional_traits<bare>::value_type;
    if (!input.valid()) {
      return failure(input.offset(), "missing value");
    }
    if (input.is_null()) {
      return T{std::nullopt};
    }
    engine::result<inner_type> inner = read_ondemand<inner_type>(input);
    if (!inner) {
      return failure(inner.error().offset, inner.error().message);
    }
    return T{std::move(*inner)};
  } else if constexpr (is_vector_v<bare>) {
    using element_type = typename vector_traits<bare>::value_type;
    if (!input.is_array()) {
      return failure(input.offset(), "expected array");
    }
    T out{};
    out.reserve(input.size());
    for (const value element : input.elements()) {
      engine::result<element_type> parsed =
          read_ondemand<element_type>(element);
      if (!parsed) {
        return failure(parsed.error().offset, parsed.error().message);
      }
      out.push_back(std::move(*parsed));
    }
    return out;
  } else if constexpr (reflectable<bare>) {
    if (!input.is_object()) {
      return failure(input.offset(), "expected object");
    }
    bare out{};
    const auto& descriptors = reflect_fields(out);
    engine::error current;
    bool ok = true;
    std::apply(
        [&](const auto&... descriptor) {
          auto convert_field = [&](const auto& item) {
            if (!ok) {
              return;
            }
            using member_type =
                std::remove_cvref_t<decltype(out.*(item.member))>;
            std::optional<value> found = input.find(item.name);
            if (!found.has_value()) {
              if constexpr (!is_optional_v<member_type>) {
                current.offset = input.offset();
                current.message = "missing field '";
                current.message.append(item.name.data(), item.name.size());
                current.message += "'";
                ok = false;
              }
              return;
            }
            engine::result<member_type> parsed =
                read_ondemand<member_type>(*found);
            if (!parsed) {
              current.offset = parsed.error().offset;
              current.message = "field '";
              current.message.append(item.name.data(), item.name.size());
              current.message += "': ";
              current.message += parsed.error().message;
              ok = false;
              return;
            }
            out.*(item.member) = std::move(*parsed);
          };
          (convert_field(descriptor), ...);
        },
        descriptors);
    if (!ok) {
      return std::unexpected<engine::error>{std::move(current)};
    }
    return out;
  } else {
    static_assert(unsupported<bare>,
                  "type is not supported by on-demand reflection");
    return failure(input.offset(), "type is not supported by reflection");
  }
}

}  // namespace detail

template <class T>
engine::result<T> parse(std::string_view input) {
  engine::result<document> doc = document::parse(input);
  if (!doc) {
    return std::unexpected<engine::error>{std::move(doc.error())};
  }
  return doc->root().template get<T>();
}

}  // namespace reflect::json::ondemand
