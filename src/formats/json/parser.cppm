module;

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
#include <utility>
#include <vector>

export module reflect.json.parser;

import reflect.engine;
import reflect.json.lexer;
import reflect.simd;

namespace reflect::json::parser::detail {

inline constexpr std::size_t max_depth = 512;

inline bool is_digit(char value) noexcept {
  return value >= '0' && value <= '9';
}

inline bool is_plain_string_byte(unsigned char byte) noexcept {
  return byte >= 0x20U && byte < 0x80U && byte != 0x22U && byte != 0x5CU;
}

struct pending_member {
  std::size_t key_offset = 0;
  std::size_t key_length = 0;
  std::uint32_t value_index = 0;
  bool from_input = false;
};

class parser {
 public:
  explicit parser(std::string_view input) noexcept
      : input_{input}, cursor_{input} {}

  engine::result<engine::document> run() {
    builder_.reserve(input_.size() / 4 + 16, input_.size(),
                     input_.size() / 8 + 16, input_.size() / 8 + 16);
    element_scratch_.reserve(64);
    entries_scratch_.reserve(64);
    pending_.reserve(64);
    skip_whitespace();
    std::uint32_t root = 0;
    if (!parse_value(root, 0)) {
      return std::unexpected(std::move(error_));
    }
    skip_whitespace();
    if (pos_ != input_.size()) {
      static_cast<void>(fail(pos_, "unexpected trailing data"));
      return std::unexpected(std::move(error_));
    }
    return builder_.finish(root);
  }

 private:
  const char* data() const noexcept { return input_.data(); }
  std::size_t size() const noexcept { return input_.size(); }
  char at(std::size_t index) const noexcept { return input_[index]; }

  void sync_cursor() noexcept { cursor_.pos = pos_; }
  void load_cursor() noexcept { pos_ = cursor_.pos; }

  bool fail(std::size_t offset, const char* message) {
    error_.offset = offset;
    error_.message = message;
    return false;
  }

  void skip_whitespace() noexcept {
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
      if (cursor < end && (is_digit(*cursor) || *cursor == '.' ||
                           *cursor == 'e' || *cursor == 'E')) {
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
    return parse_number_slow(out);
  }

  [[gnu::noinline]] bool parse_string_value(std::uint32_t& out) {
    const std::size_t start = pos_ + 1;
    const std::size_t stop = find_plain_end(start);
    if (stop < size() && at(stop) == '"') {
      out = builder_.make_string(
          std::string_view{data() + start, stop - start});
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
    if (depth >= max_depth) {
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

    const std::size_t mark = element_scratch_.size();
    while (true) {
      std::uint32_t element = 0;
      if (!parse_value(element, depth + 1)) {
        element_scratch_.resize(mark);
        return false;
      }
      element_scratch_.push_back(element);

      skip_whitespace();
      if (pos_ >= size()) {
        element_scratch_.resize(mark);
        return fail(pos_, "expected ',' or ']'");
      }
      const char separator = at(pos_);
      if (separator == ',') {
        ++pos_;
        continue;
      }
      if (separator == ']') {
        ++pos_;
        const std::size_t count = element_scratch_.size() - mark;
        out = builder_.make_array_from(element_scratch_.data() + mark, count);
        element_scratch_.resize(mark);
        return true;
      }
      element_scratch_.resize(mark);
      return fail(pos_, "expected ',' or ']'");
    }
  }

  [[gnu::noinline]] bool parse_object(std::uint32_t& out, std::size_t depth) {
    if (depth >= max_depth) {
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

    const std::size_t arena_mark = key_arena_.size();
    const std::size_t pending_mark = pending_.size();
    const char* const input_data = data();

    while (true) {
      skip_whitespace();
      if (pos_ >= size()) {
        return fail(pos_, "unterminated object");
      }
      if (at(pos_) != '"') {
        return fail(pos_, "expected string key");
      }

      bool key_from_input = false;
      std::size_t key_offset = 0;
      std::size_t key_length = 0;
      const std::size_t key_start = pos_ + 1;
      const std::size_t key_stop = find_plain_end(key_start);
      if (key_stop < size() && at(key_stop) == '"') {
        key_from_input = true;
        key_offset = key_start;
        key_length = key_stop - key_start;
        pos_ = key_stop + 1;
      } else {
        sync_cursor();
        key_offset = key_arena_.size();
        if (!cursor_.scan_string(key_arena_, error_)) {
          return false;
        }
        load_cursor();
        key_length = key_arena_.size() - key_offset;
      }

      const char* const key_ptr =
          key_from_input ? input_data + key_offset
                         : key_arena_.data() + key_offset;
      std::size_t duplicate_index = pending_.size();
      for (std::size_t i = pending_mark; i < pending_.size(); ++i) {
        const pending_member& existing = pending_[i];
        if (existing.key_length != key_length) {
          continue;
        }
        if (key_length == 0) {
          duplicate_index = i;
          break;
        }
        const char* const existing_ptr =
            existing.from_input ? input_data + existing.key_offset
                                : key_arena_.data() + existing.key_offset;
        if (std::memcmp(existing_ptr, key_ptr, key_length) == 0) {
          duplicate_index = i;
          break;
        }
      }

      skip_whitespace();
      if (pos_ >= size() || at(pos_) != ':') {
        return fail(pos_, "expected ':' after object key");
      }
      ++pos_;

      std::uint32_t member_value = 0;
      if (!parse_value(member_value, depth + 1)) {
        return false;
      }

      if (duplicate_index < pending_.size()) {
        // Duplicate key policy: last value wins; first occurrence keeps its
        // position in the object.
        pending_[duplicate_index].value_index = member_value;
      } else {
        pending_.push_back(pending_member{key_offset, key_length, member_value,
                                          key_from_input});
      }

      skip_whitespace();
      if (pos_ >= size()) {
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
      return fail(pos_, "expected ',' or '}'");
    }

    const std::size_t member_count = pending_.size() - pending_mark;
    const std::size_t entries_mark = entries_scratch_.size();
    const char* const arena_data = key_arena_.data();
    for (std::size_t i = pending_mark; i < pending_.size(); ++i) {
      const pending_member& member = pending_[i];
      const char* const key_data =
          member.from_input ? input_data + member.key_offset
                            : arena_data + member.key_offset;
      entries_scratch_.push_back(engine::builder::object_entry{
          std::string_view{key_data, member.key_length}, member.value_index});
    }
    out = builder_.make_object_from(entries_scratch_.data() + entries_mark,
                                    member_count);
    entries_scratch_.resize(entries_mark);
    pending_.resize(pending_mark);
    key_arena_.resize(arena_mark);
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
  std::size_t pos_ = 0;
  std::string scratch_;
  std::string key_arena_;
  std::vector<pending_member> pending_;
  std::vector<std::uint32_t> element_scratch_;
  std::vector<engine::builder::object_entry> entries_scratch_;
};

}  // namespace reflect::json::parser::detail

export namespace reflect::json::parser {

engine::result<engine::document> parse(std::string_view input) {
  detail::parser state{input};
  return state.run();
}

}  // namespace reflect::json::parser
