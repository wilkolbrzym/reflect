module;

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

export module reflect.json.dom;

import reflect.engine;
import reflect.engine.format;
import reflect.json.parser;
import reflect.json.stream;
import reflect.json.validate;

export namespace reflect::json::dom {

inline constexpr std::size_t padded_bytes = 64;

namespace detail {

// Readable zero bytes returned by default-constructed padded inputs.
inline constexpr char zero_padding[padded_bytes] = {};

}  // namespace detail

// Owning byte buffer that guarantees `padded_bytes` readable zero bytes
// immediately after size(): data()[size()..size() + padded_bytes - 1] are
// valid to read and equal to 0. The logical content is size() bytes and
// excludes the padding. Copy construction is intentionally disabled because
// the buffer owns its storage; use copy() or assign() to clone bytes.
//
// assign() and reserve() reuse the existing allocation when possible, so a
// long-lived padded_string can stage a series of inputs without reallocating.
// Allocating constructors, assign(), and reserve() can throw std::bad_alloc or
// std::length_error; a throwing assign() leaves the previous size, content,
// and zero padding unchanged. Malformed input bytes are never inspected by
// this type.
class padded_string {
 public:
  static constexpr std::size_t padding_bytes = padded_bytes;

  padded_string() noexcept = default;
  explicit padded_string(std::string_view bytes) { assign(bytes); }
  padded_string(padded_string&& other) noexcept
      : storage_(std::move(other.storage_)), size_(other.size_) {
    other.size_ = 0;
    other.storage_.clear();
  }
  padded_string& operator=(padded_string&& other) noexcept {
    if (this != &other) {
      storage_ = std::move(other.storage_);
      size_ = other.size_;
      other.size_ = 0;
      other.storage_.clear();
    }
    return *this;
  }
  padded_string(const padded_string&) = delete;
  padded_string& operator=(const padded_string&) = delete;

  static padded_string copy(std::string_view bytes) {
    return padded_string{bytes};
  }

  // Takes ownership of an existing string buffer when it already has room for
  // the padding; otherwise copies the bytes into a freshly padded allocation.
  static padded_string take(std::string bytes) {
    padded_string out;
    out.assign_take(std::move(bytes));
    return out;
  }

  // Replaces the content and keeps the existing allocation when its padded
  // capacity is already large enough. The padding is always zero-filled.
  // If an allocation fails, the previous size, content, and zero padding are
  // left unchanged.
  void assign(std::string_view bytes) {
    if (bytes.empty()) {
      if (!storage_.empty()) {
        if (storage_.capacity() < padding_bytes) {
          std::string replacement(padding_bytes, '\0');
          storage_.swap(replacement);
        } else {
          storage_.resize(padding_bytes);
          std::memset(storage_.data(), 0, padding_bytes);
        }
      }
      size_ = 0;
      return;
    }
    if (bytes.size() > storage_.max_size() - padding_bytes) {
      throw std::length_error("padded_string capacity overflow");
    }
    if (aliases_storage(bytes)) {
      const std::string staged{bytes};
      assign(std::string_view{staged});
      return;
    }
    const std::size_t padded_size = bytes.size() + padding_bytes;
    if (storage_.capacity() >= padded_size) {
      // Resizing inside the existing capacity does not allocate. Update size_
      // only after the content and zero padding are in place.
      storage_.resize(padded_size);
      std::memcpy(storage_.data(), bytes.data(), bytes.size());
      std::memset(storage_.data() + bytes.size(), 0, padding_bytes);
      size_ = bytes.size();
      return;
    }
    // Build the complete padded buffer before swapping it in so a failed
    // allocation leaves the previous value intact.
    std::string replacement;
    replacement.reserve(padded_size);
    replacement.assign(bytes);
    replacement.append(padding_bytes, '\0');
    storage_.swap(replacement);
    size_ = bytes.size();
  }

  // Ensures the next assign() of at most `bytes` bytes does not reallocate.
  void reserve(std::size_t bytes) {
    if (bytes == 0) {
      return;
    }
    if (bytes > storage_.max_size() - padding_bytes) {
      throw std::length_error("padded_string capacity overflow");
    }
    storage_.reserve(bytes + padding_bytes);
  }

  void clear() noexcept {
    size_ = 0;
    if (!storage_.empty()) {
      storage_.resize(padding_bytes);
      std::memset(storage_.data(), 0, padding_bytes);
    }
  }

  const char* data() const noexcept {
    return storage_.empty() ? detail::zero_padding : storage_.data();
  }
  std::size_t size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  // Logical input capacity excluding the fixed padding.
  std::size_t capacity() const noexcept {
    return storage_.capacity() <= padding_bytes
               ? std::size_t{0}
               : storage_.capacity() - padding_bytes;
  }
  // First padding byte; `padding_bytes` zero bytes are readable from here.
  const char* padding() const noexcept { return data() + size_; }
  std::string_view view() const noexcept { return {data(), size_}; }

 private:
  bool aliases_storage(std::string_view bytes) const noexcept {
    if (bytes.empty() || storage_.empty()) {
      return false;
    }
    const std::less<const char*> before;
    const char* const storage_begin = storage_.data();
    const char* const storage_end = storage_begin + storage_.size();
    const char* const bytes_begin = bytes.data();
    const char* const bytes_end = bytes_begin + bytes.size();
    return !before(bytes_end, storage_begin) &&
           !before(storage_end, bytes_begin);
  }

  void assign_take(std::string bytes) {
    if (bytes.empty()) {
      assign(std::string_view{});
      return;
    }
    const std::size_t logical = bytes.size();
    if (logical <= bytes.max_size() - padding_bytes &&
        bytes.capacity() >= logical + padding_bytes) {
      bytes.append(padding_bytes, '\0');
      storage_ = std::move(bytes);
      size_ = logical;
      return;
    }
    assign(std::string_view{bytes});
  }

  std::string storage_;
  std::size_t size_ = 0;
};

// Borrowed view of padded bytes. The view stores only a pointer and size.
//
// Safety contract: for a non-empty borrowed view every byte in
// [data(), data() + size() + padded_bytes) must be readable, and the
// `padded_bytes` bytes at padding() must be readable (their value is not
// required to be zero, but padded_string and padded_string_view default
// storage provide zero padding). Use borrow(data, size) only when the backing
// buffer satisfies that contract; a plain std::string_view does not in
// general, so no implicit conversion from it is provided.
class padded_string_view {
 public:
  static constexpr std::size_t padding_bytes = padded_bytes;

  padded_string_view() noexcept = default;
  padded_string_view(const padded_string& input) noexcept
      : data_(input.data()), size_(input.size()) {}
  padded_string_view(const padded_string&&) = delete;
  padded_string_view(const padded_string_view&) noexcept = default;
  padded_string_view& operator=(const padded_string_view&) noexcept = default;
  padded_string_view& operator=(const padded_string&&) = delete;

  // Precondition: padded_data points to at least size + padding_bytes readable
  // bytes, or is null with size == 0. A null pointer yields an empty view.
  static padded_string_view borrow(const char* padded_data,
                                   std::size_t size) noexcept {
    padded_string_view out;
    if (padded_data != nullptr) {
      out.data_ = padded_data;
      out.size_ = size;
    }
    return out;
  }

  const char* data() const noexcept {
    return data_ == nullptr ? detail::zero_padding : data_;
  }
  std::size_t size() const noexcept { return size_; }
  bool empty() const noexcept { return size_ == 0; }
  const char* padding() const noexcept { return data() + size_; }
  std::string_view view() const noexcept { return {data(), size_}; }

 private:
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};

// Stateful DOM parser facade with the same validation, document model, error
// codes, diagnostics, and options as reflect::json::parse / the parser module.
// The facade stores its parse_options and reusable parse scratch buffers:
// parse(), parse_borrowed(), and parse_into() delegate directly to
// reflect::json::parser, so semantics and diagnostics stay identical and no
// parsing logic is duplicated. parse() returns documents that own all storage.
// parse_borrowed() returns a document whose unescaped string, key, and raw
// number ranges reference the caller's padded buffer under an explicit lifetime
// contract; use parse_into() to reuse an existing document's structural
// capacity across parses.
class parser {
 public:
  using parse_options = engine::format::parse_options;
  using document = engine::document;

  parser() noexcept = default;
  explicit parser(const parse_options& options) noexcept : options_{options} {}
  parser(parser&&) noexcept = default;
  parser& operator=(parser&&) noexcept = default;
  parser(const parser&) = delete;
  parser& operator=(const parser&) = delete;

  const parse_options& options() const noexcept { return options_; }
  void set_options(const parse_options& options) noexcept {
    options_ = options;
  }

  // Parse one complete JSON document with the stored options. Returned
  // documents own their node, element, member, text, and source storage.
  engine::result<document> parse(std::string_view input) const {
    return reflect::json::parser::parse(input, options_, workspace_);
  }
  // Parse one complete JSON document with explicit options; the stored
  // options are not modified.
  engine::result<document> parse(std::string_view input,
                                 const parse_options& options) const {
    return reflect::json::parser::parse(input, options, workspace_);
  }
  engine::result<document> parse(const padded_string& input) const {
    return parse(padded_string_view{input});
  }
  engine::result<document> parse(padded_string_view input) const {
    return reflect::json::parser::parse_padded(input.view(), options_,
                                               workspace_);
  }
  engine::result<document> parse(const padded_string& input,
                                 const parse_options& options) const {
    return parse(padded_string_view{input}, options);
  }
  engine::result<document> parse(padded_string_view input,
                                 const parse_options& options) const {
    return reflect::json::parser::parse_padded(input.view(), options,
                                               workspace_);
  }

  // Zero-copy parse from a caller-owned padded buffer. Unescaped strings,
  // keys, and raw floating-point tokens reference the caller's bytes instead
  // of being copied into the document text arena; escaped or decoded text is
  // decoded into document-owned storage. The caller must keep the backing
  // buffer alive and unmodified until the returned document is destroyed;
  // destroying or modifying it earlier invalidates all borrowed views.
  // padded_string_view rejects temporaries, so accidental dangling buffers
  // are caught at compile time.
  engine::result<document> parse_borrowed(padded_string_view input) const {
    return reflect::json::parser::parse_borrowed_padded(
        input.view(), options_, workspace_);
  }
  engine::result<document> parse_borrowed(
      padded_string_view input, const parse_options& options) const {
    return reflect::json::parser::parse_borrowed_padded(input.view(), options,
                                                        workspace_);
  }

  // Parse into an existing document slot, reusing its node, element, member,
  // and text capacity. `out` is moved from before parsing: on success it holds
  // the new owning document, and on failure it is reset to an empty document
  // while the exact parse error is returned.
  engine::result<void> parse_into(document& out,
                                  std::string_view input) const {
    return reflect::json::parser::parse_into(out, input, options_, workspace_);
  }
  engine::result<void> parse_into(document& out, std::string_view input,
                                  const parse_options& options) const {
    return reflect::json::parser::parse_into(out, input, options, workspace_);
  }
  engine::result<void> parse_into(document& out,
                                  const padded_string& input) const {
    return parse_into(out, padded_string_view{input});
  }
  engine::result<void> parse_into(document& out,
                                  padded_string_view input) const {
    return reflect::json::parser::parse_into_padded(out, input.view(),
                                                    options_, workspace_);
  }
  engine::result<void> parse_into(document& out, const padded_string& input,
                                  const parse_options& options) const {
    return parse_into(out, padded_string_view{input}, options);
  }
  engine::result<void> parse_into(document& out, padded_string_view input,
                                  const parse_options& options) const {
    return reflect::json::parser::parse_into_padded(out, input.view(), options,
                                                    workspace_);
  }
  // Borrowed variant of parse_into(): `out` references the caller's buffer
  // under the same lifetime contract as parse_borrowed() while reusing `out`'s
  // structural capacity. On failure `out` is reset to an empty document.
  engine::result<void> parse_into_borrowed(document& out,
                                           padded_string_view input) const {
    return reflect::json::parser::parse_into_borrowed_padded(
        out, input.view(), options_, workspace_);
  }
  engine::result<void> parse_into_borrowed(
      document& out, padded_string_view input,
      const parse_options& options) const {
    return reflect::json::parser::parse_into_borrowed_padded(
        out, input.view(), options, workspace_);
  }

  // Scanner-based validation with the stored options. Semantics match
  // reflect::json::validate: syntax, escapes, UTF-8, depth (clamped to
  // hard_max_depth), duplicate policy, and trailing policy are checked, while
  // number range is syntax-only.
  engine::result<void> validate(std::string_view input) const {
    return reflect::json::validate(input, options_);
  }
  engine::result<void> validate(std::string_view input,
                                const parse_options& options) const {
    return reflect::json::validate(input, options);
  }
  engine::result<void> validate(const padded_string& input) const {
    return validate(input.view());
  }
  engine::result<void> validate(padded_string_view input) const {
    return validate(input.view());
  }
  engine::result<void> validate(const padded_string& input,
                                const parse_options& options) const {
    return validate(input.view(), options);
  }
  engine::result<void> validate(padded_string_view input,
                                const parse_options& options) const {
    return validate(input.view(), options);
  }
  bool is_valid(std::string_view input) const {
    return validate(input).has_value();
  }
  bool is_valid(std::string_view input,
                const parse_options& options) const {
    return validate(input, options).has_value();
  }
  bool is_valid(const padded_string& input) const {
    return is_valid(input.view());
  }
  bool is_valid(padded_string_view input) const {
    return is_valid(input.view());
  }
  bool is_valid(const padded_string& input,
                const parse_options& options) const {
    return validate(input, options).has_value();
  }
  bool is_valid(padded_string_view input,
                const parse_options& options) const {
    return validate(input, options).has_value();
  }

  // DOM-acceptance validation: runs the same parser path as parse() and
  // discards the document. This includes DOM number range checks and the
  // recursive parser's 1024-container depth cap, so success is exactly
  // equivalent to a successful parse() and failures carry the parse error.
  engine::result<void> validate_dom(std::string_view input) const {
    return validate_dom(input, options_);
  }
  engine::result<void> validate_dom(std::string_view input,
                                    const parse_options& options) const {
    engine::result<document> parsed = reflect::json::parser::parse_borrowed(
        input, options, workspace_);
    if (!parsed) {
      return std::unexpected<engine::error>{std::move(parsed.error())};
    }
    return {};
  }
  engine::result<void> validate_dom(const padded_string& input) const {
    return validate_dom(input.view());
  }
  engine::result<void> validate_dom(padded_string_view input) const {
    return validate_dom(input.view());
  }
  engine::result<void> validate_dom(const padded_string& input,
                                    const parse_options& options) const {
    return validate_dom(input.view(), options);
  }
  engine::result<void> validate_dom(padded_string_view input,
                                    const parse_options& options) const {
    return validate_dom(input.view(), options);
  }

  // Lazily frame consecutive JSON values using the existing stream parser,
  // applying the stored parse_options to each document. Formats, framing,
  // per-document diagnostics (path "/<index>..."), and lazy error latching
  // match reflect::json::parse_many. Padded overloads forward only the logical
  // view() bytes to stream framing and never read padding; the padded input
  // must stay alive and unmoved while the stream is in use.
  stream::document_stream parse_many(std::string_view input) const {
    return parse_many(input, stream::stream_format::whitespace_delimited);
  }
  stream::document_stream parse_many(const padded_string& input) const {
    return parse_many(input.view());
  }
  stream::document_stream parse_many(padded_string_view input) const {
    return parse_many(input.view());
  }
  stream::document_stream parse_many(std::string_view input,
                                     stream::stream_format format) const {
    stream::stream_options options;
    options.format = format;
    options.value_options = options_;
    return reflect::json::stream::parse_many(input, options);
  }
  stream::document_stream parse_many(const padded_string& input,
                                     stream::stream_format format) const {
    return parse_many(input.view(), format);
  }
  stream::document_stream parse_many(padded_string_view input,
                                     stream::stream_format format) const {
    return parse_many(input.view(), format);
  }
  // Uses the given stream_options unchanged; its value_options take
  // precedence over the parser's stored options.
  stream::document_stream parse_many(
      std::string_view input, const stream::stream_options& options) const {
    return reflect::json::stream::parse_many(input, options);
  }
  stream::document_stream parse_many(
      const padded_string& input, const stream::stream_options& options) const {
    return parse_many(input.view(), options);
  }
  stream::document_stream parse_many(
      padded_string_view input, const stream::stream_options& options) const {
    return parse_many(input.view(), options);
  }

  // Count and validate all documents in a stream with the stored options.
  // Semantics and diagnostics match reflect::json::validate_many. Padded
  // overloads forward only the logical view() bytes and never read padding.
  engine::result<std::size_t> validate_many(std::string_view input) const {
    return validate_many(input, stream::stream_format::whitespace_delimited);
  }
  engine::result<std::size_t> validate_many(const padded_string& input) const {
    return validate_many(input.view());
  }
  engine::result<std::size_t> validate_many(padded_string_view input) const {
    return validate_many(input.view());
  }
  engine::result<std::size_t> validate_many(std::string_view input,
                                            stream::stream_format format) const {
    return reflect::json::validate_many(input, format, options_);
  }
  engine::result<std::size_t> validate_many(
      const padded_string& input, stream::stream_format format) const {
    return validate_many(input.view(), format);
  }
  engine::result<std::size_t> validate_many(
      padded_string_view input, stream::stream_format format) const {
    return validate_many(input.view(), format);
  }
  engine::result<std::size_t> validate_many(
      std::string_view input, const stream::stream_options& options) const {
    return reflect::json::validate_many(input, options);
  }
  engine::result<std::size_t> validate_many(
      const padded_string& input, const stream::stream_options& options) const {
    return validate_many(input.view(), options);
  }
  engine::result<std::size_t> validate_many(
      padded_string_view input, const stream::stream_options& options) const {
    return validate_many(input.view(), options);
  }

 private:
  parse_options options_{};
  // Scratch buffers reused across parse/validate calls. Mutable so const
  // parse methods can reuse them; one parser instance is therefore not safe
  // for concurrent calls without external synchronization.
  mutable reflect::json::parser::workspace workspace_{};
};

}  // namespace reflect::json::dom

export namespace reflect::json {

using dom::padded_string;
using dom::padded_string_view;

}  // namespace reflect::json
