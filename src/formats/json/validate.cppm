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

#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <type_traits>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.validate;

import reflect.engine;
import reflect.engine.format;
import reflect.simd;
import reflect.json.clean;
import reflect.json.scanner;
import reflect.json.stream;

export namespace reflect::json {
namespace validate_detail {

// Small and medium documents are dominated by stage-1 scratch setup and event
// decoding rather than SIMD classification. A compact direct validator handles
// complete documents up to this size without touching the thread-local event
// buffers; any uncertain or rejected input falls back to the scanner so
// diagnostics are unchanged. The direct validator is kept out of line so the
// single-document fast path preserves its baseline code shape.
inline constexpr std::size_t kTinyValidateLimit = std::size_t{1} << 20;

// Bound direct-validator recursion independently of the configured maximum
// depth. Inputs nested more deeply than this return fallback and are handled
// by the stage-1/stage-2 and scanner paths, keeping stack usage small for
// adversarial deeply nested documents while preserving exact diagnostics.
inline constexpr std::size_t kTinyDirectMaxDepth = 256;

enum class tiny_status : std::uint8_t { fallback, valid, whitespace_only };

tiny_status try_tiny_validate(std::string_view input, bool validate_utf8,
                              std::size_t max_depth) noexcept;

// Validation-only mirror of the scanner fast stage 2. It reads the same
// stage-1 events and grammar tables, performs the same depth, string, UTF-8,
// and scalar checks, and omits only structural tape construction. A false
// return falls back to scanner::build so exact diagnostics are unchanged;
// accepted inputs are therefore identical to the scanner's fast path.
REFLECT_ALWAYS_INLINE bool validate_fast_stage2(
    std::string_view input, const engine::format::parse_options& options,
    const std::uint32_t* events, std::size_t event_count,
    const std::uint32_t* closes, std::size_t close_count) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  const std::size_t max_depth = options.max_depth;
  static thread_local std::uint32_t state_stack[engine::format::hard_max_depth + 2];
  std::size_t depth = 0;
  std::uint32_t state = scanner::detail::kRootExpect;
  const std::uint32_t event_limit = static_cast<std::uint32_t>(event_count);
  std::uint32_t i = 0;
  std::uint32_t close_cursor = 0;
  while (i < event_limit) {
    const std::uint32_t entry = events[i];
    const std::uint32_t pos = entry & scanner::detail::kPositionMask;
    const char c = data[pos];
    if (c == '"') {
      if (close_cursor >= close_count) {
        return false;
      }
      const std::uint32_t close_pos = closes[close_cursor++];
      if (close_pos <= pos) {
        return false;
      }
      ++i;
      const std::uint32_t action = scanner::detail::kStringAction.values[state];
      if (action == scanner::detail::kActionInvalid) {
        return false;
      }
      state = action & 0xFFU;
      if ((entry & scanner::detail::kEscapedFlag) != 0) {
        const std::string_view body{
            data + pos + 1,
            static_cast<std::size_t>(close_pos - pos - 1)};
        // Stage 1 already validated raw UTF-8 bytes when enabled; escaped
        // strings still need strict escape and surrogate validation.
        if (!scanner::detail::validate_string_body_fast(body, false)) {
          return false;
        }
      }
      continue;
    }
    const std::uint16_t action =
        scanner::detail::kByteAction
            .values[state][static_cast<unsigned char>(c)];
    if (action < 0x10U) {
      state = action;
      ++i;
      continue;
    }
    if (action == scanner::detail::kActionInvalid) {
      return false;
    }
    if (action < 0x300U) {
      const std::uint32_t next = action & 0x0FU;
      if (depth + 1 > max_depth) {
        return false;
      }
      state_stack[depth++] = next;
      state = action >= 0x200U ? scanner::detail::kObjectFirst
                               : scanner::detail::kArrayFirst;
      ++i;
      continue;
    }
    if (action < 0x400U) {
      if (depth == 0) {
        return false;
      }
      state = state_stack[--depth];
      ++i;
      continue;
    }
    std::uint32_t end = i + 1 < event_limit
                            ? (events[i + 1] & scanner::detail::kPositionMask)
                            : static_cast<std::uint32_t>(size);
    while (end > pos && scanner::detail::is_json_whitespace(data[end - 1])) {
      --end;
    }
    scanner::token_kind kind = scanner::token_kind::null_value;
    const bool scalar_ok = scanner::detail::classify_scalar_fast(
        data + pos, static_cast<std::size_t>(end - pos), size - pos, kind);
    static_cast<void>(kind);
    if (!scalar_ok) {
      return false;
    }
    state = action & 0x0FU;
    ++i;
  }
  return depth == 0 && state == scanner::detail::kRootDone;
}

REFLECT_NOINLINE inline bool try_fast_validate(
    std::string_view input, const engine::format::parse_options& options) {
  static thread_local std::vector<std::uint32_t> event_storage;
  static thread_local std::vector<std::uint32_t> close_storage;
  const std::size_t event_hint = input.size() / 2 + 256;
  if (event_storage.size() < event_hint) {
    event_storage.resize(event_hint);
  }
  const std::size_t close_hint = input.size() / 8 + 128;
  if (close_storage.size() < close_hint) {
    close_storage.resize(close_hint);
  }
  scanner::detail::stage1_indexer stage1{
      input.data(), input.size(), event_storage, close_storage,
      options.validate_utf8};
  bool ok = stage1.run();
  if (ok) {
    ok = validate_fast_stage2(input, options, stage1.events(), stage1.count(),
                              stage1.closes(), stage1.close_count());
  }
  constexpr std::size_t kRetainLimit = std::size_t{1} << 20;
  if (event_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(event_storage);
  }
  if (close_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(close_storage);
  }
  return ok;
}

inline bool try_fast_validate_with(
    std::string_view input, const engine::format::parse_options& options,
    std::vector<std::uint32_t>& event_storage,
    std::vector<std::uint32_t>& close_storage) {
  const std::size_t event_hint = input.size() / 2 + 256;
  if (event_storage.size() < event_hint) {
    event_storage.resize(event_hint);
  }
  const std::size_t close_hint = input.size() / 8 + 128;
  if (close_storage.size() < close_hint) {
    close_storage.resize(close_hint);
  }
  scanner::detail::stage1_indexer stage1{
      input.data(), input.size(), event_storage, close_storage,
      options.validate_utf8};
  if (!stage1.run()) {
    return false;
  }
  return validate_fast_stage2(input, options, stage1.events(), stage1.count(),
                              stage1.closes(), stage1.close_count());
}

inline void release_fast_storage(std::vector<std::uint32_t>& storage) {
  constexpr std::size_t kRetainLimit = std::size_t{1} << 20;
  if (storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(storage);
  }
}

struct line_storage_guard {
  std::vector<std::uint32_t>& line_events;
  std::vector<std::uint32_t>& line_closes;
  ~line_storage_guard() {
    release_fast_storage(line_events);
    release_fast_storage(line_closes);
  }
};

inline engine::result<void> validate_slow(
    std::string_view input, const engine::format::parse_options& options) {
  engine::result<scanner::structural_index> built =
      scanner::build(input, options);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  return engine::result<void>{};
}

// Keep the slow scanner fallback out of the newline validation loop so the
// hot path retains its register allocation and instruction layout.
REFLECT_NOINLINE inline bool validate_slow_ok(
    std::string_view input, const engine::format::parse_options& options) {
  return validate_slow(input, options).has_value();
}

// Out-of-line direct-document path for inputs up to kTinyValidateLimit.
// Keeping this separate preserves the single-document fast path code shape.
engine::result<void> validate_tiny_document(
    std::string_view input, const engine::format::parse_options& options) {
  if (input.size() <= scanner::detail::kMaxFastInput &&
      !options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject) {
    engine::format::parse_options effective = options;
    effective.max_depth = engine::format::effective_max_depth(options);
    const tiny_status tiny =
        try_tiny_validate(input, options.validate_utf8, effective.max_depth);
    if (tiny == tiny_status::valid) {
      return engine::result<void>{};
    }
    if (tiny == tiny_status::whitespace_only) {
      engine::error error{input.size(), "unexpected end of input",
                          engine::error_code::unexpected_eof};
      engine::locate_error(input, error);
      return std::unexpected<engine::error>{std::move(error)};
    }
    // The direct validator already rejected or could not classify the input;
    // scanner::build runs its own fast pass and fallback diagnostics.
    return validate_slow(input, options);
  }
  return validate_slow(input, options);
}

inline engine::result<void> validate_impl(
    std::string_view input, const engine::format::parse_options& options) {
  if (input.size() <= scanner::detail::kMaxFastInput &&
      !options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject) {
    engine::format::parse_options effective = options;
    effective.max_depth = engine::format::effective_max_depth(options);
    // Delegate tiny inputs before try_fast_validate so the stage-1/stage-2
    // validator keeps its baseline instruction selection and register layout.
    if (input.size() <= scanner::detail::kTinyInputLimit) {
      if (scanner::detail::validate_tiny(input, effective)) {
        return engine::result<void>{};
      }
      return validate_slow(input, options);
    }
    if (try_fast_validate(input, effective)) {
      return engine::result<void>{};
    }
  }
  return validate_slow(input, options);
}

// Out-of-line direct validator for complete documents <= kTinyValidateLimit.
class tiny_validator {
 public:
  tiny_validator(std::string_view input, bool validate_utf8,
                 std::size_t max_depth) noexcept
      : input_(input),
        size_(input.size()),
        data_(input.data()),
        validate_utf8_(validate_utf8),
        max_depth_(max_depth) {}

  tiny_status run() noexcept {
    skip_whitespace();
    if (pos_ == size_) {
      return tiny_status::whitespace_only;
    }
    if (!parse_value(1)) {
      return tiny_status::fallback;
    }
    skip_whitespace();
    return pos_ == size_ ? tiny_status::valid : tiny_status::fallback;
  }

 private:
  REFLECT_ALWAYS_INLINE static std::uint64_t string_stop_mask(
      const char* data) noexcept {
    const std::uint64_t word = scanner::detail::load_u64_fast(data);
    const std::uint64_t special =
        scanner::detail::string_special_high_bits(word);
    const std::uint64_t diff = word ^ 0x2222222222222222ULL;
    const std::uint64_t quotes =
        (diff - 0x0101010101010101ULL) & ~diff & 0x8080808080808080ULL;
    return special | quotes;
  }

  REFLECT_ALWAYS_INLINE void skip_whitespace() noexcept {
    while (pos_ < size_) {
      const char c = data_[pos_];
      if (c != ' ' && c != '\t' && c != '\n' && c != '\r') {
        break;
      }
      ++pos_;
    }
  }

  REFLECT_ALWAYS_INLINE bool parse_value(std::size_t depth) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const char c = data_[pos_];
    if (c == '{') {
      return parse_object(depth);
    }
    if (c == '[') {
      return parse_array(depth);
    }
    if (c == '"') {
      return parse_string();
    }
    if (c == 't') {
      return parse_literal("true");
    }
    if (c == 'f') {
      return parse_literal("false");
    }
    if (c == 'n') {
      return parse_literal("null");
    }
    if (c == '-' || scanner::detail::is_digit(c)) {
      return parse_number();
    }
    return false;
  }

  REFLECT_ALWAYS_INLINE bool parse_literal(std::string_view text) noexcept {
    if (size_ - pos_ < text.size()) {
      return false;
    }
    for (std::size_t i = 0; i < text.size(); ++i) {
      if (data_[pos_ + i] != text[i]) {
        return false;
      }
    }
    pos_ += text.size();
    return at_scalar_boundary();
  }

  REFLECT_ALWAYS_INLINE bool parse_number() noexcept {
    if (pos_ < size_ && data_[pos_] == '-') {
      ++pos_;
    }
    if (pos_ >= size_) {
      return false;
    }
    const unsigned char first = static_cast<unsigned char>(data_[pos_]);
    if (first == static_cast<unsigned char>('0')) {
      ++pos_;
      if (pos_ < size_ && scanner::detail::is_digit(data_[pos_])) {
        return false;
      }
    } else if (first >= static_cast<unsigned char>('1') &&
               first <= static_cast<unsigned char>('9')) {
      ++pos_;
      while (pos_ < size_ && scanner::detail::is_digit(data_[pos_])) {
        ++pos_;
      }
    } else {
      return false;
    }
    if (pos_ < size_ && data_[pos_] == '.') {
      ++pos_;
      if (pos_ >= size_ || !scanner::detail::is_digit(data_[pos_])) {
        return false;
      }
      ++pos_;
      while (pos_ < size_ && scanner::detail::is_digit(data_[pos_])) {
        ++pos_;
      }
    }
    if (pos_ < size_ && (data_[pos_] == 'e' || data_[pos_] == 'E')) {
      ++pos_;
      if (pos_ < size_ && (data_[pos_] == '+' || data_[pos_] == '-')) {
        ++pos_;
      }
      if (pos_ >= size_ || !scanner::detail::is_digit(data_[pos_])) {
        return false;
      }
      ++pos_;
      while (pos_ < size_ && scanner::detail::is_digit(data_[pos_])) {
        ++pos_;
      }
    }
    return at_scalar_boundary();
  }

  REFLECT_ALWAYS_INLINE bool at_scalar_boundary() const noexcept {
    if (pos_ >= size_) {
      return true;
    }
    const char c = data_[pos_];
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '{' ||
           c == '}' || c == '[' || c == ']' || c == ',' || c == ':' ||
           c == '"';
  }

  bool parse_string() noexcept {
    ++pos_;
    while (pos_ < size_) {
      while (pos_ + 32 <= size_) {
        const std::uint64_t first =
            string_stop_mask(data_ + pos_);
        const std::uint64_t second =
            string_stop_mask(data_ + pos_ + 8);
        const std::uint64_t third =
            string_stop_mask(data_ + pos_ + 16);
        const std::uint64_t fourth =
            string_stop_mask(data_ + pos_ + 24);
        if ((first | second | third | fourth) == 0) {
          pos_ += 32;
          continue;
        }
        if (first != 0) {
          pos_ += static_cast<std::size_t>(std::countr_zero(first)) / 8;
        } else if (second != 0) {
          pos_ += 8U +
                  static_cast<std::size_t>(std::countr_zero(second)) / 8;
        } else if (third != 0) {
          pos_ += 16U +
                  static_cast<std::size_t>(std::countr_zero(third)) / 8;
        } else {
          pos_ += 24U +
                  static_cast<std::size_t>(std::countr_zero(fourth)) / 8;
        }
        break;
      }
      while (pos_ + 8 <= size_) {
        const std::uint64_t stop = string_stop_mask(data_ + pos_);
        if (stop == 0) {
          pos_ += 8;
          continue;
        }
        pos_ += static_cast<std::size_t>(std::countr_zero(stop)) / 8;
        break;
      }
      if (pos_ >= size_) {
        break;
      }
      const unsigned char c = static_cast<unsigned char>(data_[pos_]);
      if (c == static_cast<unsigned char>('"')) {
        ++pos_;
        return true;
      }
      if (c == static_cast<unsigned char>('\\')) {
        ++pos_;
        if (pos_ >= size_) {
          return false;
        }
        const unsigned char escaped =
            static_cast<unsigned char>(data_[pos_++]);
        if (escaped == static_cast<unsigned char>('u')) {
          if (!parse_unicode_escape()) {
            return false;
          }
          continue;
        }
        switch (escaped) {
          case '"':
          case '\\':
          case '/':
          case 'b':
          case 'f':
          case 'n':
          case 'r':
          case 't':
            continue;
          default:
            return false;
        }
      }
      if (c < 0x20U) {
        return false;
      }
      if (c < 0x80U) {
        ++pos_;
        continue;
      }
      if (!validate_utf8_) {
        ++pos_;
        continue;
      }
      std::uint32_t codepoint = 0;
      std::size_t length = 0;
      if (!scanner::detail::decode_utf8(input_, pos_, codepoint, length)) {
        return false;
      }
      pos_ += length;
    }
    return false;
  }

  bool parse_unicode_escape() noexcept {
    if (size_ - pos_ < 4) {
      return false;
    }
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) {
      const int digit = scanner::detail::hex_value(
          static_cast<unsigned char>(data_[pos_ + i]));
      if (digit < 0) {
        return false;
      }
      value = (value << 4) | static_cast<std::uint32_t>(digit);
    }
    pos_ += 4;
    if (value >= 0xDC00U && value <= 0xDFFFU) {
      return false;
    }
    if (value < 0xD800U || value > 0xDBFFU) {
      return true;
    }
    if (size_ - pos_ < 6 || data_[pos_] != '\\' || data_[pos_ + 1] != 'u') {
      return false;
    }
    pos_ += 2;
    std::uint32_t low = 0;
    for (std::size_t i = 0; i < 4; ++i) {
      const int digit = scanner::detail::hex_value(
          static_cast<unsigned char>(data_[pos_ + i]));
      if (digit < 0) {
        return false;
      }
      low = (low << 4) | static_cast<std::uint32_t>(digit);
    }
    pos_ += 4;
    return low >= 0xDC00U && low <= 0xDFFFU;
  }

  bool parse_array(std::size_t depth) noexcept {
    if (depth > max_depth_ || depth > kTinyDirectMaxDepth) {
      return false;
    }
    ++pos_;
    skip_whitespace();
    if (pos_ < size_ && data_[pos_] == ']') {
      ++pos_;
      return true;
    }
    for (;;) {
      if (!parse_value(depth + 1)) {
        return false;
      }
      skip_whitespace();
      if (pos_ >= size_) {
        return false;
      }
      const char c = data_[pos_];
      if (c == ']') {
        ++pos_;
        return true;
      }
      if (c != ',') {
        return false;
      }
      ++pos_;
      skip_whitespace();
      if (pos_ < size_ && data_[pos_] == ']') {
        return false;
      }
    }
  }

  bool parse_object(std::size_t depth) noexcept {
    if (depth > max_depth_ || depth > kTinyDirectMaxDepth) {
      return false;
    }
    ++pos_;
    skip_whitespace();
    if (pos_ < size_ && data_[pos_] == '}') {
      ++pos_;
      return true;
    }
    for (;;) {
      if (pos_ >= size_ || data_[pos_] != '"' || !parse_string()) {
        return false;
      }
      skip_whitespace();
      if (pos_ >= size_ || data_[pos_] != ':') {
        return false;
      }
      ++pos_;
      skip_whitespace();
      if (!parse_value(depth + 1)) {
        return false;
      }
      skip_whitespace();
      if (pos_ >= size_) {
        return false;
      }
      const char c = data_[pos_];
      if (c == '}') {
        ++pos_;
        return true;
      }
      if (c != ',') {
        return false;
      }
      ++pos_;
      skip_whitespace();
      if (pos_ < size_ && data_[pos_] == '}') {
        return false;
      }
    }
  }

  std::string_view input_;
  std::size_t size_;
  const char* data_;
  std::size_t pos_ = 0;
  bool validate_utf8_;
  std::size_t max_depth_;
};

tiny_status try_tiny_validate(std::string_view input, bool validate_utf8,
                              std::size_t max_depth) noexcept {
  return tiny_validator{input, validate_utf8, max_depth}.run();
}

}  // namespace validate_detail

// One-stop convenience aliases for the deterministic clean toolkit so callers
// can use reflect::json::minify/pretty/canonical/prune/merge/fingerprint/shape
// without importing reflect.json.clean explicitly. The clean namespace remains
// the authoritative implementation.
using pretty_options = clean::pretty_options;
using canonical_options = clean::canonical_options;
using prune_options = clean::prune_options;
using merge_options = clean::merge_options;
using conflict_policy = clean::conflict_policy;
using digest = clean::digest;

// Validate raw bytes as strict RFC 3629 UTF-8. On failure the returned error
// carries the lead-byte offset of the first ill-formed sequence, the located
// 1-based line and column, code invalid_utf8, and the scanner message
// "invalid UTF-8 sequence".
inline engine::result<void> validate_utf8(std::string_view input) {
  const reflect::simd::utf8_validation_result result =
      reflect::simd::validate_utf8(input);
  if (result.valid) {
    return engine::result<void>{};
  }
  engine::error error{result.offset, "invalid UTF-8 sequence",
                      engine::error_code::invalid_utf8};
  engine::locate_error(input, error);
  return std::unexpected<engine::error>{std::move(error)};
}

inline bool is_valid_utf8(std::string_view input) {
  return reflect::simd::validate_utf8(input).valid;
}

// Validate one complete JSON text under `options`. On failure the returned
// error carries absolute byte offset, 1-based line and column, and the exact
// scanner diagnostic.
inline engine::result<void> validate(
    std::string_view input,
    const engine::format::parse_options& options = {}) {
  if (input.size() <= validate_detail::kTinyValidateLimit) {
    return validate_detail::validate_tiny_document(input, options);
  }
  return validate_detail::validate_impl(input, options);
}

// Boolean convenience wrapper over validate(). Valid inputs avoid the
// structural tape allocation; prefer validate() when the diagnostic is needed.
inline bool is_valid(std::string_view input,
                     const engine::format::parse_options& options = {}) {
  return validate(input, options).has_value();
}

// Candidate framing for non-newline stream formats. The fast scanner cuts a
// slice without scanning quoted contents twice; a rejected candidate falls
// back to exact frame_next so framing diagnostics keep their precedence.
REFLECT_NOINLINE inline engine::result<std::size_t> validate_many_framed(
    std::string_view input, const stream::stream_options& options) {
  stream::detail::frame_state state;
  std::size_t count = 0;
  for (;;) {
    stream::detail::boundary range{};
    stream::detail::frame_state candidate_state{};
    if (stream::detail::try_frame_fast(input, options.format, state, range,
                                       candidate_state)) {
      const std::string_view slice =
          input.substr(range.begin, range.end - range.begin);
      engine::result<void> validated =
          validate_detail::validate_impl(slice, options.value_options);
      if (validated) {
        ++count;
        state = candidate_state;
        stream::detail::commit_frame(state, options.format, range.end);
        continue;
      }
    }
    engine::result<std::optional<stream::detail::boundary>> framed =
        stream::detail::frame_next(input, options, state);
    if (!framed) {
      return std::unexpected<engine::error>{std::move(framed.error())};
    }
    if (!*framed) {
      break;
    }
    const stream::detail::boundary exact = **framed;
    const std::string_view slice =
        input.substr(exact.begin, exact.end - exact.begin);
    engine::result<void> validated =
        validate_detail::validate_impl(slice, options.value_options);
    if (!validated) {
      engine::error problem = std::move(validated.error());
      stream::detail::rebase_error(problem, exact.begin, state.next_index,
                                   input);
      return std::unexpected<engine::error>{std::move(problem)};
    }
    ++count;
    stream::detail::commit_frame(state, options.format, exact.end);
  }
  return count;
}

// Validate every document in a stream under `options` and return the number
// of documents. On the first error the diagnostic is absolute in the stream
// input and its path starts with the document index: "/<document-index>..."
// for a malformed document or "/<next-document-index>" for a framing error
// before the next value, followed by any nested pointer segments.
inline engine::result<std::size_t> validate_many(
    std::string_view input, const stream::stream_options& options = {}) {
  if (options.format != stream::stream_format::newline_delimited) {
    return validate_many_framed(input, options);
  }
  stream::detail::frame_state state;
  std::size_t count = 0;
  const bool line_fast =
      !options.value_options.allow_trailing &&
      options.value_options.duplicates !=
          engine::format::duplicate_keys::reject;
  engine::format::parse_options line_options = options.value_options;
  line_options.max_depth =
      engine::format::effective_max_depth(options.value_options);
  static thread_local std::vector<std::uint32_t> line_events;
  static thread_local std::vector<std::uint32_t> line_closes;
  validate_detail::line_storage_guard guard{line_events, line_closes};
  for (;;) {
    if (line_fast) {
      stream::detail::boundary range{};
      const stream::detail::line_status status =
          stream::detail::try_frame_newline_line(input, state, range);
      if (status == stream::detail::line_status::end) {
        break;
      }
      if (status == stream::detail::line_status::value) {
        const std::string_view slice =
            input.substr(range.begin, range.end - range.begin);
        bool accepted = false;
        if (slice.size() <= scanner::detail::kMaxFastInput) {
          if (slice.size() <= scanner::detail::kTinyInputLimit) {
            accepted = scanner::detail::validate_tiny(slice, line_options);
          } else if (slice.size() <= validate_detail::kTinyValidateLimit) {
            const validate_detail::tiny_status tiny =
                validate_detail::try_tiny_validate(
                    slice, line_options.validate_utf8,
                    line_options.max_depth);
            accepted = tiny == validate_detail::tiny_status::valid;
          } else {
            accepted = validate_detail::try_fast_validate_with(
                slice, line_options, line_events, line_closes);
          }
          if (!accepted) {
            accepted =
                validate_detail::validate_slow_ok(slice, options.value_options);
          }
        }
        if (accepted) {
          ++count;
          stream::detail::commit_frame(state, options.format, range.end);
          continue;
        }
      }
    }
    engine::result<std::optional<stream::detail::boundary>> framed =
        stream::detail::frame_next(input, options, state);
    if (!framed) {
      return std::unexpected<engine::error>{std::move(framed.error())};
    }
    if (!*framed) {
      break;
    }
    const stream::detail::boundary range = **framed;
    const std::string_view slice =
        input.substr(range.begin, range.end - range.begin);
    engine::result<void> validated =
        validate_detail::validate_impl(slice, options.value_options);
    if (!validated) {
      engine::error problem = std::move(validated.error());
      stream::detail::rebase_error(problem, range.begin, state.next_index,
                                   input);
      return std::unexpected<engine::error>{std::move(problem)};
    }
    ++count;
    stream::detail::commit_frame(state, options.format, range.end);
  }
  return count;
}

inline engine::result<std::size_t> validate_many(
    std::string_view input, stream::stream_format format,
    const engine::format::parse_options& options = {}) {
  stream::stream_options stream_options;
  stream_options.format = format;
  stream_options.value_options = options;
  return validate_many(input, stream_options);
}

inline bool is_valid_many(
    std::string_view input, const stream::stream_options& options = {}) {
  return validate_many(input, options).has_value();
}

inline bool is_valid_many(std::string_view input, stream::stream_format format,
                          const engine::format::parse_options& options = {}) {
  return validate_many(input, format, options).has_value();
}

inline engine::result<std::string> minify(std::string_view input) {
  return clean::minify(input);
}

inline engine::result<std::string> pretty(std::string_view input) {
  return clean::pretty(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, pretty_options>
inline engine::result<std::string> pretty(std::string_view input,
                                          const Options& options) {
  return clean::pretty(input, options);
}

inline engine::result<std::string> canonical(std::string_view input) {
  return clean::canonical(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, canonical_options>
inline engine::result<std::string> canonical(std::string_view input,
                                             const Options& options) {
  return clean::canonical(input, options);
}

inline engine::result<std::string> prune(std::string_view input) {
  return clean::prune(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, prune_options>
inline engine::result<std::string> prune(std::string_view input,
                                         const Options& options) {
  return clean::prune(input, options);
}

inline engine::result<std::string> merge(std::string_view left,
                                         std::string_view right) {
  return clean::merge(left, right);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, merge_options>
inline engine::result<std::string> merge(std::string_view left,
                                         std::string_view right,
                                         const Options& options) {
  return clean::merge(left, right, options);
}

inline engine::result<digest> fingerprint(std::string_view input) {
  return clean::fingerprint(input);
}

inline engine::result<std::string> shape(std::string_view input) {
  return clean::shape(input);
}

}  // namespace reflect::json
