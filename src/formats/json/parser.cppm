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
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

#if defined(__SSE2__)
#include <emmintrin.h>
#endif

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 16
// GCC 16 in C++26 mode zero-initializes automatic storage by default
// (P2795R5). The parser state objects and the returned document initialize
// every member through their constructors, so opt out of the eager zero-fill
// on the release compiler.
#define REFLECT_PARSER_INDETERMINATE [[indeterminate]]
#else
#define REFLECT_PARSER_INDETERMINATE
#endif

export module reflect.json.parser;

import reflect.engine;
import reflect.engine.format;
import reflect.json.lexer;
import reflect.simd;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.core;
import reflect.sanitize.runtime;
#endif

export namespace reflect::json::parser {

// Reusable parse scratch space for a stateful parser. It retains the
// pending-member, element, key-decode, and string-decode buffers across parse
// calls; reset() clears their sizes without releasing capacity. A workspace is
// move-only and is not synchronized: one workspace must not be used by
// concurrent parses.
class workspace {
 public:
  workspace() noexcept = default;
  workspace(workspace&&) noexcept = default;
  workspace& operator=(workspace&&) noexcept = default;
  workspace(const workspace&) = delete;
  workspace& operator=(const workspace&) = delete;

  void reset() noexcept {
    scratch_.clear();
    key_arena_.clear();
    pending_.clear();
    element_scratch_.clear();
  }

  std::string& scratch_buffer() noexcept { return scratch_; }
  std::string& key_buffer() noexcept { return key_arena_; }
  std::vector<engine::builder::range_entry>& pending_members() noexcept {
    return pending_;
  }
  std::vector<std::uint32_t>& element_buffer() noexcept {
    return element_scratch_;
  }

 private:
  std::string scratch_;
  std::string key_arena_;
  std::vector<engine::builder::range_entry> pending_;
  std::vector<std::uint32_t> element_scratch_;
};

}  // namespace reflect::json::parser

namespace reflect::json::parser::detail {

#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
inline void sanitize_decoded_string(std::string_view decoded) noexcept {
  reflect::sanitize::runtime::check_escape_decode_witness(
      decoded, reflect::sanitize::runtime::site_parser_decode_string);
}
#endif

inline bool is_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

inline bool is_whitespace_only(std::string_view input) noexcept {
  for (const char byte : input) {
    if (byte != ' ' && byte != '\t' && byte != '\n' && byte != '\r') {
      return false;
    }
  }
  return true;
}

inline engine::error_code code_for_message(std::string_view message) noexcept {
  if (message.starts_with("unexpected end") ||
      message.starts_with("unterminated")) {
    return engine::error_code::unexpected_eof;
  }
  if (message.starts_with("invalid literal")) {
    return engine::error_code::invalid_literal;
  }
  if (message.starts_with("number out of range")) {
    return engine::error_code::number_out_of_range;
  }
  if (message.starts_with("maximum nesting")) {
    return engine::error_code::max_depth;
  }
  if (message.starts_with("unexpected trailing")) {
    return engine::error_code::trailing_data;
  }
  if (message.starts_with("duplicate object key")) {
    return engine::error_code::duplicate_key;
  }
  return engine::error_code::syntax;
}

inline bool is_plain_string_byte_mode(unsigned char byte,
                                      bool validate_utf8) noexcept {
  if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
    return false;
  }
  return !validate_utf8 || byte < 0x80U;
}

// Bit 7 of every byte that is a quote, backslash, control byte, or (when
// validation is enabled) non-ASCII. Bytes are loaded in little-endian lane
// order so bit 8 * i corresponds to data[i] on every host byte order. Plain
// bytes never borrow across lanes, so the lowest set bit identifies the first
// special byte exactly.
inline std::uint64_t plain_word_mask(const char* bytes,
                                     bool validate_utf8) noexcept {
  constexpr std::uint64_t high_bits = 0x8080808080808080ULL;
  constexpr std::uint64_t low_bits = 0x0101010101010101ULL;
  constexpr std::uint64_t space_bytes = 0x2020202020202020ULL;
  constexpr std::uint64_t quote_bytes = 0x2222222222222222ULL;
  constexpr std::uint64_t slash_bytes = 0x5C5C5C5C5C5C5C5CULL;
  const std::uint64_t word = reflect::simd::detail::load_u64_le(bytes);
  const std::uint64_t control = (word - space_bytes) & ~word & high_bits;
  const std::uint64_t quoted = word ^ quote_bytes;
  const std::uint64_t quote = (quoted - low_bits) & ~quoted & high_bits;
  const std::uint64_t slashed = word ^ slash_bytes;
  const std::uint64_t backslash =
      (slashed - low_bits) & ~slashed & high_bits;
  std::uint64_t mask = control | quote | backslash;
  if (validate_utf8) {
    mask |= word & high_bits;
  }
  return mask;
}

#if defined(__SSE2__)
// Returns one bit per byte marking each quote, backslash, control
// (< 0x20), or (when validating UTF-8) non-ASCII byte in a 16-byte window.
// Bits are exact and the lowest set bit identifies the first event byte.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-WTU-local-entity-exposure"
#endif
REFLECT_ALWAYS_INLINE std::uint32_t string_event_bits_16(
    const char* bytes, bool validate_utf8) noexcept {
  const __m128i chunk =
      _mm_loadu_si128(reinterpret_cast<const __m128i*>(bytes));
  const __m128i quote = _mm_cmpeq_epi8(chunk, _mm_set1_epi8('"'));
  const __m128i backslash = _mm_cmpeq_epi8(chunk, _mm_set1_epi8('\\'));
  const __m128i control = _mm_cmpeq_epi8(
      _mm_subs_epu8(chunk, _mm_set1_epi8(0x1F)), _mm_setzero_si128());
  std::uint32_t bits = static_cast<std::uint32_t>(_mm_movemask_epi8(
      _mm_or_si128(_mm_or_si128(control, quote), backslash)));
  if (validate_utf8) {
    bits |= static_cast<std::uint32_t>(_mm_movemask_epi8(chunk));
  }
  return bits;
}
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
#endif

using pending_member = engine::builder::range_entry;

// Per-object member staging capacity held in parser stack storage. Objects
// with at most this many members emit their member range once after the
// object finishes, so nested container values never leave orphan member
// writes behind. Wider objects flush once to direct builder appends; a
// container value then rolls those appends back into the workspace pending
// buffer before parsing the nested container.
inline constexpr std::size_t local_member_capacity = 12;

// Starts the staged member in stack storage without initializing the unused
// capacity slots.
REFLECT_ALWAYS_INLINE void store_local_member(
    pending_member* entries, std::size_t index, std::uint32_t key_offset,
    std::uint32_t key_length, std::uint32_t value_index) noexcept {
  ::new (static_cast<void*>(entries + index))
      pending_member{key_offset, key_length, value_index};
}

// Validates one UTF-8 sequence starting at a non-ASCII byte. Returns the
// sequence length, or zero when the bytes are invalid so the caller falls back
// to the full decoder for exact diagnostics.
inline std::size_t utf8_sequence_length(const char* bytes, std::size_t index,
                                        std::size_t limit) noexcept {
  const unsigned char lead = static_cast<unsigned char>(bytes[index]);
  if (lead < 0xC2U || lead > 0xF4U) {
    return 0;
  }
  std::size_t length = 2;
  unsigned low = 0x80U;
  unsigned high = 0xBFU;
  if (lead >= 0xE0U) {
    length = 3;
    if (lead == 0xE0U) {
      low = 0xA0U;
    } else if (lead == 0xEDU) {
      high = 0x9FU;
    } else if (lead > 0xEFU) {
      length = 4;
      if (lead == 0xF0U) {
        low = 0x90U;
      } else if (lead == 0xF4U) {
        high = 0x8FU;
      }
    }
  }
  if (length > limit - index) {
    return 0;
  }
  const unsigned char second = static_cast<unsigned char>(bytes[index + 1]);
  if (second < low || second > high) {
    return 0;
  }
  for (std::size_t offset = 2; offset < length; ++offset) {
    const unsigned char continuation =
        static_cast<unsigned char>(bytes[index + offset]);
    if ((continuation & 0xC0U) != 0x80U) {
      return 0;
    }
  }
  return length;
}

inline void append_utf8_bytes(std::string& out, std::uint32_t code_point) {
  if (code_point <= 0x7FU) {
    out.push_back(static_cast<char>(code_point));
  } else if (code_point <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (code_point >> 6)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else if (code_point <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (code_point >> 12)));
    out.push_back(static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (code_point >> 18)));
    out.push_back(static_cast<char>(0x80U | ((code_point >> 12) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
  }
}

enum class number_result : std::uint8_t {
  ok,
  syntax_fallback,
  value_fallback,
};

struct leading_container_scan {
  char root_char = 0;
  bool depth_exceeded = false;
  std::size_t depth_offset = 0;
};

// Scan the leading container prefix shared by the full parser and the cold
// failure-only diagnostic pass. Both must report the same max_depth offset
// and precedence before any structural error inside the leading containers.
inline leading_container_scan scan_leading_containers(
    std::string_view input, std::size_t max_depth) noexcept {
  leading_container_scan result;
  std::size_t cursor = 0;
  std::size_t opened = 0;
  while (cursor < input.size()) {
    while (cursor < input.size() &&
           (input[cursor] == ' ' || input[cursor] == '\t' ||
            input[cursor] == '\n' || input[cursor] == '\r')) {
      ++cursor;
    }
    if (cursor >= input.size()) {
      break;
    }
    if (result.root_char == 0) {
      result.root_char = input[cursor];
    }
    if (input[cursor] != '[' && input[cursor] != '{') {
      break;
    }
    if (opened == max_depth) {
      result.depth_exceeded = true;
      result.depth_offset = cursor;
      return result;
    }
    ++opened;
    ++cursor;
  }
  return result;
}

class parser {
 public:
  parser(std::string_view input,
         const engine::format::parse_options& options, workspace& ws,
         bool borrow_source, bool padded_input, engine::document* reuse)
      : input_{input},
        cursor_{input},
        options_{options},
        borrowed_source_{borrow_source},
        padded_input_{padded_input},
        scratch_(ws.scratch_buffer()),
        key_arena_(ws.key_buffer()),
        pending_(ws.pending_members()),
        element_scratch_(ws.element_buffer()) {
    cursor_.validate_utf8 = options.validate_utf8;
    options_.max_depth = engine::format::effective_max_depth(options);
    if (reuse != nullptr) {
      builder_.adopt(std::move(*reuse));
    }
  }

  engine::result<engine::document> run() {
    if (input_.size() > std::numeric_limits<std::uint32_t>::max()) {
      error_.offset = 0;
      error_.message = "input too large";
      error_.code = engine::error_code::custom;
      return error_result();
    }
    const leading_container_scan leading =
        scan_leading_containers(input_, options_.max_depth);
    if (leading.depth_exceeded) {
      error_.offset = leading.depth_offset;
      error_.message = "maximum nesting depth exceeded";
      error_.code = engine::error_code::max_depth;
      return error_result();
    }
    const char root_char = leading.root_char;
    const std::size_t input_size = input_.size();
    const bool has_array =
        std::memchr(input_.data(), '[', input_size) != nullptr;
    const bool has_object =
        std::memchr(input_.data(), '{', input_size) != nullptr;
    const bool container_root = root_char == '[' || root_char == '{';
    const std::size_t node_reserve =
        container_root ? input_size / 6 + 16
                       : (root_char == 0 ? 0 : 2);
    builder_.reserve(node_reserve, 0,
                     has_array ? input_size / 8 + 16 : 0,
                     has_object ? input_size / 12 + 16 : 0);
    key_arena_.reserve(64);
    skip_whitespace();
    std::uint32_t root = 0;
    if (!parse_value(root, 0)) {
      return error_result();
    }
    skip_whitespace();
    if (pos_ != input_.size() && !options_.allow_trailing) {
      static_cast<void>(fail(pos_, "unexpected trailing data"));
      return error_result();
    }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_parser_witness(
        reflect::sanitize::core::parser_witness{
            input_.size(), pos_, source_base_, pending_.size(), input_},
        reflect::sanitize::runtime::site_parser_run);
#endif
    return builder_.finish(root);
  }

 private:
  const char* data() const noexcept { return input_.data(); }
  std::size_t size() const noexcept { return input_.size(); }
  char at(std::size_t index) const noexcept { return input_[index]; }

  void sync_cursor() noexcept { cursor_.pos = pos_; }
  void load_cursor() noexcept { pos_ = cursor_.pos; }

  std::unexpected<engine::error> error_result() {
    engine::locate_error(input_, error_);
    return std::unexpected<engine::error>{std::move(error_)};
  }

  // Copies the source arena only when a raw string, object key, or lazy
  // double range actually needs input-backed offsets. Purely numeric and
  // literal documents never allocate the text arena. The guard stays inline
  // at each token site so bound documents pay only a predictable flag test;
  // the cold helper keeps the arena setup out of the parser hot loops.
  REFLECT_ALWAYS_INLINE void ensure_source_bound() {
    if (!source_bound_) {
      bind_source_slow();
    }
  }

  REFLECT_NOINLINE void bind_source_slow() {
    const std::size_t input_size = input_.size();
    const std::size_t text_reserve =
        borrowed_source_ ? std::size_t{64}
                         : input_size + input_size / 2 + 64;
    builder_.reserve(0, text_reserve, 0, 0);
    source_base_ = borrowed_source_
                       ? builder_.bind_source_external(input_)
                       : builder_.bind_source(input_);
    source_bound_ = true;
  }

  bool fail(std::size_t offset, const char* message) {
    error_.offset = offset;
    error_.message = message;
    error_.code = code_for_message(message);
    return false;
  }

  bool fail(std::size_t offset, engine::error_code code,
            const char* message) {
    error_.offset = offset;
    error_.message = message;
    error_.code = code;
    return false;
  }

  void skip_whitespace() noexcept {
    if (pos_ < size()) {
      const unsigned char byte =
          static_cast<unsigned char>(data()[pos_]);
      if (byte > 0x20U) {
        return;
      }
      skip_whitespace_slow();
    }
  }

  // Skips whitespace and returns the next input byte through current. Returns
  // false only at end of input.
  bool skip_whitespace_peek(char& current) noexcept {
    const std::size_t limit = size();
    if (pos_ < limit) {
      const unsigned char byte =
          static_cast<unsigned char>(data()[pos_]);
      if (byte > 0x20U) {
        current = static_cast<char>(byte);
        return true;
      }
      skip_whitespace_slow();
      if (pos_ < limit) {
        current = data()[pos_];
        return true;
      }
    }
    return false;
  }

  // Skips whitespace and returns the next input byte, or '\0' at end of
  // input. Callers that need to distinguish an embedded NUL also check pos_.
  char skip_whitespace_byte() noexcept {
    if (pos_ < size()) {
      const unsigned char byte =
          static_cast<unsigned char>(data()[pos_]);
      if (byte > 0x20U) {
        return static_cast<char>(byte);
      }
      skip_whitespace_slow();
      if (pos_ < size()) {
        return data()[pos_];
      }
    }
    return '\0';
  }

  REFLECT_NOINLINE void skip_whitespace_slow() noexcept {
    std::size_t index = pos_;
    const std::size_t limit = size();
    const char* const bytes = data();
    const std::size_t scalar_start = index;
    while (index < limit) {
      const char value = bytes[index];
      if (value != ' ' && value != '\t' && value != '\n' && value != '\r') {
        break;
      }
      ++index;
    }
    if (index - scalar_start >= 16U && index < limit) {
      index = reflect::simd::skip_whitespace(input_, index);
    }
    pos_ = index;
  }

  // Scans a raw string body. Unescaped ASCII and valid UTF-8 runs need no
  // decoding and can reference the source copy directly. Escapes, control
  // bytes, invalid UTF-8, and unterminated input return false so the full
  // decoder reports the exact diagnostic.
  bool scan_string_fast(std::size_t quote_pos, std::size_t& stop) const noexcept {
    const std::size_t limit = size();
    const char* const bytes = data();
    const bool check_utf8 = options_.validate_utf8;
    std::size_t index = quote_pos + 1;
    const std::size_t fast_start = index;
    while (index < limit) {
      bool special = false;
      if (index + 8 <= limit || padded_input_) {
        const std::size_t remaining = limit - index;
        std::uint64_t mask = plain_word_mask(bytes + index, check_utf8);
        if (remaining < 8U) {
          mask &= (std::uint64_t{1} << (remaining * 8U)) - 1U;
        }
        if (mask != 0) {
          index +=
              static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
          special = true;
        } else {
          if (remaining <= 8U) {
            return false;
          }
          index += 8;
          if (index - fast_start >= 64U) {
            index = reflect::simd::scan_plain_run(input_, index);
            if (index >= limit) {
              return false;
            }
            special = true;
          }
        }
      } else {
        while (index < limit &&
               is_plain_string_byte_mode(
                   static_cast<unsigned char>(bytes[index]), check_utf8)) {
          ++index;
        }
        if (index >= limit) {
          return false;
        }
        special = true;
      }
      if (!special) {
        continue;
      }
      const unsigned char byte = static_cast<unsigned char>(bytes[index]);
      if (byte == 0x22U) {
        stop = index;
        return true;
      }
      if (byte == 0x5CU || byte < 0x20U) {
        return false;
      }
      if (!check_utf8) {
        if (byte >= 0x80U) {
          do {
            ++index;
          } while (index < limit &&
                   static_cast<unsigned char>(bytes[index]) >= 0x80U);
          continue;
        }
        return false;
      }
      if (byte < 0x80U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(bytes, index, limit);
      if (length == 0) {
        return false;
      }
      index += length;
    }
    return false;
  }

  template <std::size_t N>
  bool expect_literal(const char (&literal)[N]) {
    constexpr std::size_t length = N - 1;
    const std::size_t start = pos_;
    if (start + length <= size() &&
        std::memcmp(data() + start, literal, length) == 0) {
      pos_ = start + length;
      return true;
    }
    std::size_t offset = start;
    while (offset < size() && offset - start < length &&
           data()[offset] == literal[offset - start]) {
      ++offset;
    }
    return fail(offset, "invalid literal");
  }

  REFLECT_NOINLINE bool parse_number_slow(std::uint32_t& out) {
    sync_cursor();
    std::string_view raw;
    if (!cursor_.scan_number(raw, error_)) {
      return false;
    }
    load_cursor();
    const std::size_t offset = pos_ - raw.size();
    if (!engine::detail::validate_double_token(raw)) {
      return fail(offset, "number out of range");
    }
    ensure_source_bound();
    out = builder_.make_double_range(
        static_cast<std::uint32_t>(source_base_ + offset),
        static_cast<std::uint32_t>(raw.size()));
    return true;
  }

  REFLECT_NOINLINE bool parse_number_from_chars(std::uint32_t& out,
                                                 std::size_t start,
                                                 std::size_t end) {
    const std::string_view raw{data() + start, end - start};
    if (!engine::detail::validate_double_token(raw)) {
      return fail(start, "number out of range");
    }
    pos_ = end;
    ensure_source_bound();
    out = builder_.make_double_range(
        static_cast<std::uint32_t>(source_base_ + start),
        static_cast<std::uint32_t>(end - start));
    return true;
  }

  // Scans the fractional and exponent parts of a token that is already known
  // to contain a decimal point or exponent. The token is stored lazily once
  // its magnitude is known to be finite; boundary cases are validated with
  // the general conversion routine so parse-time range errors are identical.
  REFLECT_NOINLINE number_result parse_number_decimal_lazy(
      std::uint32_t& out, std::size_t start, std::size_t int_digits,
      bool int_zero, bool negative, const char* p, const char*& end_ptr) {
    const char* const bytes = data();
    const char* const end = bytes + size();
    std::size_t total_digits = int_digits;
    std::size_t first_nonzero = int_zero ? static_cast<std::size_t>(-1) : 0U;
    bool has_fraction = false;
    bool has_exponent = false;
    bool exponent_saturated = false;
    std::int64_t exponent = 0;
    if (p < end && *p == '.') {
      has_fraction = true;
      ++p;
      const char* const fraction_begin = p;
      while (p < end && is_digit(*p)) {
        if (first_nonzero == static_cast<std::size_t>(-1) && *p != '0') {
          first_nonzero = total_digits;
        }
        ++total_digits;
        ++p;
      }
      if (p == fraction_begin) {
        return number_result::syntax_fallback;
      }
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
      has_exponent = true;
      ++p;
      bool exp_negative = false;
      if (p < end && (*p == '+' || *p == '-')) {
        exp_negative = (*p == '-');
        ++p;
      }
      const char* const exp_begin = p;
      std::int64_t exp_value = 0;
      while (p < end && is_digit(*p)) {
        if (exp_value <= 1000000) {
          exp_value = exp_value * 10 + (*p - '0');
        } else {
          exponent_saturated = true;
        }
        ++p;
      }
      if (p == exp_begin) {
        return number_result::syntax_fallback;
      }
      exponent = exp_negative ? -exp_value : exp_value;
    }
    if (!has_fraction && !has_exponent) {
      return number_result::value_fallback;
    }
    end_ptr = p;
    if (first_nonzero == static_cast<std::size_t>(-1)) {
      const std::size_t token_end = static_cast<std::size_t>(p - bytes);
      pos_ = token_end;
      out = builder_.make_double(negative ? -0.0 : 0.0);
      return number_result::ok;
    }
    if (exponent_saturated) {
      return number_result::value_fallback;
    }
    const std::int64_t lead_exp =
        static_cast<std::int64_t>(int_digits) - 1 -
        static_cast<std::int64_t>(first_nonzero) + exponent;
    if (lead_exp >= -300 && lead_exp <= 300) {
      const std::size_t token_end = static_cast<std::size_t>(p - bytes);
      pos_ = token_end;
      ensure_source_bound();
      out = builder_.make_double_range(
          static_cast<std::uint32_t>(source_base_ + start),
          static_cast<std::uint32_t>(token_end - start));
      return number_result::ok;
    }
    return number_result::value_fallback;
  }

  bool parse_number(std::uint32_t& out) {
    const std::size_t start = pos_;
    const char* const bytes = data();
    const char* cursor = bytes + start;
    const char* const end = bytes + size();
    bool negative = false;
    if (cursor < end && *cursor == '-') {
      negative = true;
      ++cursor;
    }
    if (cursor >= end) {
      return parse_number_slow(out);
    }
    if (*cursor == '0') {
      ++cursor;
      if (cursor < end && is_digit(*cursor)) {
        return parse_number_slow(out);
      }
      if (cursor < end && (*cursor == '.' || *cursor == 'e' ||
                           *cursor == 'E')) {
        const char* token_end = nullptr;
        const number_result result = parse_number_decimal_lazy(
            out, start, 1, true, negative, cursor, token_end);
        if (result == number_result::ok) {
          return true;
        }
        if (result == number_result::value_fallback) {
          return parse_number_from_chars(
              out, start, static_cast<std::size_t>(token_end - bytes));
        }
        return parse_number_slow(out);
      }
      pos_ = static_cast<std::size_t>(cursor - bytes);
      out = builder_.make_int64(0);
      return true;
    }
    if (*cursor < '1' || *cursor > '9') {
      return parse_number_slow(out);
    }

    std::uint64_t magnitude = 0;
    std::size_t digits = 0;
    bool overflow = false;
    const char* scan = cursor;
    while (scan < end) {
      const char current = *scan;
      if (!is_digit(current)) {
        break;
      }
      if (digits < 19U) {
        magnitude = magnitude * 10U +
                    static_cast<std::uint64_t>(current - '0');
      } else {
        overflow = true;
      }
      ++digits;
      ++scan;
    }
    if (scan < end && (*scan == '.' || *scan == 'e' || *scan == 'E')) {
      const char* token_end = nullptr;
      const number_result result = parse_number_decimal_lazy(
          out, start, digits, false, negative, scan, token_end);
      if (result == number_result::ok) {
        return true;
      }
      if (result == number_result::value_fallback) {
        return parse_number_from_chars(
            out, start, static_cast<std::size_t>(token_end - bytes));
      }
      return parse_number_slow(out);
    }
    if (!overflow) {
      constexpr std::uint64_t positive_limit =
          static_cast<std::uint64_t>(
              std::numeric_limits<std::int64_t>::max());
      constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
      if (negative && magnitude <= negative_limit) {
        pos_ = static_cast<std::size_t>(scan - bytes);
        if (magnitude == negative_limit) {
          out = builder_.make_int64(
              std::numeric_limits<std::int64_t>::min());
        } else {
          out = builder_.make_int64(
              -static_cast<std::int64_t>(magnitude));
        }
        return true;
      }
      if (!negative && magnitude <= positive_limit) {
        pos_ = static_cast<std::size_t>(scan - bytes);
        out = builder_.make_int64(static_cast<std::int64_t>(magnitude));
        return true;
      }
    }
    return parse_number_from_chars(
        out, start, static_cast<std::size_t>(scan - bytes));
  }

  bool parse_string_value(std::uint32_t& out) {
    const std::size_t quote_pos = pos_;
    const std::size_t start = quote_pos + 1;
    std::size_t stop = 0;
    if (scan_string_fast(quote_pos, stop)) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
      if (options_.validate_utf8) {
        sanitize_decoded_string(std::string_view{input_.data() + start,
                                                 stop - start});
      }
#endif
      ensure_source_bound();
      out = builder_.make_string_range(
          static_cast<std::uint32_t>(source_base_ + start),
          static_cast<std::uint32_t>(stop - start));
      pos_ = stop + 1;
      return true;
    }
    sync_cursor();
    scratch_.clear();
    if (!cursor_.scan_string(scratch_, error_)) {
      return false;
    }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    if (options_.validate_utf8) {
      sanitize_decoded_string(scratch_);
    }
#endif
    load_cursor();
    out = builder_.make_string(scratch_);
    return true;
  }

  REFLECT_NOINLINE bool parse_array(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth || depth >= 1024U) {
      return fail(pos_, "maximum nesting depth exceeded");
    }
    ++pos_;  // consume '['
    skip_whitespace();
    if (pos_ >= size()) {
      return fail(pos_, "unterminated array");
    }
    if (at(pos_) == ']') {
      ++pos_;
      out = builder_.make_array_from(nullptr, 0);
      return true;
    }

    const std::size_t start_mark = builder_.element_mark();
    const std::size_t scratch_base = element_scratch_.size();
    bool fallback = false;
    std::size_t direct_count = 0;
    while (true) {
      std::uint32_t element = 0;
      if (!parse_value(element, depth + 1)) {
        element_scratch_.resize(scratch_base);
        return false;
      }
      if (!fallback &&
          builder_.element_mark() == start_mark + direct_count) {
        builder_.push_element(element);
        ++direct_count;
      } else {
        if (!fallback) {
          fallback = true;
          for (std::size_t rel = 0; rel < direct_count; ++rel) {
            element_scratch_.push_back(
                builder_.element_at(start_mark + rel));
          }
        }
        element_scratch_.push_back(element);
      }

      char separator = 0;
      if (!skip_whitespace_peek(separator)) {
        element_scratch_.resize(scratch_base);
        return fail(pos_, "expected ',' or ']'");
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        if (!fallback) {
          out = builder_.make_array_since(start_mark);
        } else {
          const std::size_t count =
              element_scratch_.size() - scratch_base;
          out = builder_.make_array_from(
              element_scratch_.data() + scratch_base, count);
          element_scratch_.resize(scratch_base);
        }
        return true;
      }
      element_scratch_.resize(scratch_base);
      return fail(pos_, "expected ',' or ']'");
    }
  }

  REFLECT_NOINLINE bool parse_object(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth || depth >= 1024U) {
      return fail(pos_, "maximum nesting depth exceeded");
    }
    ++pos_;  // consume '{'
    skip_whitespace();
    if (pos_ >= size()) {
      return fail(pos_, "unterminated object");
    }
    if (at(pos_) == '}') {
      ++pos_;
      out = builder_.make_object_from(nullptr, 0);
      return true;
    }

    // local keeps members in stack staging until the object ends. direct
    // appends wide-object members to the builder directly and rolls them
    // back to pending before parsing a container value. pending stages the
    // remaining members in the workspace buffer and emits them once at end.
    enum class member_stage { local, direct, pending };
    const std::size_t pending_mark = pending_.size();
    REFLECT_PARSER_INDETERMINATE alignas(pending_member) unsigned char
        local_storage[sizeof(pending_member) * local_member_capacity];
    pending_member* const local_members =
        reinterpret_cast<pending_member*>(local_storage);
    std::size_t local_count = 0;
    std::size_t direct_start = 0;
    member_stage stage = member_stage::local;
    const char* const input_data = data();
    const bool reject =
        options_.duplicates == engine::format::duplicate_keys::reject;
    std::optional<std::unordered_set<std::string>> seen_keys;
    if (reject) {
      seen_keys.emplace();
      seen_keys->reserve(8);
    }
    std::uint64_t seen_key_lengths = 0;

    while (true) {
      if (stage == member_stage::local &&
          local_count == local_member_capacity) {
        direct_start = builder_.member_count();
        for (std::size_t i = 0; i < local_count; ++i) {
          builder_.push_member_range(local_members[i].key_offset,
                                     local_members[i].key_length,
                                     local_members[i].value_index);
        }
        local_count = 0;
        stage = member_stage::direct;
      }
      char next = 0;
      if (!skip_whitespace_peek(next)) {
        pending_.resize(pending_mark);
        return fail(pos_, "unterminated object");
      }
      if (next != '"') {
        pending_.resize(pending_mark);
        return fail(pos_, "expected string key");
      }
      const std::size_t key_quote = pos_;

      bool key_from_input = false;
      std::size_t key_offset = 0;
      std::size_t key_length = 0;
      const char* key_ptr = nullptr;
      const std::size_t key_start = pos_ + 1;
      std::size_t key_stop = 0;
      if (scan_string_fast(pos_, key_stop)) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        if (options_.validate_utf8) {
          sanitize_decoded_string(std::string_view{
              input_data + key_start, key_stop - key_start});
        }
#endif
        key_from_input = true;
        key_offset = key_start;
        key_length = key_stop - key_start;
        key_ptr = input_data + key_offset;
        pos_ = key_stop + 1;
      } else {
        sync_cursor();
        key_arena_.clear();
        if (!cursor_.scan_string(key_arena_, error_)) {
          pending_.resize(pending_mark);
          return false;
        }
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        if (options_.validate_utf8) {
          sanitize_decoded_string(key_arena_);
        }
#endif
        load_cursor();
        key_length = key_arena_.size();
        key_ptr = key_arena_.data();
      }

      std::size_t duplicate_index = 0;
      bool duplicate_found = false;
      bool duplicate_in_pending = false;
      if (reject) {
        if (!seen_keys->insert(std::string{key_ptr, key_length}).second) {
          pending_.resize(pending_mark);
          return fail(key_quote, engine::error_code::duplicate_key,
                      "duplicate object key");
        }
      } else {
        bool check_duplicate = true;
        if (key_length < 64U) {
          const std::uint64_t length_bit = std::uint64_t{1} << key_length;
          check_duplicate = (seen_key_lengths & length_bit) != 0U;
          seen_key_lengths |= length_bit;
        }
        if (check_duplicate) {
          if (stage == member_stage::local) {
            for (std::size_t i = 0; i < local_count; ++i) {
              const pending_member& entry = local_members[i];
              if (entry.key_length != key_length) {
                continue;
              }
              const std::string_view existing =
                  builder_.text_view(entry.key_offset, entry.key_length);
              if (key_length == 0 ||
                  std::memcmp(existing.data(), key_ptr, key_length) == 0) {
                duplicate_index = i;
                duplicate_found = true;
                break;
              }
            }
          } else if (stage == member_stage::direct) {
            const std::size_t current_end = builder_.member_count();
            for (std::size_t i = direct_start; i < current_end; ++i) {
              if (builder_.member_key_equals(i, key_ptr, key_length)) {
                duplicate_index = i;
                duplicate_found = true;
                break;
              }
            }
          } else {
            for (std::size_t i = pending_mark; i < pending_.size(); ++i) {
              const pending_member& entry = pending_[i];
              if (entry.key_length != key_length) {
                continue;
              }
              const std::string_view existing =
                  builder_.text_view(entry.key_offset, entry.key_length);
              if (key_length == 0 ||
                  std::memcmp(existing.data(), key_ptr, key_length) == 0) {
                duplicate_index = i;
                duplicate_found = true;
                duplicate_in_pending = true;
                break;
              }
            }
          }
        }
      }

      char colon = 0;
      if (!skip_whitespace_peek(colon) || colon != ':') {
        pending_.resize(pending_mark);
        return fail(pos_, "expected ':' after object key");
      }
      ++pos_;

      std::uint32_t key_text_offset = 0;
      if (key_from_input) {
        ensure_source_bound();
        key_text_offset =
            static_cast<std::uint32_t>(source_base_ + key_offset);
      } else {
        key_text_offset = builder_.append_text(
            std::string_view{key_ptr, key_length});
        key_arena_.clear();
      }

      if (stage == member_stage::direct) {
        char value_token = 0;
        if (skip_whitespace_peek(value_token) &&
            (value_token == '{' || value_token == '[')) {
          const std::size_t current_end = builder_.member_count();
          pending_.reserve(pending_.size() +
                           (current_end - direct_start));
          for (std::size_t index = direct_start; index < current_end;
               ++index) {
            pending_.push_back(pending_member{
                builder_.member_key_offset(index),
                builder_.member_key_length(index),
                builder_.member_value_index(index)});
          }
          builder_.truncate_members(direct_start);
          stage = member_stage::pending;
          if (duplicate_found && !duplicate_in_pending) {
            duplicate_index =
                pending_mark + (duplicate_index - direct_start);
            duplicate_in_pending = true;
          }
        }
      }

      std::uint32_t member_value = 0;
      if (!parse_value(member_value, depth + 1)) {
        pending_.resize(pending_mark);
        return false;
      }

      if (duplicate_found) {
        // Duplicate key conflict resolution follows parse_options.
        if (options_.duplicates ==
            engine::format::duplicate_keys::last_wins) {
          if (duplicate_in_pending) {
            pending_[duplicate_index].value_index = member_value;
          } else if (stage == member_stage::local) {
            local_members[duplicate_index].value_index = member_value;
          } else {
            builder_.set_member_value_index(duplicate_index, member_value);
          }
        }
        // first_wins keeps the existing value and ignores the duplicate.
      } else if (stage == member_stage::local) {
        store_local_member(local_members, local_count, key_text_offset,
                           static_cast<std::uint32_t>(key_length),
                           member_value);
        ++local_count;
      } else if (stage == member_stage::direct) {
        builder_.push_member_range(
            key_text_offset, static_cast<std::uint32_t>(key_length),
            member_value);
      } else {
        pending_.push_back(pending_member{
            key_text_offset, static_cast<std::uint32_t>(key_length),
            member_value});
      }

      char separator = 0;
      if (!skip_whitespace_peek(separator)) {
        pending_.resize(pending_mark);
        return fail(pos_, "expected ',' or '}'");
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == '}') {
        ++pos_;
        break;
      }
      pending_.resize(pending_mark);
      return fail(pos_, "expected ',' or '}'");
    }

    if (stage == member_stage::local) {
      out = builder_.make_object_from_ranges(local_members, local_count);
    } else if (stage == member_stage::direct) {
      out = builder_.make_object_since(direct_start);
    } else {
      const std::size_t count = pending_.size() - pending_mark;
      out = builder_.make_object_from_ranges(
          pending_.data() + pending_mark, count);
      pending_.resize(pending_mark);
    }
    return true;
  }

  bool parse_value(std::uint32_t& out, std::size_t depth) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_parser_witness(
        reflect::sanitize::core::parser_witness{
            input_.size(), pos_, source_base_, 0, input_, depth,
            options_.max_depth, false},
        reflect::sanitize::runtime::site_parser_value_boundary);
#endif
    char current = 0;
    if (!skip_whitespace_peek(current)) {
      return fail(pos_, "unexpected end of input");
    }
    switch (current) {
      case 'n':
        if (!expect_literal("null")) {
          return false;
        }
        out = builder_.make_null();
        return true;
      case 't':
        if (!expect_literal("true")) {
          return false;
        }
        out = builder_.make_bool(true);
        return true;
      case 'f':
        if (!expect_literal("false")) {
          return false;
        }
        out = builder_.make_bool(false);
        return true;
      case '"':
        return parse_string_value(out);
      case '[':
        return parse_array(out, depth);
      case '{':
        return parse_object(out, depth);
      default:
        if (current == '-' || is_digit(current)) {
          return parse_number(out);
        }
        return fail(pos_, "expected value");
    }
  }

  std::string_view input_;
  lexer::cursor cursor_;
  engine::builder builder_;
  engine::error error_;
  engine::format::parse_options options_{};
  std::size_t pos_ = 0;
  std::uint32_t source_base_ = 0;
  bool borrowed_source_ = false;
  bool padded_input_ = false;
  std::string& scratch_;
  std::string& key_arena_;
  std::vector<pending_member>& pending_;
  std::vector<std::uint32_t>& element_scratch_;
  bool source_bound_ = false;
};

// Valid-input fast parser. It builds the same document as parser using
// 64-byte SIMD classification masks for string boundaries, UTF-8 events,
// whitespace, and digit runs. Any syntax error, suspicious byte, unsupported
// option, depth overrun, or over-range number abandons the partial document
// and returns false so the full parser above reports exact diagnostics.
class fast_parser {
 public:
  static constexpr std::size_t fast_depth_limit = 128;
  fast_parser(std::string_view input,
              const engine::format::parse_options& options, workspace& ws,
              bool borrow_source, bool padded_input,
              engine::document* reuse)
      : input_{input},
        options_{options},
        data_{input.data()},
        size_{input.size()},
        borrowed_source_{borrow_source},
        padded_input_{padded_input},
        scratch_(ws.scratch_buffer()),
        key_arena_(ws.key_buffer()),
        pending_(ws.pending_members()),
        element_scratch_(ws.element_buffer()) {
    options_.max_depth = engine::format::effective_max_depth(options);
    if (reuse != nullptr) {
      builder_.adopt(std::move(*reuse));
    }
  }

  bool run() {
    if (size_ > std::numeric_limits<std::uint32_t>::max() ||
        options_.duplicates == engine::format::duplicate_keys::reject) {
      return false;
    }
    text_reserve_ = borrowed_source_ ? std::size_t{64}
                                     : size_ + size_ / 2 + 64;
    constexpr std::size_t kSmallInputLimit = 4096U;
    if (size_ > kSmallInputLimit) {
      skip_ws();
      if (pos_ >= size_) {
        return false;
      }
      // Classify large inputs with a bounded probe starting at the root value
      // so number-only payloads do not reserve unused container storage while
      // still avoiding a scan of the full payload. Reserve is a capacity hint;
      // stores grow on demand for any structure beyond the probed prefix.
      constexpr std::size_t kCapacityProbeLimit = 4096U;
      const std::size_t remaining = size_ - pos_;
      const std::size_t probe =
          remaining < kCapacityProbeLimit ? remaining : kCapacityProbeLimit;
      const char root_byte = data_[pos_];
      const bool container_root =
          root_byte == '[' || root_byte == '{';
      const bool has_array =
          root_byte == '[' ||
          std::memchr(data_ + pos_, '[', probe) != nullptr;
      const bool has_object =
          root_byte == '{' ||
          std::memchr(data_ + pos_, '{', probe) != nullptr;
      const std::size_t node_reserve =
          container_root ? size_ / 6 + 16 : 2;
      builder_.reserve(node_reserve, text_reserve_,
                       has_array ? size_ / 8 + 16 : 0,
                       has_object ? size_ / 12 + 16 : 0);
      source_base_ = borrowed_source_ ? builder_.bind_source_external(input_)
                                      : builder_.bind_source(input_);
      source_bound_ = true;
    } else {
      skip_ws();
      if (pos_ >= size_) {
        return false;
      }
      const char root_byte = data_[pos_];
      if (root_byte == '[' || root_byte == '{') {
        const bool has_array =
            root_byte == '[' || std::memchr(data_, '[', size_) != nullptr;
        const bool has_object =
            root_byte == '{' || std::memchr(data_, '{', size_) != nullptr;
        const bool has_string = std::memchr(data_, '"', size_) != nullptr;
        builder_.reserve(size_ / 6 + 16, has_string ? text_reserve_ : 0,
                         has_array ? size_ / 8 + 16 : 0,
                         has_object ? size_ / 12 + 16 : 0);
      }
    }
    if (!parse_value(root_, 0)) {
      return false;
    }
    skip_ws();
    if (pos_ != size_ && !options_.allow_trailing) {
      return false;
    }
    return true;
  }

  engine::document release_document() {
    return builder_.release_document();
  }

  engine::document finish() {
    return builder_.finish(root_);
  }

 private:

  void skip_ws() noexcept {
    if (pos_ >= size_) {
      return;
    }
    if (static_cast<unsigned char>(data_[pos_]) > 0x20U) {
      return;
    }
    skip_ws_slow();
  }

  static bool is_json_whitespace(unsigned char byte) noexcept {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
  }

  REFLECT_NOINLINE void skip_ws_slow() noexcept {
    std::size_t index = pos_;
    const std::size_t limit = size_;
    const char* const bytes = data_;
    const std::size_t start = index;
    while (index < limit) {
      const unsigned char byte = static_cast<unsigned char>(bytes[index]);
      if (!is_json_whitespace(byte)) {
        break;
      }
      ++index;
    }
    if (index - start >= 16U && index < limit) {
      index = reflect::simd::skip_whitespace(input_, index);
    }
    pos_ = index;
  }

  REFLECT_NOINLINE bool skip_ws_peek_slow(char& current) noexcept {
    skip_ws_slow();
    if (pos_ < size_) {
      current = data_[pos_];
      return true;
    }
    return false;
  }

  REFLECT_ALWAYS_INLINE bool skip_ws_peek(char& current) noexcept {
    if (pos_ >= size_) {
      return false;
    }
    const unsigned char byte = static_cast<unsigned char>(data_[pos_]);
    if (byte > 0x20U) {
      current = static_cast<char>(byte);
      return true;
    }
    if (byte == ' ') {
      ++pos_;
      if (pos_ >= size_) {
        return false;
      }
      const unsigned char next = static_cast<unsigned char>(data_[pos_]);
      if (next > 0x20U) {
        current = static_cast<char>(next);
        return true;
      }
    }
    return skip_ws_peek_slow(current);
  }

  REFLECT_NOINLINE void bind_source_on_demand() {
    if (text_reserve_ != 0) {
      builder_.reserve(0, text_reserve_, 0, 0);
    }
    source_base_ = borrowed_source_ ? builder_.bind_source_external(input_)
                                    : builder_.bind_source(input_);
    source_bound_ = true;
  }

  REFLECT_ALWAYS_INLINE void ensure_source_bound() {
    if (!source_bound_) {
      bind_source_on_demand();
    }
  }

  enum class string_event : std::uint8_t { continue_scan, done, fail };

  REFLECT_ALWAYS_INLINE string_event handle_string_event(
      std::size_t event_pos, std::size_t& next_index, std::size_t& stop,
      bool& escaped) noexcept {
    const unsigned char byte =
        static_cast<unsigned char>(data_[event_pos]);
    if (byte == 0x22U) {
      stop = event_pos;
      escaped = false;
      return string_event::done;
    }
    if (byte == 0x5CU) {
      stop = event_pos;
      escaped = true;
      return string_event::done;
    }
    if (byte < 0x20U) {
      return string_event::fail;
    }
    if (!options_.validate_utf8) {
      next_index = event_pos + 1U;
      return string_event::continue_scan;
    }
    const std::size_t length =
        utf8_sequence_length(data_, event_pos, size_);
    if (length == 0) {
      return string_event::fail;
    }
    next_index = event_pos + length;
    return string_event::continue_scan;
  }

  // Long string bodies: 16-byte SSE2 event scans, a SIMD plain-run scan
  // once an ASCII run is long enough, and a word/scalar tail. Kept out of
  // line so short keys pay no code size or register pressure on the inline
  // fast path.
  REFLECT_NOINLINE bool scan_string_end_slow(std::size_t index,
                                              std::size_t& stop,
                                              bool& escaped) noexcept {
    const bool check_utf8 = options_.validate_utf8;
    const char* const data = data_;
    const std::size_t size = size_;
    std::size_t plain_run = 0;
#if defined(__SSE2__)
    while (index < size && (padded_input_ || index + 16U <= size)) {
      const std::size_t remaining = size - index;
      std::uint32_t bits = string_event_bits_16(data + index, check_utf8);
      if (remaining < 16U) {
        bits &= (std::uint32_t{1} << remaining) - 1U;
      }
      if (bits != 0U) {
        const std::size_t event_pos =
            index + static_cast<std::size_t>(std::countr_zero(bits));
        const string_event result =
            handle_string_event(event_pos, index, stop, escaped);
        if (result == string_event::done) {
          return true;
        }
        if (result == string_event::fail) {
          return false;
        }
        plain_run = 0;
        continue;
      }
      if (remaining <= 16U) {
        return false;
      }
      index += 16U;
      plain_run += 16U;
      if (plain_run >= 16U) {
        index = reflect::simd::scan_plain_run(input_, index);
        if (index >= size) {
          return false;
        }
        std::size_t next_index = index;
        const string_event result =
            handle_string_event(index, next_index, stop, escaped);
        if (result == string_event::done) {
          return true;
        }
        if (result == string_event::fail) {
          return false;
        }
        index = next_index;
        plain_run = 0;
      }
    }
#endif
    while (index < size && (padded_input_ || index + 8U <= size)) {
      const std::size_t remaining = size - index;
      std::uint64_t mask = plain_word_mask(data + index, check_utf8);
      if (remaining < 8U) {
        mask &= (std::uint64_t{1} << (remaining * 8U)) - 1U;
      }
      if (mask != 0) {
        const std::size_t event_pos =
            index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
        const string_event result =
            handle_string_event(event_pos, index, stop, escaped);
        if (result == string_event::done) {
          return true;
        }
        if (result == string_event::fail) {
          return false;
        }
        plain_run = 0;
        continue;
      }
      if (remaining <= 8U) {
        return false;
      }
      index += 8U;
      plain_run += 8U;
      if (plain_run >= 16U) {
        index = reflect::simd::scan_plain_run(input_, index);
        if (index >= size) {
          return false;
        }
        std::size_t next_index = index;
        const string_event result =
            handle_string_event(index, next_index, stop, escaped);
        if (result == string_event::done) {
          return true;
        }
        if (result == string_event::fail) {
          return false;
        }
        index = next_index;
        plain_run = 0;
      }
    }
    while (index < size) {
      const unsigned char byte =
          static_cast<unsigned char>(data_[index]);
      if (byte == 0x22U) {
        stop = index;
        escaped = false;
        return true;
      }
      if (byte == 0x5CU) {
        stop = index;
        escaped = true;
        return true;
      }
      if (byte < 0x20U) {
        return false;
      }
      if (check_utf8 && byte >= 0x80U) {
        const std::size_t length =
            utf8_sequence_length(data, index, size);
        if (length == 0) {
          return false;
        }
        index += length;
        continue;
      }
      ++index;
    }
    return false;
  }

  REFLECT_ALWAYS_INLINE bool scan_string_end(
      std::size_t quote_pos, std::size_t& stop, bool& escaped) noexcept {
    const bool check_utf8 = options_.validate_utf8;
    const std::size_t index = quote_pos + 1U;
#if defined(__SSE2__)
    if (index < size_ && (padded_input_ || index + 16U <= size_)) {
      const std::size_t remaining = size_ - index;
      std::uint32_t bits = string_event_bits_16(data_ + index, check_utf8);
      if (remaining < 16U) {
        bits &= (std::uint32_t{1} << remaining) - 1U;
      }
      if (bits != 0U) {
        const std::size_t event_pos =
            index + static_cast<std::size_t>(std::countr_zero(bits));
        const unsigned char byte =
            static_cast<unsigned char>(data_[event_pos]);
        if (byte == '"') {
          stop = event_pos;
          escaped = false;
          return true;
        }
        if (byte == '\\') {
          stop = event_pos;
          escaped = true;
          return true;
        }
        if (byte < 0x20U) {
          return false;
        }
        return scan_string_end_slow(index, stop, escaped);
      }
      if (remaining <= 16U) {
        return false;
      }
      return scan_string_end_slow(index + 16U, stop, escaped);
    }
#else
    if (index < size_ && (padded_input_ || index + 8U <= size_)) {
      const std::size_t remaining = size_ - index;
      std::uint64_t mask = plain_word_mask(data_ + index, check_utf8);
      if (remaining < 8U) {
        mask &= (std::uint64_t{1} << (remaining * 8U)) - 1U;
      }
      if (mask != 0) {
        const std::size_t event_pos =
            index + (static_cast<std::size_t>(std::countr_zero(mask)) >> 3U);
        const unsigned char byte =
            static_cast<unsigned char>(data_[event_pos]);
        if (byte == '"') {
          stop = event_pos;
          escaped = false;
          return true;
        }
        if (byte == '\\') {
          stop = event_pos;
          escaped = true;
          return true;
        }
        if (byte < 0x20U) {
          return false;
        }
        return scan_string_end_slow(index, stop, escaped);
      }
      if (remaining <= 8U) {
        return false;
      }
      return scan_string_end_slow(index + 8U, stop, escaped);
    }
#endif
    return scan_string_end_slow(index, stop, escaped);
  }

  REFLECT_NOINLINE bool decode_string(std::size_t quote_pos,
                                      std::size_t first_stop,
                                      std::string& out) {
    const bool check_utf8 = options_.validate_utf8;
    const char* const data = data_;
    const unsigned char* const bytes =
        reinterpret_cast<const unsigned char*>(data);
    const std::size_t size = size_;
    out.clear();
    const std::size_t content_start = quote_pos + 1U;
    if (first_stop > content_start) {
      out.assign(data + content_start, first_stop - content_start);
    }
    std::size_t index = first_stop;
    std::size_t segment_start = first_stop;
    const auto parse_hex4 = [&](std::uint32_t& value) noexcept {
      if (size - index < 4U) {
        return false;
      }
      std::uint32_t decoded = 0;
      for (std::size_t digit = 0; digit < 4U; ++digit) {
        const unsigned char ch = bytes[index + digit];
        std::uint32_t nibble = 0;
        if (ch >= '0' && ch <= '9') {
          nibble = static_cast<std::uint32_t>(ch - '0');
        } else if (ch >= 'a' && ch <= 'f') {
          nibble = static_cast<std::uint32_t>(ch - 'a' + 10);
        } else if (ch >= 'A' && ch <= 'F') {
          nibble = static_cast<std::uint32_t>(ch - 'A' + 10);
        } else {
          return false;
        }
        decoded = (decoded << 4U) | nibble;
      }
      index += 4U;
      value = decoded;
      return true;
    };
    while (true) {
      bool found_event = false;
#if defined(__SSE2__)
      while (index + 16U <= size) {
        const std::uint32_t bits =
            string_event_bits_16(data + index, check_utf8);
        if (bits != 0U) {
          index += static_cast<std::size_t>(std::countr_zero(bits));
          found_event = true;
          break;
        }
        index += 16U;
      }
#endif
      if (!found_event) {
        while (index + 8U <= size) {
          const std::uint64_t mask = plain_word_mask(data + index, check_utf8);
          if (mask != 0) {
            index += static_cast<std::size_t>(std::countr_zero(mask)) >> 3U;
            found_event = true;
            break;
          }
          index += 8U;
        }
      }
      if (!found_event && index + 8U > size) {
        while (index < size) {
          const unsigned char byte = bytes[index];
          if (byte == 0x22U || byte == 0x5CU || byte < 0x20U ||
              (check_utf8 && byte >= 0x80U)) {
            break;
          }
          ++index;
        }
      }
      if (index >= size) {
        return false;
      }
      const unsigned char byte = bytes[index];
      if (byte == 0x22U) {
        if (index > segment_start) {
          out.append(data + segment_start, index - segment_start);
        }
        pos_ = index + 1U;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        if (check_utf8) {
          sanitize_decoded_string(out);
        }
#endif
        return true;
      }
      if (byte == 0x5CU) {
        if (index > segment_start) {
          out.append(data + segment_start, index - segment_start);
        }
        ++index;
        if (index >= size) {
          return false;
        }
        const unsigned char escaped = bytes[index++];
        switch (escaped) {
          case 0x22U:
            out.push_back('"');
            break;
          case 0x5CU:
            out.push_back('\\');
            break;
          case 0x2FU:
            out.push_back('/');
            break;
          case 0x62U:
            out.push_back('\b');
            break;
          case 0x66U:
            out.push_back('\f');
            break;
          case 0x6EU:
            out.push_back('\n');
            break;
          case 0x72U:
            out.push_back('\r');
            break;
          case 0x74U:
            out.push_back('\t');
            break;
          case 0x75U: {
            std::uint32_t code_point = 0;
            if (!parse_hex4(code_point)) {
              return false;
            }
            if (code_point >= 0xD800U && code_point <= 0xDBFFU) {
              if (size - index < 2U || data[index] != '\\' ||
                  data[index + 1U] != 'u') {
                return false;
              }
              index += 2U;
              std::uint32_t low = 0;
              if (!parse_hex4(low) || low < 0xDC00U || low > 0xDFFFU) {
                return false;
              }
              code_point =
                  0x10000U + ((code_point - 0xD800U) << 10U) + (low - 0xDC00U);
            } else if (code_point >= 0xDC00U && code_point <= 0xDFFFU) {
              return false;
            }
            detail::append_utf8_bytes(out, code_point);
            break;
          }
          default:
            return false;
        }
        segment_start = index;
        continue;
      }
      if (byte < 0x20U) {
        return false;
      }
      const std::size_t length = utf8_sequence_length(data, index, size);
      if (length == 0) {
        return false;
      }
      index += length;
    }
  }

  REFLECT_ALWAYS_INLINE void set_double_range(
      std::uint32_t& out, const char* start, const char* stop) {
    ensure_source_bound();
    const std::size_t offset = static_cast<std::size_t>(start - data_);
    const std::size_t length = static_cast<std::size_t>(stop - start);
    pos_ = static_cast<std::size_t>(stop - data_);
    out = builder_.make_double_range(
        static_cast<std::uint32_t>(source_base_ + offset),
        static_cast<std::uint32_t>(length));
  }

  REFLECT_NOINLINE bool parse_decimal(std::uint32_t& out, const char* start,
                                       const char* point,
                                       std::size_t int_digits, bool int_zero,
                                       bool negative) {
    const char* p = point;
    const char* const end = data_ + size_;
    const std::size_t no_nonzero = std::numeric_limits<std::size_t>::max();
    std::size_t total_digits = int_digits;
    std::size_t first_nonzero = int_zero ? no_nonzero : 0U;
    bool has_fraction = false;
    bool has_exponent = false;
    bool exponent_saturated = false;
    std::int64_t exponent = 0;
    if (p < end && *p == '.') {
      has_fraction = true;
      ++p;
      const char* const fraction_begin = p;
      while (p < end && is_digit(*p)) {
        if (first_nonzero == no_nonzero && *p != '0') {
          first_nonzero = total_digits;
        }
        ++total_digits;
        ++p;
      }
      if (p == fraction_begin) {
        return false;
      }
    }
    if (p < end && (*p == 'e' || *p == 'E')) {
      has_exponent = true;
      ++p;
      bool exp_negative = false;
      if (p < end && (*p == '+' || *p == '-')) {
        exp_negative = (*p == '-');
        ++p;
      }
      const char* const exp_begin = p;
      std::int64_t exp_value = 0;
      while (p < end && is_digit(*p)) {
        if (exp_value <= 1000000) {
          exp_value = exp_value * 10 + static_cast<std::int64_t>(*p - '0');
        } else {
          exponent_saturated = true;
        }
        ++p;
      }
      if (p == exp_begin) {
        return false;
      }
      exponent = exp_negative ? -exp_value : exp_value;
    }
    if (!has_fraction && !has_exponent) {
      return false;
    }
    if (first_nonzero == no_nonzero) {
      pos_ = static_cast<std::size_t>(p - data_);
      out = builder_.make_double(negative ? -0.0 : 0.0);
      return true;
    }
    if (exponent_saturated) {
      return false;
    }
    const std::int64_t lead_exp =
        static_cast<std::int64_t>(int_digits) - 1 -
        static_cast<std::int64_t>(first_nonzero) + exponent;
    if (lead_exp < -300 || lead_exp > 300) {
      return false;
    }
    set_double_range(out, start, p);
    return true;
  }

  enum class fixed_decimal_status : std::uint8_t { done, fallback, invalid };

  // Fast path for plain fractional numbers without an exponent. Values outside
  // the lazy range window fall back to parse_decimal so range diagnostics stay
  // identical; all-zero fractions still materialize signed zero exactly as
  // parse_decimal does.
  REFLECT_ALWAYS_INLINE fixed_decimal_status parse_fixed_decimal(
      std::uint32_t& out, const char* start, const char* point,
      std::size_t int_digits, bool int_zero, bool negative) {
    const char* const end = data_ + size_;
    const char* q = point + 1;
    const char* const fraction_begin = q;
    while (q < end && is_digit(*q)) {
      ++q;
    }
    if (q == fraction_begin) {
      return fixed_decimal_status::invalid;
    }
    if (q < end && (*q == 'e' || *q == 'E')) {
      return fixed_decimal_status::fallback;
    }
    std::size_t first_nonzero = 0;
    if (int_zero) {
      constexpr std::size_t no_nonzero =
          std::numeric_limits<std::size_t>::max();
      first_nonzero = no_nonzero;
      for (const char* s = fraction_begin; s < q; ++s) {
        if (*s != '0') {
          first_nonzero = 1U + static_cast<std::size_t>(s - fraction_begin);
          break;
        }
      }
      if (first_nonzero == no_nonzero) {
        pos_ = static_cast<std::size_t>(q - data_);
        out = builder_.make_double(negative ? -0.0 : 0.0);
        return fixed_decimal_status::done;
      }
    }
    const std::int64_t lead_exp =
        static_cast<std::int64_t>(int_digits) - 1 -
        static_cast<std::int64_t>(first_nonzero);
    if (lead_exp < -300 || lead_exp > 300) {
      return fixed_decimal_status::fallback;
    }
    set_double_range(out, start, q);
    return fixed_decimal_status::done;
  }

  REFLECT_ALWAYS_INLINE bool parse_number(std::uint32_t& out) {
    const char* const start = data_ + pos_;
    const char* p = start;
    const char* const end = data_ + size_;
    bool negative = false;
    if (p < end && *p == '-') {
      negative = true;
      ++p;
    }
    if (p >= end) {
      return false;
    }
    if (*p == '0') {
      ++p;
      if (p < end && is_digit(*p)) {
        return false;
      }
      if (p < end && (*p == '.' || *p == 'e' || *p == 'E')) {
        if (*p == '.') {
          const fixed_decimal_status status =
              parse_fixed_decimal(out, start, p, 1, true, negative);
          if (status != fixed_decimal_status::fallback) {
            return status == fixed_decimal_status::done;
          }
        }
        return parse_decimal(out, start, p, 1, true, negative);
      }
      pos_ = static_cast<std::size_t>(p - data_);
      out = builder_.make_int64(0);
      return true;
    }
    if (*p < '1' || *p > '9') {
      return false;
    }
    std::uint64_t magnitude = 0;
    std::size_t digits = 0;
    {
      constexpr std::uint64_t high_nibbles = 0xF0F0F0F0F0F0F0F0ULL;
      constexpr std::uint64_t ascii_high_nibbles = 0x3030303030303030ULL;
      while (static_cast<std::size_t>(end - p) >= 8U && digits <= 11U &&
             is_digit(p[7])) {
        // Little-endian lane order places p[0] in the least significant byte.
        // The packing below combines adjacent byte lanes into the 8-digit
        // numeric magnitude.
        std::uint64_t chunk = reflect::simd::detail::load_u64_le(p);
        if ((chunk & high_nibbles) != ascii_high_nibbles ||
            ((chunk + 0x0606060606060606ULL) & high_nibbles) !=
                ascii_high_nibbles) {
          break;
        }
        chunk -= ascii_high_nibbles;
        chunk = (chunk * 10U + (chunk >> 8U)) & 0x00FF00FF00FF00FFULL;
        chunk = (chunk * 100U + (chunk >> 16U)) & 0x0000FFFF0000FFFFULL;
        chunk = (chunk * 10000U + (chunk >> 32U)) & 0x00000000FFFFFFFFULL;
        magnitude = magnitude * 100000000ULL + chunk;
        digits += 8U;
        p += 8U;
      }
    }
    while (p < end && is_digit(*p)) {
      if (digits >= 19U) {
        return false;
      }
      magnitude = magnitude * 10U +
                  static_cast<std::uint64_t>(*p - '0');
      ++digits;
      ++p;
    }
    if (p < end && (*p == '.' || *p == 'e' || *p == 'E')) {
      if (*p == '.') {
        const fixed_decimal_status status =
            parse_fixed_decimal(out, start, p, digits, false, negative);
        if (status != fixed_decimal_status::fallback) {
          return status == fixed_decimal_status::done;
        }
      }
      return parse_decimal(out, start, p, digits, false, negative);
    }
    constexpr std::uint64_t positive_limit = static_cast<std::uint64_t>(
        std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    if (negative) {
      if (magnitude > negative_limit) {
        return false;
      }
      pos_ = static_cast<std::size_t>(p - data_);
      out = builder_.make_int64(
          magnitude == negative_limit
              ? std::numeric_limits<std::int64_t>::min()
              : -static_cast<std::int64_t>(magnitude));
      return true;
    }
    if (magnitude > positive_limit) {
      return false;
    }
    pos_ = static_cast<std::size_t>(p - data_);
    out = builder_.make_int64(static_cast<std::int64_t>(magnitude));
    return true;
  }

  bool parse_array(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth || depth >= fast_depth_limit) {
      return false;
    }
    ++pos_;
    char first = 0;
    if (!skip_ws_peek(first)) {
      return false;
    }
    if (first == ']') {
      ++pos_;
      out = builder_.make_array_from(nullptr, 0);
      return true;
    }
    const std::size_t start_mark = builder_.element_mark();
    const std::size_t scratch_base = element_scratch_.size();
    bool fallback = false;
    std::size_t direct_count = 0;
    while (true) {
      std::uint32_t element = 0;
      if (!parse_value(element, depth + 1)) {
        return false;
      }
      if (!fallback &&
          builder_.element_mark() == start_mark + direct_count) {
        builder_.push_element(element);
        ++direct_count;
      } else {
        if (!fallback) {
          fallback = true;
          for (std::size_t rel = 0; rel < direct_count; ++rel) {
            element_scratch_.push_back(
                builder_.element_at(start_mark + rel));
          }
        }
        element_scratch_.push_back(element);
      }
      char separator = 0;
      if (!skip_ws_peek(separator)) {
        return false;
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        break;
      }
      return false;
    }
    if (!fallback) {
      out = builder_.make_array_since(start_mark);
    } else {
      const std::size_t count = element_scratch_.size() - scratch_base;
      out = builder_.make_array_from(
          element_scratch_.data() + scratch_base, count);
      element_scratch_.resize(scratch_base);
    }
    return true;
  }

  bool parse_object(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth || depth >= fast_depth_limit) {
      return false;
    }
    ++pos_;
    char first = 0;
    if (!skip_ws_peek(first)) {
      return false;
    }
    if (first == '}') {
      ++pos_;
      out = builder_.make_object_from(nullptr, 0);
      return true;
    }
    // local keeps members in stack staging until the object ends. direct
    // appends wide-object members to the builder directly and rolls them
    // back to pending before parsing a container value. pending stages the
    // remaining members in the workspace buffer and emits them once at end.
    enum class member_stage { local, direct, pending };
    const std::size_t pending_mark = pending_.size();
    REFLECT_PARSER_INDETERMINATE alignas(pending_member) unsigned char
        local_storage[sizeof(pending_member) * local_member_capacity];
    pending_member* const local_members =
        reinterpret_cast<pending_member*>(local_storage);
    std::size_t local_count = 0;
    std::size_t direct_start = 0;
    member_stage stage = member_stage::local;
    std::uint64_t seen_key_lengths = 0;
    while (true) {
      if (stage == member_stage::local &&
          local_count == local_member_capacity) {
        direct_start = builder_.member_count();
        for (std::size_t i = 0; i < local_count; ++i) {
          builder_.push_member_range(local_members[i].key_offset,
                                     local_members[i].key_length,
                                     local_members[i].value_index);
        }
        local_count = 0;
        stage = member_stage::direct;
      }
      char next = 0;
      if (!skip_ws_peek(next) || next != '"') {
        return false;
      }
      const std::size_t key_quote = pos_;
      std::size_t key_stop = 0;
      bool key_escaped = false;
      if (!scan_string_end(key_quote, key_stop, key_escaped)) {
        return false;
      }
      std::uint32_t key_offset = 0;
      std::uint32_t key_length = 0;
      if (!key_escaped) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
        if (options_.validate_utf8) {
          sanitize_decoded_string(std::string_view{
              data_ + key_quote + 1U, key_stop - key_quote - 1U});
        }
#endif
        ensure_source_bound();
        key_offset =
            static_cast<std::uint32_t>(source_base_ + key_quote + 1U);
        key_length =
            static_cast<std::uint32_t>(key_stop - key_quote - 1U);
        pos_ = key_stop + 1U;
      } else {
        if (!decode_string(key_quote, key_stop, key_arena_)) {
          return false;
        }
        key_offset = builder_.append_text(std::string_view{key_arena_});
        key_length = static_cast<std::uint32_t>(key_arena_.size());
      }
      std::size_t duplicate_index = 0;
      bool duplicate_found = false;
      bool duplicate_in_pending = false;
      bool check_duplicate = true;
      if (key_length < 64U) {
        const std::uint64_t length_bit = std::uint64_t{1} << key_length;
        check_duplicate = (seen_key_lengths & length_bit) != 0U;
        seen_key_lengths |= length_bit;
      }
      if (check_duplicate) {
        if (stage == member_stage::local) {
          for (std::size_t i = 0; i < local_count; ++i) {
            const pending_member& entry = local_members[i];
            if (entry.key_length != key_length) {
              continue;
            }
            if (key_length == 0 ||
                builder_.text_range_equals(entry.key_offset, entry.key_length,
                                           key_offset, key_length)) {
              duplicate_index = i;
              duplicate_found = true;
              break;
            }
          }
        } else if (stage == member_stage::direct) {
          const std::size_t current_end = builder_.member_count();
          const std::size_t found = builder_.find_member_duplicate(
              direct_start, current_end, key_offset, key_length);
          if (found < current_end) {
            duplicate_index = found;
            duplicate_found = true;
          }
        } else {
          for (std::size_t i = pending_mark; i < pending_.size(); ++i) {
            const pending_member& entry = pending_[i];
            if (entry.key_length != key_length) {
              continue;
            }
            if (key_length == 0 ||
                builder_.text_range_equals(entry.key_offset,
                                           entry.key_length, key_offset,
                                           key_length)) {
              duplicate_index = i;
              duplicate_found = true;
              duplicate_in_pending = true;
              break;
            }
          }
        }
      }
      char colon = 0;
      if (!skip_ws_peek(colon) || colon != ':') {
        return false;
      }
      ++pos_;
      if (stage == member_stage::direct) {
        char value_token = 0;
        if (skip_ws_peek(value_token) &&
            (value_token == '{' || value_token == '[')) {
          const std::size_t current_end = builder_.member_count();
          pending_.reserve(pending_.size() +
                           (current_end - direct_start));
          for (std::size_t index = direct_start; index < current_end;
               ++index) {
            pending_.push_back(pending_member{
                builder_.member_key_offset(index),
                builder_.member_key_length(index),
                builder_.member_value_index(index)});
          }
          builder_.truncate_members(direct_start);
          stage = member_stage::pending;
          if (duplicate_found && !duplicate_in_pending) {
            duplicate_index =
                pending_mark + (duplicate_index - direct_start);
            duplicate_in_pending = true;
          }
        }
      }
      std::uint32_t member_value = 0;
      if (!parse_value(member_value, depth + 1)) {
        return false;
      }
      if (duplicate_found) {
        if (options_.duplicates ==
            engine::format::duplicate_keys::last_wins) {
          if (duplicate_in_pending) {
            pending_[duplicate_index].value_index = member_value;
          } else if (stage == member_stage::local) {
            local_members[duplicate_index].value_index = member_value;
          } else {
            builder_.set_member_value_index(duplicate_index, member_value);
          }
        }
      } else if (stage == member_stage::local) {
        store_local_member(local_members, local_count, key_offset, key_length,
                           member_value);
        ++local_count;
      } else if (stage == member_stage::direct) {
        builder_.push_member_range(key_offset, key_length, member_value);
      } else {
        pending_.push_back(
            pending_member{key_offset, key_length, member_value});
      }
      char separator = 0;
      if (!skip_ws_peek(separator)) {
        return false;
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == '}') {
        ++pos_;
        break;
      }
      return false;
    }
    if (stage == member_stage::local) {
      out = builder_.make_object_from_ranges(local_members, local_count);
    } else if (stage == member_stage::direct) {
      out = builder_.make_object_since(direct_start);
    } else {
      const std::size_t count = pending_.size() - pending_mark;
      out = builder_.make_object_from_ranges(
          pending_.data() + pending_mark, count);
      pending_.resize(pending_mark);
    }
    return true;
  }

  REFLECT_ALWAYS_INLINE bool parse_value(std::uint32_t& out,
                                                 std::size_t depth) {
    char current = 0;
    if (!skip_ws_peek(current)) {
      return false;
    }
    switch (current) {
      case 'n': {
        if (pos_ + 4U > size_ ||
            std::memcmp(data_ + pos_, "null", 4) != 0) {
          return false;
        }
        pos_ += 4U;
        out = builder_.make_null();
        return true;
      }
      case 't': {
        if (pos_ + 4U > size_ ||
            std::memcmp(data_ + pos_, "true", 4) != 0) {
          return false;
        }
        pos_ += 4U;
        out = builder_.make_bool(true);
        return true;
      }
      case 'f': {
        if (pos_ + 5U > size_ ||
            std::memcmp(data_ + pos_, "false", 5) != 0) {
          return false;
        }
        pos_ += 5U;
        out = builder_.make_bool(false);
        return true;
      }
      case '"': {
        const std::size_t quote_pos = pos_;
        std::size_t stop = 0;
        bool escaped = false;
        if (!scan_string_end(quote_pos, stop, escaped)) {
          return false;
        }
        if (!escaped) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
          if (options_.validate_utf8) {
            sanitize_decoded_string(std::string_view{
                data_ + quote_pos + 1U, stop - quote_pos - 1U});
          }
#endif
          ensure_source_bound();
          out = builder_.make_string_range(
              static_cast<std::uint32_t>(source_base_ + quote_pos + 1U),
              static_cast<std::uint32_t>(stop - quote_pos - 1U));
          pos_ = stop + 1U;
          return true;
        }
        if (!decode_string(quote_pos, stop, scratch_)) {
          return false;
        }
        out = builder_.make_string(scratch_);
        return true;
      }
      case '[':
        return parse_array(out, depth);
      case '{':
        return parse_object(out, depth);
      default:
        if (current == '-' || is_digit(current)) {
          return parse_number(out);
        }
        return false;
    }
  }

  std::string_view input_;
  engine::builder builder_;
  engine::format::parse_options options_{};
  const char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t pos_ = 0;
  std::uint32_t root_ = 0;
  std::uint32_t source_base_ = 0;
  bool borrowed_source_ = false;
  bool padded_input_ = false;
  std::string& scratch_;
  std::string& key_arena_;
  std::vector<pending_member>& pending_;
  std::vector<std::uint32_t>& element_scratch_;
  std::size_t text_reserve_ = 0;
  bool source_bound_ = false;
};

struct fast_failure_diagnostic {
  std::size_t offset = 0;
  const char* message = nullptr;
  engine::error_code code = engine::error_code::syntax;
};

// Cold failure-only diagnostic pass. It runs only after fast_parser rejects an
// input, parses the same grammar without building a document, and reports the
// canonical parser diagnostic for structural, literal, trailing-data, and
// depth failures. Any string/number form whose lexer error text depends on the
// full validator returns false so parser::run() reports the exact diagnostic.
class fast_failure_parser {
 public:
  fast_failure_parser(std::string_view input,
                      const engine::format::parse_options& options,
                      fast_failure_diagnostic& diagnostic) noexcept
      : data_{input.data()},
        size_{input.size()},
        max_depth_{engine::format::effective_max_depth(options)},
        allow_trailing_{options.allow_trailing},
        diagnostic_{diagnostic} {}

  bool run() noexcept {
    const std::string_view input =
        size_ == 0 ? std::string_view{} : std::string_view{data_, size_};
    const leading_container_scan leading =
        scan_leading_containers(input, max_depth_);
    if (leading.depth_exceeded) {
      return fail(leading.depth_offset, "maximum nesting depth exceeded");
    }
    skip_ws();
    if (pos_ >= size_) {
      return false;
    }
    if (!parse_value(0)) {
      return has_diagnostic_;
    }
    skip_ws();
    if (pos_ != size_ && !allow_trailing_) {
      return fail(pos_, "unexpected trailing data");
    }
    return false;
  }

 private:
  static bool is_ws(char byte) noexcept {
    return byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
  }

  void skip_ws() noexcept {
    while (pos_ < size_ && is_ws(data_[pos_])) {
      ++pos_;
    }
  }

  bool skip_ws_peek(char& current) noexcept {
    skip_ws();
    if (pos_ >= size_) {
      return false;
    }
    current = data_[pos_];
    return true;
  }

  bool unknown() noexcept { return false; }

  bool fail(std::size_t offset, const char* message) noexcept {
    diagnostic_.offset = offset;
    diagnostic_.message = message;
    diagnostic_.code = code_for_message(message);
    has_diagnostic_ = true;
    return false;
  }

  bool expect_literal(std::string_view literal) noexcept {
    const std::size_t start = pos_;
    if (start + literal.size() <= size_ &&
        std::memcmp(data_ + start, literal.data(), literal.size()) == 0) {
      pos_ = start + literal.size();
      return true;
    }
    std::size_t offset = start;
    while (offset < size_ && offset - start < literal.size() &&
           data_[offset] == literal[offset - start]) {
      ++offset;
    }
    return fail(offset, "invalid literal");
  }

  bool skip_plain_string() noexcept {
    std::size_t index = pos_ + 1U;
    while (index < size_) {
      const unsigned char byte =
          static_cast<unsigned char>(data_[index]);
      if (byte == 0x22U) {
        pos_ = index + 1U;
        return true;
      }
      if (byte < 0x20U || byte == 0x5CU || byte >= 0x80U) {
        return unknown();
      }
      ++index;
    }
    return unknown();
  }

  bool skip_number() noexcept {
    const std::size_t start = pos_;
    std::size_t index = pos_;
    bool negative = false;
    if (index < size_ && data_[index] == '-') {
      negative = true;
      ++index;
    }
    if (index >= size_) {
      return unknown();
    }
    const std::size_t digits_start = index;
    if (data_[index] == '0') {
      ++index;
      if (index < size_ && is_digit(data_[index])) {
        return unknown();
      }
    } else if (data_[index] >= '1' && data_[index] <= '9') {
      while (index < size_ && is_digit(data_[index])) {
        ++index;
      }
    } else {
      return unknown();
    }
    if (index < size_ &&
        (data_[index] == '.' || data_[index] == 'e' || data_[index] == 'E')) {
      return unknown();
    }
    const std::size_t digits = index - digits_start;
    if (digits > 19U) {
      return unknown();
    }
    std::uint64_t magnitude = 0;
    for (std::size_t cursor = digits_start; cursor < index; ++cursor) {
      magnitude = magnitude * 10U +
                  static_cast<std::uint64_t>(data_[cursor] - '0');
    }
    constexpr std::uint64_t positive_limit =
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max());
    constexpr std::uint64_t negative_limit = positive_limit + 1ULL;
    if (negative) {
      if (magnitude > negative_limit) {
        return unknown();
      }
    } else if (magnitude > positive_limit) {
      return unknown();
    }
    static_cast<void>(start);
    pos_ = index;
    return true;
  }

  bool parse_array(std::size_t depth) noexcept {
    if (depth >= max_depth_ || depth >= 1024U) {
      return fail(pos_, "maximum nesting depth exceeded");
    }
    if (depth >= fast_parser::fast_depth_limit) {
      return unknown();
    }
    ++pos_;
    char first = 0;
    if (!skip_ws_peek(first)) {
      return fail(pos_, "unterminated array");
    }
    if (first == ']') {
      ++pos_;
      return true;
    }
    while (true) {
      if (!parse_value(depth + 1U)) {
        return false;
      }
      char separator = 0;
      if (!skip_ws_peek(separator)) {
        return fail(pos_, "expected ',' or ']'");
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        return true;
      }
      return fail(pos_, "expected ',' or ']'");
    }
  }

  bool parse_object(std::size_t depth) noexcept {
    if (depth >= max_depth_ || depth >= 1024U) {
      return fail(pos_, "maximum nesting depth exceeded");
    }
    if (depth >= fast_parser::fast_depth_limit) {
      return unknown();
    }
    ++pos_;
    char first = 0;
    if (!skip_ws_peek(first)) {
      return fail(pos_, "unterminated object");
    }
    if (first == '}') {
      ++pos_;
      return true;
    }
    while (true) {
      char next = 0;
      if (!skip_ws_peek(next)) {
        return fail(pos_, "unterminated object");
      }
      if (next != '"') {
        return fail(pos_, "expected string key");
      }
      if (!skip_plain_string()) {
        return false;
      }
      char colon = 0;
      if (!skip_ws_peek(colon) || colon != ':') {
        return fail(pos_, "expected ':' after object key");
      }
      ++pos_;
      if (!parse_value(depth + 1U)) {
        return false;
      }
      char separator = 0;
      if (!skip_ws_peek(separator)) {
        return fail(pos_, "expected ',' or '}'");
      }
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == '}') {
        ++pos_;
        return true;
      }
      return fail(pos_, "expected ',' or '}'");
    }
  }

  bool parse_value(std::size_t depth) noexcept {
    char current = 0;
    if (!skip_ws_peek(current)) {
      return fail(pos_, "unexpected end of input");
    }
    switch (current) {
      case 'n':
        return expect_literal("null");
      case 't':
        return expect_literal("true");
      case 'f':
        return expect_literal("false");
      case '"':
        return skip_plain_string();
      case '[':
        return parse_array(depth);
      case '{':
        return parse_object(depth);
      default:
        if (current == '-' || is_digit(current)) {
          return skip_number();
        }
        return fail(pos_, "expected value");
    }
  }

  const char* data_ = nullptr;
  std::size_t size_ = 0;
  std::size_t pos_ = 0;
  std::size_t max_depth_ = 0;
  bool allow_trailing_ = false;
  fast_failure_diagnostic& diagnostic_;
  bool has_diagnostic_ = false;
};

REFLECT_NOINLINE inline bool diagnose_fast_failure(
    std::string_view input,
    const engine::format::parse_options& options,
    fast_failure_diagnostic& diagnostic) noexcept {
  fast_failure_parser state{input, options, diagnostic};
  return state.run();
}

inline engine::result<engine::document> parse_document(
    std::string_view input,
    const engine::format::parse_options& options, workspace& ws,
    bool borrow_source, bool padded_input, engine::document* reuse) {
  if (input.size() <= std::numeric_limits<std::uint32_t>::max() &&
      is_whitespace_only(input)) {
    engine::error error;
    error.offset = input.size();
    error.message = "unexpected end of input";
    error.code = engine::error_code::unexpected_eof;
    engine::locate_error(input, error);
    return std::unexpected<engine::error>{std::move(error)};
  }
  ws.reset();
  if (options.duplicates != engine::format::duplicate_keys::reject) {
    REFLECT_PARSER_INDETERMINATE fast_parser state{
        input, options, ws, borrow_source, padded_input, reuse};
    if (state.run()) {
      return state.finish();
    }
    ws.reset();
    if (reuse != nullptr) {
      *reuse = state.release_document();
    }
    fast_failure_diagnostic diagnostic;
    if (diagnose_fast_failure(input, options, diagnostic)) {
      engine::error error;
      error.offset = diagnostic.offset;
      error.message = diagnostic.message;
      error.code = diagnostic.code;
      engine::locate_error(input, error);
      return std::unexpected<engine::error>{std::move(error)};
    }
  }
  REFLECT_PARSER_INDETERMINATE parser state{
      input, options, ws, borrow_source, padded_input, reuse};
  return state.run();
}

inline engine::result<void> parse_into_document(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws,
    bool borrow_source, bool padded_input) {
  engine::document storage = std::move(out);
  try {
    engine::result<engine::document> parsed =
        parse_document(input, options, ws, borrow_source, padded_input,
                       &storage);
    if (!parsed) {
      // `out` was moved from before parsing and is already a valid empty
      // document; it retains its previous control block so stale handles are
      // safely invalidated until `out` is destroyed or reused.
      return std::unexpected<engine::error>{std::move(parsed.error())};
    }
    out = std::move(*parsed);
    return {};
  } catch (...) {
    // Keep the documented failure contract even when setup or parsing throws
    // (for example std::bad_alloc from adopting a zero-capacity slot). `out`
    // is already reset to a valid empty moved-from document.
    throw;
  }
}
}  // namespace reflect::json::parser::detail

export namespace reflect::json::parser {

engine::result<engine::document> parse(
    std::string_view input, const engine::format::parse_options& options,
    workspace& ws) {
  return detail::parse_document(input, options, ws, false, false, nullptr);
}

engine::result<engine::document> parse(
    std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_document(input, options, ws, false, false, nullptr);
}

engine::result<engine::document> parse(std::string_view input) {
  return parse(input, engine::format::parse_options{});
}

// Parses with unescaped string, key, and raw number ranges referencing the
// caller's buffer instead of copying the input into the document text arena.
// The input must stay alive and unmodified until the returned document is
// destroyed. Sources of 2 GiB or more fall back to owned copying with identical
// results.
engine::result<engine::document> parse_borrowed(
    std::string_view input, const engine::format::parse_options& options,
    workspace& ws) {
  return detail::parse_document(input, options, ws, true, false, nullptr);
}

engine::result<engine::document> parse_borrowed(
    std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_document(input, options, ws, true, false, nullptr);
}

engine::result<engine::document> parse_borrowed(std::string_view input) {
  return parse_borrowed(input, engine::format::parse_options{});
}

// Parses into `out`, reusing its node, element, member, and text capacity.
// `out` is moved from before parsing; on success it holds the new document,
// and on failure it is reset to an empty document.
engine::result<void> parse_into(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws) {
  return detail::parse_into_document(out, input, options, ws, false, false);
}

engine::result<void> parse_into(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_into_document(out, input, options, ws, false, false);
}

engine::result<void> parse_into(engine::document& out,
                                std::string_view input) {
  return parse_into(out, input, engine::format::parse_options{});
}

engine::result<void> parse_into_borrowed(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws) {
  return detail::parse_into_document(out, input, options, ws, true, false);
}

engine::result<void> parse_into_borrowed(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_into_document(out, input, options, ws, true, false);
}

engine::result<void> parse_into_borrowed(engine::document& out,
                                         std::string_view input) {
  return parse_into_borrowed(out, input, engine::format::parse_options{});
}

// Padded-input entry points. The caller guarantees that `input` has at least
// 64 readable bytes immediately after input.size(); padding contents are
// masked out and never affect validation, diagnostics, or results. Inputs
// without that guarantee must use the std::string_view overloads above, which
// never read past input.size().
engine::result<engine::document> parse_padded(
    std::string_view input, const engine::format::parse_options& options,
    workspace& ws) {
  return detail::parse_document(input, options, ws, false, true, nullptr);
}

engine::result<engine::document> parse_padded(
    std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_document(input, options, ws, false, true, nullptr);
}

engine::result<engine::document> parse_padded(std::string_view input) {
  return parse_padded(input, engine::format::parse_options{});
}

engine::result<engine::document> parse_borrowed_padded(
    std::string_view input, const engine::format::parse_options& options,
    workspace& ws) {
  return detail::parse_document(input, options, ws, true, true, nullptr);
}

engine::result<engine::document> parse_borrowed_padded(
    std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_document(input, options, ws, true, true, nullptr);
}

engine::result<engine::document> parse_borrowed_padded(
    std::string_view input) {
  return parse_borrowed_padded(input, engine::format::parse_options{});
}

engine::result<void> parse_into_padded(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws) {
  return detail::parse_into_document(out, input, options, ws, false, true);
}

engine::result<void> parse_into_padded(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_into_document(out, input, options, ws, false, true);
}

engine::result<void> parse_into_padded(engine::document& out,
                                       std::string_view input) {
  return parse_into_padded(out, input, engine::format::parse_options{});
}

engine::result<void> parse_into_borrowed_padded(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options, workspace& ws) {
  return detail::parse_into_document(out, input, options, ws, true, true);
}

engine::result<void> parse_into_borrowed_padded(
    engine::document& out, std::string_view input,
    const engine::format::parse_options& options) {
  workspace ws;
  return detail::parse_into_document(out, input, options, ws, true, true);
}

engine::result<void> parse_into_borrowed_padded(engine::document& out,
                                                std::string_view input) {
  return parse_into_borrowed_padded(out, input,
                                    engine::format::parse_options{});
}

}  // namespace reflect::json::parser
