module;

#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <utility>
#include <vector>

export module reflect.json.parser;

import reflect.engine;
import reflect.engine.format;
import reflect.json.lexer;
import reflect.simd;

namespace reflect::json::parser::detail {

inline bool is_digit(char value) noexcept {
  return value >= '0' && value <= '9';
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

inline bool is_plain_string_byte(unsigned char byte) noexcept {
  return byte >= 0x20U && byte < 0x80U && byte != 0x22U && byte != 0x5CU;
}

using pending_member = engine::builder::range_entry;

inline constexpr double pow10_table[23] = {
    1e0,  1e1,  1e2,  1e3,  1e4,  1e5,  1e6,  1e7,  1e8,  1e9,  1e10, 1e11,
    1e12, 1e13, 1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22};

inline constexpr long double pow10_extended[28] = {
    1e0L,  1e1L,  1e2L,  1e3L,  1e4L,  1e5L,  1e6L,
    1e7L,  1e8L,  1e9L,  1e10L, 1e11L, 1e12L, 1e13L,
    1e14L, 1e15L, 1e16L, 1e17L, 1e18L, 1e19L, 1e20L,
    1e21L, 1e22L, 1e23L, 1e24L, 1e25L, 1e26L, 1e27L};

enum class number_result : std::uint8_t {
  ok,
  syntax_fallback,
  value_fallback,
};

[[gnu::noinline]] inline bool parse_number_extended_fast(
    bool negative, std::uint64_t mantissa, std::int64_t total_exp,
    double& out) noexcept {
  long double extended = static_cast<long double>(mantissa);
  if (total_exp > 0) {
    extended *= pow10_extended[total_exp];
  } else if (total_exp < 0) {
    extended /= pow10_extended[-total_exp];
  }
  if (negative) {
    extended = -extended;
  }
  const double narrowed = static_cast<double>(extended);
  if (!std::isfinite(narrowed)) {
    return false;
  }
  const long double restored = static_cast<long double>(narrowed);
  if (extended != restored) {
    using bits_type = std::uint64_t;
    const bits_type bits = std::bit_cast<bits_type>(narrowed);
    const bool negative_value = (bits >> 63U) != 0U;
    const bool toward_positive = extended > restored;
    bits_type neighbor_bits = bits;
    if (toward_positive != negative_value) {
      ++neighbor_bits;
    } else {
      --neighbor_bits;
    }
    const double neighbor = std::bit_cast<double>(neighbor_bits);
    const long double midpoint =
        (restored + static_cast<long double>(neighbor)) * 0.5L;
    if (extended == midpoint) {
      return false;
    }
  }
  out = narrowed;
  return true;
}

class parser {
 public:
  parser(std::string_view input,
         const engine::format::parse_options& options) noexcept
      : input_{input}, cursor_{input}, options_{options} {
    cursor_.validate_utf8 = options.validate_utf8;
    options_.max_depth = engine::format::effective_max_depth(options);
  }

  engine::result<engine::document> run() {
    if (input_.size() > std::numeric_limits<std::uint32_t>::max()) {
      error_.offset = 0;
      error_.message = "input too large";
      error_.code = engine::error_code::custom;
      return error_result();
    }
    const std::size_t input_size = input_.size();
    const std::size_t text_reserve =
        input_size + input_size / 2 + 64;
    builder_.reserve(input_size / 6 + 16, text_reserve, input_size / 8 + 16,
                     input_size / 12 + 16);
    key_arena_.reserve(64);
    source_base_ = builder_.bind_source(input_);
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

  [[gnu::noinline]] void skip_whitespace_slow() noexcept {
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

  std::size_t find_plain_end(std::size_t start) const noexcept {
    const std::size_t limit = size();
    const char* const bytes = data();
    std::size_t index = start;
    const std::size_t scalar_limit =
        limit - start < 32U ? limit : start + 32U;
    while (index < scalar_limit &&
           is_plain_string_byte(
               static_cast<unsigned char>(bytes[index]))) {
      ++index;
    }
    if (index < scalar_limit || index >= limit) {
      return index;
    }
    return reflect::simd::scan_plain_run(input_, index);
  }

  bool expect_literal(std::string_view literal) {
    const std::size_t start = pos_;
    if (start + literal.size() <= size() &&
        std::memcmp(data() + start, literal.data(), literal.size()) == 0) {
      pos_ = start + literal.size();
      return true;
    }
    std::size_t offset = start;
    while (offset < size() && offset - start < literal.size() &&
           data()[offset] == literal[offset - start]) {
      ++offset;
    }
    return fail(offset, "invalid literal");
  }

  [[gnu::noinline]] bool parse_number_slow(std::uint32_t& out) {
    sync_cursor();
    std::string_view raw;
    if (!cursor_.scan_number(raw, error_)) {
      return false;
    }
    load_cursor();
    const std::size_t offset = pos_ - raw.size();
    const char* const first = raw.data();
    const char* const last = first + raw.size();
    double parsed = 0.0;
    const auto [ptr, ec] =
        std::from_chars(first, last, parsed, std::chars_format::general);
    if (ec != std::errc{} || ptr != last || !std::isfinite(parsed)) {
      return fail(offset, "number out of range");
    }
    out = builder_.make_double(parsed);
    return true;
  }

  [[gnu::noinline]] bool parse_number_from_chars(std::uint32_t& out,
                                                 std::size_t start,
                                                 std::size_t end) {
    const char* const first = data() + start;
    const char* const last = data() + end;
    double parsed = 0.0;
    const auto [ptr, ec] =
        std::from_chars(first, last, parsed, std::chars_format::general);
    if (ec != std::errc{} || ptr != last || !std::isfinite(parsed)) {
      return fail(start, "number out of range");
    }
    pos_ = end;
    out = builder_.make_double(parsed);
    return true;
  }

  // Exact fast path for common decimal tokens. Both operands of the final
  // multiply or divide are exactly representable doubles (mantissa <= 2^53
  // and 10^k exact for k <= 22), so IEEE rounding matches from_chars.
  // Wider exponents use exact extended precision with a midpoint check.
  [[gnu::noinline]] number_result parse_number_decimal_fast(
      std::uint32_t& out, bool negative, std::uint64_t mantissa,
      unsigned significant, const char* p, const char*& end_ptr) {
    const char* const bytes = data();
    const char* const end = bytes + size();
    std::int64_t total_exp = 0;
    bool has_fraction = false;
    bool has_exponent = false;
    bool value_ok = significant <= 18U;
    if (p < end && *p == '.') {
      has_fraction = true;
      ++p;
      const char* const fraction_begin = p;
      while (p < end && is_digit(*p)) {
        const unsigned digit = static_cast<unsigned>(*p - '0');
        ++p;
        --total_exp;
        if (significant == 0 && digit == 0) {
          continue;
        }
        if (significant < 18U) {
          mantissa = mantissa * 10U + digit;
          ++significant;
        } else {
          value_ok = false;
          significant = 19U;
        }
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
        }
        ++p;
      }
      if (p == exp_begin) {
        return number_result::syntax_fallback;
      }
      if (exp_value > 1000) {
        value_ok = false;
      }
      total_exp += exp_negative ? -exp_value : exp_value;
    }
    if (!has_fraction && !has_exponent) {
      return number_result::value_fallback;
    }
    end_ptr = p;
    if (!value_ok) {
      return number_result::value_fallback;
    }
    if (mantissa == 0) {
      if (total_exp < -27 || total_exp > 27) {
        return number_result::value_fallback;
      }
      const double result = negative ? -0.0 : 0.0;
      pos_ = static_cast<std::size_t>(p - bytes);
      out = builder_.make_double(result);
      return number_result::ok;
    }
    while (mantissa % 10U == 0U) {
      mantissa /= 10U;
      ++total_exp;
    }
    if (total_exp >= -22 && total_exp <= 22 &&
        mantissa <= (1ULL << 53)) {
      double result = static_cast<double>(mantissa);
      if (total_exp > 0) {
        result *= pow10_table[total_exp];
      } else if (total_exp < 0) {
        result /= pow10_table[-total_exp];
      }
      if (negative) {
        result = -result;
      }
      pos_ = static_cast<std::size_t>(p - bytes);
      out = builder_.make_double(result);
      return number_result::ok;
    }
    if (total_exp >= -27 && total_exp <= 27) {
      double result = 0.0;
      if (!parse_number_extended_fast(negative, mantissa, total_exp,
                                      result)) {
        return number_result::value_fallback;
      }
      pos_ = static_cast<std::size_t>(p - bytes);
      out = builder_.make_double(result);
      return number_result::ok;
    }
    return number_result::value_fallback;
  }

  [[gnu::noinline]] bool parse_number(std::uint32_t& out) {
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
        const number_result result = parse_number_decimal_fast(
            out, negative, 0, 0, cursor, token_end);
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
      const bool fits = digits <= 18U;
      const char* token_end = nullptr;
      const number_result result = parse_number_decimal_fast(
          out, negative, fits ? magnitude : 0,
          fits ? static_cast<unsigned>(digits) : 19U, scan, token_end);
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

  [[gnu::noinline]] bool parse_string_value(std::uint32_t& out) {
    const std::size_t start = pos_ + 1;
    const std::size_t stop = find_plain_end(start);
    if (stop < size() && at(stop) == '"') {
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
    load_cursor();
    out = builder_.make_string(scratch_);
    return true;
  }

  [[gnu::noinline]] bool parse_array(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth) {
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

      skip_whitespace();
      if (pos_ >= size()) {
        element_scratch_.resize(scratch_base);
        return fail(pos_, "expected ',' or ']'");
      }
      const char separator = at(pos_);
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

  [[gnu::noinline]] bool parse_object(std::uint32_t& out, std::size_t depth) {
    if (depth >= options_.max_depth) {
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

    const std::size_t member_start = builder_.member_mark();
    const std::size_t pending_mark = pending_.size();
    const char* const input_data = data();
    const bool reject =
        options_.duplicates == engine::format::duplicate_keys::reject;
    std::unordered_set<std::string> seen_keys;
    if (reject) {
      seen_keys.reserve(8);
    }
    bool fallback = false;
    std::size_t direct_count = 0;

    while (true) {
      skip_whitespace();
      if (pos_ >= size()) {
        pending_.resize(pending_mark);
        return fail(pos_, "unterminated object");
      }
      if (at(pos_) != '"') {
        pending_.resize(pending_mark);
        return fail(pos_, "expected string key");
      }
      const std::size_t key_quote = pos_;

      bool key_from_input = false;
      std::size_t key_offset = 0;
      std::size_t key_length = 0;
      const char* key_ptr = nullptr;
      const std::size_t key_start = pos_ + 1;
      const std::size_t key_stop = find_plain_end(key_start);
      if (key_stop < size() && at(key_stop) == '"') {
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
        load_cursor();
        key_length = key_arena_.size();
        key_ptr = key_arena_.data();
      }

      std::size_t duplicate_index = 0;
      bool duplicate_found = false;
      bool duplicate_in_pending = false;
      if (reject) {
        if (!seen_keys.insert(std::string{key_ptr, key_length}).second) {
          pending_.resize(pending_mark);
          return fail(key_quote, engine::error_code::duplicate_key,
                      "duplicate object key");
        }
      } else if (!fallback) {
        const std::size_t current_end = builder_.member_count();
        for (std::size_t i = member_start; i < current_end; ++i) {
          const std::string_view existing = builder_.member_key(i);
          if (existing.size() != key_length) {
            continue;
          }
          if (key_length == 0 ||
              std::memcmp(existing.data(), key_ptr, key_length) == 0) {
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

      skip_whitespace();
      if (pos_ >= size() || at(pos_) != ':') {
        pending_.resize(pending_mark);
        return fail(pos_, "expected ':' after object key");
      }
      ++pos_;

      std::uint32_t key_text_offset = 0;
      if (key_from_input) {
        key_text_offset =
            static_cast<std::uint32_t>(source_base_ + key_offset);
      } else {
        key_text_offset = builder_.append_text(
            std::string_view{key_ptr, key_length});
        key_arena_.clear();
      }

      std::uint32_t member_value = 0;
      if (!parse_value(member_value, depth + 1)) {
        pending_.resize(pending_mark);
        return false;
      }

      if (!fallback &&
          builder_.member_count() != member_start + direct_count) {
        fallback = true;
        for (std::size_t rel = 0; rel < direct_count; ++rel) {
          const std::size_t index = member_start + rel;
          pending_.push_back(pending_member{
              builder_.member_key_offset(index),
              builder_.member_key_length(index),
              builder_.member_value_index(index)});
        }
        if (duplicate_found && !duplicate_in_pending) {
          duplicate_index = pending_mark + (duplicate_index - member_start);
          duplicate_in_pending = true;
        }
      }

      if (duplicate_found) {
        // Duplicate key conflict resolution follows parse_options.
        if (options_.duplicates ==
            engine::format::duplicate_keys::last_wins) {
          if (duplicate_in_pending) {
            pending_[duplicate_index].value_index = member_value;
          } else {
            builder_.set_member_value_index(duplicate_index, member_value);
          }
        }
        // first_wins keeps the existing value and ignores the duplicate.
      } else if (!fallback) {
        builder_.push_member_range(key_text_offset,
                                   static_cast<std::uint32_t>(key_length),
                                   member_value);
        ++direct_count;
      } else {
        pending_.push_back(pending_member{
            key_text_offset, static_cast<std::uint32_t>(key_length),
            member_value});
      }

      skip_whitespace();
      if (pos_ >= size()) {
        pending_.resize(pending_mark);
        return fail(pos_, "expected ',' or '}'");
      }
      const char separator = at(pos_);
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

    if (!fallback) {
      out = builder_.make_object_since(member_start);
    } else {
      const std::size_t count = pending_.size() - pending_mark;
      out = builder_.make_object_from_ranges(
          pending_.data() + pending_mark, count);
      pending_.resize(pending_mark);
    }
    return true;
  }

  bool parse_value(std::uint32_t& out, std::size_t depth) {
    skip_whitespace();
    if (pos_ >= size()) {
      return fail(pos_, "unexpected end of input");
    }
    const char current = at(pos_);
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
  std::string scratch_;
  std::string key_arena_;
  std::vector<pending_member> pending_;
  std::vector<std::uint32_t> element_scratch_;
};

}  // namespace reflect::json::parser::detail

export namespace reflect::json::parser {

engine::result<engine::document> parse(
    std::string_view input,
    const engine::format::parse_options& options) {
  detail::parser state{input, options};
  return state.run();
}

engine::result<engine::document> parse(std::string_view input) {
  return parse(input, engine::format::parse_options{});
}

}  // namespace reflect::json::parser
