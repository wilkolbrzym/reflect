module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.stream;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.ondemand;
import reflect.simd;

export namespace reflect::json::stream {

// Stream framing rules (deterministic, strict JSON, no comments, no trailing
// commas):
//   whitespace_delimited: JSON texts separated by at least one JSON
//     whitespace byte (space, tab, LF, CR). Covers NDJSON and JSON Lines.
//   newline_delimited: one JSON text per line; blank lines are skipped, a
//     document may not contain a raw LF byte, and only space/tab/CR may
//     follow a document before LF or end of input.
//   comma_delimited: JSON texts separated by one comma with optional JSON
//     whitespace on either side; trailing and repeated commas are rejected.
//   comma_delimited_array: a single JSON array whose elements are yielded as
//     documents; trailing commas and trailing content after ']' are rejected.
//   json_sequence: RFC 7464 style sequence; each JSON text must be preceded
//     by record separator 0x1E and optional JSON whitespace; JSON whitespace
//     (including LF) is skipped between records.
enum class stream_format : std::uint8_t {
  whitespace_delimited,
  newline_delimited,
  comma_delimited,
  comma_delimited_array,
  json_sequence,
};

struct stream_options {
  stream_format format = stream_format::whitespace_delimited;
  engine::format::parse_options value_options{};
};

namespace detail {

inline constexpr char record_separator = '\x1e';

inline bool is_whitespace(char c) noexcept {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

inline std::size_t skip_whitespace(std::string_view input,
                                   std::size_t pos) noexcept {
  const std::size_t size = input.size();
  std::size_t steps = 0;
  while (pos < size && steps < 16 && is_whitespace(input[pos])) {
    ++pos;
    ++steps;
  }
  if (pos < size && steps == 16 && is_whitespace(input[pos])) {
    pos = simd::skip_whitespace(input, pos);
  }
  return pos;
}

inline bool is_scalar_delimiter(char c) noexcept {
  return is_whitespace(c) || c == '{' || c == '}' || c == '[' || c == ']' ||
         c == ',' || c == ':' || c == '"' || c == record_separator;
}

struct boundary {
  std::size_t begin = 0;
  std::size_t end = 0;
};

inline std::size_t scan_quoted_tail(std::string_view input,
                                    std::size_t i) noexcept {
  const std::size_t size = input.size();
  while (i < size) {
    const char c = input[i];
    if (c == '\\') {
      i += 2;
      continue;
    }
    if (c == '"') {
      return i + 1;
    }
    ++i;
  }
  return size;
}

// Find the end of a quoted string; an unterminated string runs to the end of
// input so the per-document parser reports the exact string diagnostic.
// Full blocks use the runtime-dispatched classifier to skip plain text and
// process only quotes and escapes in order. The scalar tail keeps the exact
// byte-by-byte state for partial blocks.
inline std::size_t scan_quoted(std::string_view input,
                               std::size_t start) noexcept {
  const std::size_t size = input.size();
  const char* const data = input.data();
  std::size_t i = start + 1;
  while (i <= size && size - i >= 64) {
    const simd::block_masks masks = simd::classify_block(data + i);
    std::uint64_t special = masks.quote | masks.backslash;
    bool skip_next_block_byte = false;
    while (special != 0) {
      const unsigned bit =
          static_cast<unsigned>(std::countr_zero(special));
      const std::uint64_t flag = std::uint64_t{1} << bit;
      special &= ~flag;
      if ((masks.quote & flag) != 0) {
        return i + bit + 1;
      }
      if (bit == 63) {
        skip_next_block_byte = true;
      } else {
        special &= ~(std::uint64_t{1} << (bit + 1));
      }
    }
    i += 64;
    if (skip_next_block_byte) {
      ++i;
    }
  }
  return scan_quoted_tail(input, i);
}

// Track container depth outside strings. Mismatched brackets stop the scan at
// depth zero and are diagnosed by the per-document parser, which sees the
// offending byte inside the slice. Full blocks use classifier masks for quote,
// backslash, and structural bytes so plain content is skipped in 64-byte steps
// while preserving the scalar quote and escape state.
inline std::size_t scan_container(std::string_view input,
                                  std::size_t start) noexcept {
  const std::size_t size = input.size();
  const char* const data = input.data();
  std::size_t depth = 0;
  std::size_t i = start;
  bool in_string = false;
  while (i <= size && size - i >= 64) {
    const simd::block_masks masks = simd::classify_block(data + i);
    std::uint64_t special = masks.quote | masks.backslash | masks.structural;
    bool skip_next_block_byte = false;
    while (special != 0) {
      const unsigned bit =
          static_cast<unsigned>(std::countr_zero(special));
      const std::uint64_t flag = std::uint64_t{1} << bit;
      special &= ~flag;
      const char c = data[i + bit];
      if (in_string) {
        if (c == '"') {
          in_string = false;
        } else if (c == '\\') {
          if (bit == 63) {
            skip_next_block_byte = true;
          } else {
            special &= ~(std::uint64_t{1} << (bit + 1));
          }
        }
        continue;
      }
      if (c == '"') {
        in_string = true;
      } else if (c == '{' || c == '[') {
        ++depth;
      } else if (c == '}' || c == ']') {
        --depth;
        if (depth == 0) {
          return i + bit + 1;
        }
      }
    }
    i += 64;
    if (skip_next_block_byte) {
      ++i;
    }
  }
  while (i < size) {
    const char c = data[i];
    if (in_string) {
      if (c == '\\') {
        i += 2;
        continue;
      }
      if (c == '"') {
        in_string = false;
      }
      ++i;
      continue;
    }
    if (c == '"') {
      in_string = true;
      ++i;
      continue;
    }
    if (c == '{' || c == '[') {
      ++depth;
      ++i;
      continue;
    }
    if (c == '}' || c == ']') {
      --depth;
      ++i;
      if (depth == 0) {
        return i;
      }
      continue;
    }
    ++i;
  }
  return size;
}

inline bool scan_value(std::string_view input, std::size_t pos,
                       boundary& out) noexcept {
  if (pos >= input.size()) {
    return false;
  }
  const char first = input[pos];
  if (first == '"') {
    out.begin = pos;
    out.end = scan_quoted(input, pos);
    return true;
  }
  if (first == '{' || first == '[') {
    out.begin = pos;
    out.end = scan_container(input, pos);
    return true;
  }
  if (is_scalar_delimiter(first)) {
    return false;
  }
  std::size_t i = pos;
  while (i < input.size() && !is_scalar_delimiter(input[i])) {
    ++i;
  }
  if (i == pos) {
    return false;
  }
  out.begin = pos;
  out.end = i;
  return true;
}

inline engine::error located_error(std::string_view source, std::size_t offset,
                                   engine::error_code code,
                                   std::string message) {
  engine::error out{offset, std::move(message), code};
  engine::locate_error(source, out);
  return out;
}

// Prefix a document-relative error path with its stream document index.
// A nested path already starts with '/', while pointer diagnostics may carry
// a bare pointer such as "foo"; both must stay separate path segments.
inline std::string path_with_index(std::size_t index,
                                   std::string_view suffix) {
  std::string out = "/";
  out += std::to_string(index);
  if (suffix.empty()) {
    return out;
  }
  if (suffix.front() != '/') {
    out += '/';
  }
  out += suffix;
  return out;
}

inline void rebase_error(engine::error& problem, std::size_t base,
                         std::size_t index, std::string_view full_source) {
  problem.offset += base;
  problem.line = 0;
  problem.column = 0;
  problem.path = path_with_index(index, problem.path);
  engine::locate_error(full_source, problem);
}

}  // namespace detail

// One parsed JSON value from a document_stream. It owns the on-demand
// document (and its structural tape) for the value; string views in `get`
// results refer into the stream input and stay valid while both this object
// and the stream input remain alive.
class stream_document {
 public:
  stream_document() = default;
  stream_document(stream_document&&) noexcept = default;
  stream_document& operator=(stream_document&&) noexcept = default;
  stream_document(const stream_document&) = delete;
  stream_document& operator=(const stream_document&) = delete;

  bool valid() const noexcept { return document_.valid(); }
  explicit operator bool() const noexcept { return valid(); }

  // Zero-based position of this document in the stream.
  std::size_t index() const noexcept { return index_; }
  // Absolute byte offset of this document's first byte in the stream input.
  std::size_t offset() const noexcept { return offset_; }
  // Byte offset of the document's first byte relative to its own slice.
  // `root().offset()` and `document().root().offset()` use this same
  // slice-relative coordinate system.
  std::size_t absolute_offset(std::size_t relative) const noexcept {
    return offset_ + relative;
  }
  // Exact byte range occupied by this document in the stream input.
  std::string_view source() const noexcept { return document_.input(); }

  const ondemand::document& document() const noexcept { return document_; }
  ondemand::value root() const noexcept { return document_.root(); }
  engine::kind type() const noexcept { return document_.type(); }

  template <class T>
  engine::result<T> get() const {
    return rebase(document_.template get<T>());
  }
  template <class T>
  engine::result<T> get(std::string_view key) const {
    return rebase(document_.template get<T>(key));
  }
  template <class T>
  engine::result<T> get_path(std::string_view pointer) const {
    return rebase(document_.template get_path<T>(pointer));
  }
  template <class T>
  engine::result<T> to() const {
    return get<T>();
  }

 private:
  friend class document_stream;

  stream_document(ondemand::document doc, std::size_t index, std::size_t offset,
                  std::string_view full_source)
      : document_(std::move(doc)),
        full_source_(full_source),
        index_(index),
        offset_(offset) {}

  template <class T>
  engine::result<T> rebase(engine::result<T> value) const {
    if (value) {
      return value;
    }
    engine::error problem = std::move(value.error());
    problem.offset += offset_;
    problem.line = 0;
    problem.column = 0;
    problem.path = detail::path_with_index(index_, problem.path);
    engine::locate_error(full_source_, problem);
    return std::unexpected<engine::error>{std::move(problem)};
  }

  void rebind_source(std::string_view new_source) noexcept {
    full_source_ = new_source;
    const std::size_t length = document_.input().size();
    if (offset_ <= new_source.size() &&
        length <= new_source.size() - offset_) {
      if (new_source.data() == nullptr) {
        document_.rebind_input(std::string_view{});
      } else {
        document_.rebind_input(
            std::string_view{new_source.data() + offset_, length});
      }
    }
  }

  ondemand::document document_;
  std::string_view full_source_;
  std::size_t index_ = 0;
  std::size_t offset_ = 0;
};

// Lazy, move-only, single-pass stream over consecutive JSON values. The
// stream borrows its input; keep the input alive and unmoved for the lifetime
// of the stream and of every stream_document produced from it. Range-for
// iteration stops at the first error and exposes it through error()/failed().
// Document parse errors use path "/<document-index>..." and framing errors
// use path "/<next-document-index>".
class document_stream {
 public:
  using next_type = engine::result<std::optional<stream_document>>;

  class iterator {
   public:
    using value_type = stream_document;
    using difference_type = std::ptrdiff_t;
    using iterator_concept = std::input_iterator_tag;
    using iterator_category = std::input_iterator_tag;
    using pointer = const stream_document*;
    using reference = const stream_document&;

    iterator() = default;

    const stream_document& operator*() const noexcept {
      return *stream_->current_;
    }
    const stream_document* operator->() const noexcept {
      return &*stream_->current_;
    }
    iterator& operator++() {
      if (!at_end_) {
        advance();
      }
      return *this;
    }
    class postfix_proxy {
     public:
      const stream_document& operator*() const noexcept { return value_; }
      const stream_document* operator->() const noexcept { return &value_; }

     private:
      friend class iterator;
      explicit postfix_proxy(stream_document value)
          : value_(std::move(value)) {}

      stream_document value_;
    };

    postfix_proxy operator++(int) {
      if (at_end_ || stream_ == nullptr || !stream_->current_) {
        return postfix_proxy{stream_document{}};
      }
      postfix_proxy previous{std::move(*stream_->current_)};
      stream_->current_.reset();
      advance();
      return previous;
    }
    bool operator==(const iterator& other) const noexcept {
      if (at_end_ != other.at_end_) {
        return false;
      }
      if (at_end_) {
        return true;
      }
      return stream_ == other.stream_;
    }
    bool operator!=(const iterator& other) const noexcept {
      return !(*this == other);
    }

   private:
    friend class document_stream;
    explicit iterator(document_stream* stream) : stream_(stream) {
      at_end_ = false;
      advance();
    }

    void advance() {
      if (at_end_ || stream_ == nullptr) {
        at_end_ = true;
        return;
      }
      next_type next = stream_->next();
      if (!next || !*next) {
        stream_->current_.reset();
        at_end_ = true;
        return;
      }
      stream_->current_ = std::move(**next);
      at_end_ = false;
    }

    document_stream* stream_ = nullptr;
    bool at_end_ = true;
  };

  document_stream() = default;
  document_stream(std::string_view input, const stream_options& options = {})
      : input_(input), options_(options) {}
  document_stream(document_stream&&) noexcept = default;
  document_stream& operator=(document_stream&& other) noexcept {
    if (this != &other) {
      input_ = other.input_;
      options_ = other.options_;
      position_ = other.position_;
      next_index_ = other.next_index_;
      started_ = other.started_;
      array_need_comma_ = other.array_need_comma_;
      done_ = other.done_;
      error_ = std::move(other.error_);
      current_ = std::move(other.current_);
    }
    return *this;
  }
  document_stream(const document_stream&) = delete;
  document_stream& operator=(const document_stream&) = delete;

  iterator begin() { return iterator(this); }
  iterator end() const noexcept { return iterator(); }

  // Parse and return the next document. Success with nullopt means the stream
  // ended cleanly; an error is also latched for error()/failed() and ends the
  // stream.
  next_type next() {
    if (error_) {
      return std::unexpected<engine::error>{*error_};
    }
    if (done_) {
      return std::optional<stream_document>{};
    }
    switch (options_.format) {
      case stream_format::whitespace_delimited:
        return next_whitespace();
      case stream_format::newline_delimited:
        return next_newline();
      case stream_format::comma_delimited:
        return next_comma();
      case stream_format::comma_delimited_array:
        return next_array();
      case stream_format::json_sequence:
        return next_sequence();
    }
    return fail(std::size_t{0}, engine::error_code::custom,
                "unknown stream format");
  }

  bool at_end() const noexcept { return done_; }
  bool failed() const noexcept { return error_.has_value(); }
  const engine::error* error() const noexcept {
    return error_ ? &*error_ : nullptr;
  }
  const stream_options& options() const noexcept { return options_; }
  std::string_view input() const noexcept { return input_; }
  std::size_t position() const noexcept { return position_; }

  // Update the borrowed view after migrating backing storage. The owning
  // stream stores its input in move-stable heap storage and never needs this
  // for ordinary moves.
  void rebind_input(std::string_view input) noexcept {
    input_ = input;
    if (current_) {
      current_->rebind_source(input);
    }
  }

 private:
  friend class owning_document_stream;

  next_type fail(std::size_t offset, engine::error_code code,
                 std::string message) {
    engine::error problem =
        detail::located_error(input_, offset, code, std::move(message));
    problem.path = detail::path_with_index(next_index_, {});
    error_.emplace(std::move(problem));
    done_ = true;
    return std::unexpected<engine::error>{*error_};
  }

  next_type fail_with(engine::error problem) {
    error_.emplace(std::move(problem));
    done_ = true;
    return std::unexpected<engine::error>{*error_};
  }

  engine::result<stream_document> parse_value_at(std::size_t begin,
                                                 std::size_t end) {
    const std::string_view slice = input_.substr(begin, end - begin);
    engine::result<ondemand::document> parsed =
        ondemand::document::parse(slice, options_.value_options);
    if (!parsed) {
      engine::error problem = std::move(parsed.error());
      detail::rebase_error(problem, begin, next_index_, input_);
      return std::unexpected<engine::error>{std::move(problem)};
    }
    stream_document item{std::move(*parsed), next_index_, begin, input_};
    ++next_index_;
    return item;
  }

  next_type finish_with(engine::result<stream_document> item,
                        std::size_t end) {
    if (!item) {
      return fail_with(std::move(item.error()));
    }
    position_ = end;
    return std::optional<stream_document>{std::move(*item)};
  }

  next_type next_whitespace() {
    const std::size_t size = input_.size();
    std::size_t pos = position_;
    if (next_index_ > 0 && pos < size &&
        !detail::is_whitespace(input_[pos])) {
      return fail(pos, engine::error_code::syntax,
                  "expected whitespace between JSON values");
    }
    pos = detail::skip_whitespace(input_, pos);
    if (pos >= size) {
      position_ = pos;
      done_ = true;
      return std::optional<stream_document>{};
    }
    detail::boundary range{};
    if (!detail::scan_value(input_, pos, range)) {
      return fail(pos, engine::error_code::syntax, "expected JSON value");
    }
    engine::result<stream_document> item =
        parse_value_at(range.begin, range.end);
    return finish_with(std::move(item), range.end);
  }

  next_type next_newline() {
    const std::size_t size = input_.size();
    std::size_t pos = position_;
    if (next_index_ > 0) {
      while (pos < size && (input_[pos] == ' ' || input_[pos] == '\t' ||
                            input_[pos] == '\r')) {
        ++pos;
      }
      if (pos < size && input_[pos] != '\n') {
        return fail(pos, engine::error_code::syntax,
                    "expected newline after JSON value");
      }
    }
    while (pos < size) {
      const char c = input_[pos];
      if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
        ++pos;
        continue;
      }
      break;
    }
    if (pos >= size) {
      position_ = pos;
      done_ = true;
      return std::optional<stream_document>{};
    }
    detail::boundary range{};
    if (!detail::scan_value(input_, pos, range)) {
      return fail(pos, engine::error_code::syntax, "expected JSON value");
    }
    const char* const newline = static_cast<const char*>(std::memchr(
        input_.data() + range.begin, '\n', range.end - range.begin));
    if (newline != nullptr) {
      return fail(static_cast<std::size_t>(newline - input_.data()),
                  engine::error_code::syntax,
                  "unexpected newline inside newline_delimited document");
    }
    engine::result<stream_document> item =
        parse_value_at(range.begin, range.end);
    return finish_with(std::move(item), range.end);
  }

  next_type next_comma() {
    const std::size_t size = input_.size();
    std::size_t pos = detail::skip_whitespace(input_, position_);
    if (pos >= size) {
      position_ = pos;
      done_ = true;
      return std::optional<stream_document>{};
    }
    if (next_index_ > 0) {
      if (input_[pos] != ',') {
        return fail(pos, engine::error_code::syntax,
                    "expected ',' between JSON values");
      }
      ++pos;
      pos = detail::skip_whitespace(input_, pos);
      if (pos >= size) {
        return fail(size, engine::error_code::unexpected_eof,
                    "unexpected end of input after ','");
      }
    }
    detail::boundary range{};
    if (!detail::scan_value(input_, pos, range)) {
      return fail(pos, engine::error_code::syntax, "expected JSON value");
    }
    engine::result<stream_document> item =
        parse_value_at(range.begin, range.end);
    return finish_with(std::move(item), range.end);
  }

  next_type next_sequence() {
    const std::size_t size = input_.size();
    std::size_t pos = detail::skip_whitespace(input_, position_);
    if (pos >= size) {
      position_ = pos;
      done_ = true;
      return std::optional<stream_document>{};
    }
    if (input_[pos] != detail::record_separator) {
      return fail(pos, engine::error_code::syntax,
                  "expected record separator (0x1E) before JSON text");
    }
    ++pos;
    pos = detail::skip_whitespace(input_, pos);
    if (pos >= size) {
      return fail(size, engine::error_code::unexpected_eof,
                  "unexpected end of input after record separator");
    }
    detail::boundary range{};
    if (!detail::scan_value(input_, pos, range)) {
      return fail(pos, engine::error_code::syntax,
                  "expected JSON value after record separator");
    }
    engine::result<stream_document> item =
        parse_value_at(range.begin, range.end);
    return finish_with(std::move(item), range.end);
  }

  next_type next_array() {
    const std::size_t size = input_.size();
    if (!started_) {
      const std::size_t start = detail::skip_whitespace(input_, 0);
      if (start >= size) {
        return fail(size, engine::error_code::unexpected_eof,
                    "unexpected end of input, expected '['");
      }
      if (input_[start] != '[') {
        return fail(start, engine::error_code::syntax,
                    "expected '[' at start of comma_delimited_array stream");
      }
      started_ = true;
      position_ = start + 1;
    }
    std::size_t pos = detail::skip_whitespace(input_, position_);
    if (pos >= size) {
      return fail(size, engine::error_code::unexpected_eof,
                  "unexpected end of input in comma_delimited_array stream");
    }
    if (array_need_comma_) {
      if (input_[pos] == ']') {
        ++pos;
        const std::size_t trailing = detail::skip_whitespace(input_, pos);
        if (trailing < size) {
          return fail(trailing, engine::error_code::trailing_data,
                      "trailing data after comma_delimited_array");
        }
        position_ = trailing;
        done_ = true;
        return std::optional<stream_document>{};
      }
      if (input_[pos] != ',') {
        return fail(pos, engine::error_code::syntax,
                    "expected ',' or ']' in comma_delimited_array stream");
      }
      ++pos;
      pos = detail::skip_whitespace(input_, pos);
      if (pos >= size) {
        return fail(size, engine::error_code::unexpected_eof,
                    "unexpected end of input after ','");
      }
      if (input_[pos] == ']') {
        return fail(pos, engine::error_code::syntax,
                    "trailing comma in comma_delimited_array stream");
      }
    } else if (input_[pos] == ']') {
      ++pos;
      const std::size_t trailing = detail::skip_whitespace(input_, pos);
      if (trailing < size) {
        return fail(trailing, engine::error_code::trailing_data,
                    "trailing data after comma_delimited_array");
      }
      position_ = trailing;
      done_ = true;
      return std::optional<stream_document>{};
    }
    detail::boundary range{};
    if (!detail::scan_value(input_, pos, range)) {
      return fail(pos, engine::error_code::syntax,
                  "expected JSON value in comma_delimited_array stream");
    }
    engine::result<stream_document> item =
        parse_value_at(range.begin, range.end);
    if (!item) {
      return fail_with(std::move(item.error()));
    }
    position_ = range.end;
    array_need_comma_ = true;
    return std::optional<stream_document>{std::move(*item)};
  }

  std::string_view input_;
  stream_options options_;
  std::size_t position_ = 0;
  std::size_t next_index_ = 0;
  bool started_ = false;
  bool array_need_comma_ = false;
  bool done_ = false;
  std::optional<engine::error> error_;
  std::optional<stream_document> current_;
};

// Owning counterpart of document_stream. The input lives in move-stable heap
// storage, so pointers and views into it (including views held by outstanding
// stream_document objects) survive moves and move assignment of the owning
// stream.
class owning_document_stream {
 public:
  owning_document_stream() = default;
  explicit owning_document_stream(std::string input,
                                  const stream_options& options = {})
      : storage_(std::make_unique<std::string>(std::move(input))),
        stream_(*storage_, options) {}
  owning_document_stream(owning_document_stream&&) noexcept = default;
  owning_document_stream& operator=(owning_document_stream&& other) noexcept {
    if (this != &other) {
      storage_ = std::move(other.storage_);
      stream_ = std::move(other.stream_);
    }
    return *this;
  }
  owning_document_stream(const owning_document_stream&) = delete;
  owning_document_stream& operator=(const owning_document_stream&) = delete;

  std::string_view input() const noexcept {
    return storage_ ? std::string_view{*storage_} : std::string_view{};
  }
  std::size_t size() const noexcept {
    return storage_ ? storage_->size() : std::size_t{0};
  }
  bool empty() const noexcept {
    return !storage_ || storage_->empty();
  }
  document_stream& stream() noexcept { return stream_; }
  const document_stream& stream() const noexcept { return stream_; }
  document_stream::iterator begin() { return stream_.begin(); }
  document_stream::iterator end() const noexcept { return stream_.end(); }
  document_stream::next_type next() { return stream_.next(); }
  bool at_end() const noexcept { return stream_.at_end(); }
  bool failed() const noexcept { return stream_.failed(); }
  const engine::error* error() const noexcept { return stream_.error(); }
  const stream_options& options() const noexcept { return stream_.options(); }

 private:
  std::unique_ptr<std::string> storage_;
  document_stream stream_;
};

inline document_stream parse_many(std::string_view input,
                                  const stream_options& options = {}) {
  return document_stream{input, options};
}

inline document_stream parse_many(
    std::string_view input, stream_format format,
    const engine::format::parse_options& value_options = {}) {
  stream_options options;
  options.format = format;
  options.value_options = value_options;
  return document_stream{input, options};
}

inline owning_document_stream parse_many_owning(
    std::string input, const stream_options& options = {}) {
  return owning_document_stream{std::move(input), options};
}

inline owning_document_stream parse_many_owning(
    std::string input, stream_format format,
    const engine::format::parse_options& value_options = {}) {
  stream_options options;
  options.format = format;
  options.value_options = value_options;
  return owning_document_stream{std::move(input), options};
}

template <class T>
engine::result<std::vector<T>> parse_many_typed(
    std::string_view input, const stream_options& options = {}) {
  static_assert(
      !engine::contains_string_view_v<T>,
      "parse_many_typed<T> cannot collect string_view members: sliced "
      "documents are temporary; use parse_many with stream_document or store "
      "strings as std::string");
  document_stream stream = parse_many(input, options);
  std::vector<T> out;
  for (;;) {
    document_stream::next_type next = stream.next();
    if (!next) {
      return std::unexpected<engine::error>{std::move(next.error())};
    }
    if (!*next) {
      break;
    }
    engine::result<T> value = (*next)->template get<T>();
    if (!value) {
      return std::unexpected<engine::error>{std::move(value.error())};
    }
    out.push_back(std::move(*value));
  }
  return out;
}

template <class T>
engine::result<std::vector<T>> parse_many_typed(
    std::string_view input, stream_format format,
    const engine::format::parse_options& value_options = {}) {
  stream_options options;
  options.format = format;
  options.value_options = value_options;
  return parse_many_typed<T>(input, options);
}

}  // namespace reflect::json::stream

export namespace reflect::json {

using stream::document_stream;
using stream::owning_document_stream;
using stream::parse_many;
using stream::parse_many_owning;
using stream::parse_many_typed;
using stream::stream_document;
using stream::stream_format;
using stream::stream_options;

}  // namespace reflect::json
