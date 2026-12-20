module;

#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

export module reflect.json.parser;

import reflect.engine;
import reflect.json.lexer;

namespace reflect::json::parser::detail {

inline constexpr std::size_t max_depth = 512;

struct pending_member {
  std::size_t key_offset = 0;
  std::size_t key_length = 0;
  std::uint32_t value_index = 0;
};

class parser {
 public:
  explicit parser(std::string_view input) noexcept : cursor_{input} {}

  engine::result<engine::document> run() {
    cursor_.skip_whitespace();
    std::uint32_t root = 0;
    if (!parse_value(root, 0)) {
      return std::unexpected(std::move(error_));
    }
    cursor_.skip_whitespace();
    if (!cursor_.eof()) {
      static_cast<void>(fail(cursor_.pos, "unexpected trailing data"));
      return std::unexpected(std::move(error_));
    }
    return builder_.finish(root);
  }

 private:
  bool fail(std::size_t offset, const char* message) {
    error_.offset = offset;
    error_.message = message;
    return false;
  }

  bool expect_literal(std::string_view literal) {
    if (cursor_.consume_literal(literal)) {
      return true;
    }
    const std::size_t start = cursor_.pos;
    const std::size_t input_size = cursor_.input.size();
    std::size_t offset = start;
    while (offset < input_size && offset - start < literal.size() &&
           cursor_.input[offset] == literal[offset - start]) {
      ++offset;
    }
    return fail(offset, "invalid literal");
  }

  bool parse_number(std::uint32_t& out) {
    std::string_view raw;
    if (!cursor_.scan_number(raw, error_)) {
      return false;
    }
    const std::size_t offset = cursor_.pos - raw.size();
    const char* const begin = raw.data();
    const char* const end = begin + raw.size();

    if (raw.find_first_of(".eE") == std::string_view::npos) {
      std::int64_t parsed = 0;
      const auto [ptr, ec] = std::from_chars(begin, end, parsed, 10);
      if (ec == std::errc{} && ptr == end) {
        out = builder_.make_int64(parsed);
        return true;
      }
      if (ec == std::errc::invalid_argument) {
        return fail(offset, "invalid number");
      }
      // Integer overflow: fall through and try a double representation.
    }

    double parsed = 0.0;
    const auto [ptr, ec] =
        std::from_chars(begin, end, parsed, std::chars_format::general);
    if (ec != std::errc{} || ptr != end || !std::isfinite(parsed)) {
      return fail(offset, "number out of range");
    }
    out = builder_.make_double(parsed);
    return true;
  }

  bool parse_array(std::uint32_t& out, std::size_t depth) {
    if (depth >= max_depth) {
      return fail(cursor_.pos, "maximum nesting depth exceeded");
    }
    ++cursor_.pos;  // consume '['
    cursor_.skip_whitespace();
    if (cursor_.eof()) {
      return fail(cursor_.pos, "unterminated array");
    }
    if (cursor_.peek() == ']') {
      ++cursor_.pos;
      out = builder_.make_array(std::vector<std::uint32_t>{});
      return true;
    }

    std::vector<std::uint32_t> elements;
    elements.reserve(4);
    while (true) {
      std::uint32_t element = 0;
      if (!parse_value(element, depth + 1)) {
        return false;
      }
      elements.push_back(element);

      cursor_.skip_whitespace();
      if (cursor_.eof()) {
        return fail(cursor_.pos, "expected ',' or ']'");
      }
      const char separator = cursor_.peek();
      if (separator == ',') {
        ++cursor_.pos;
        continue;
      }
      if (separator == ']') {
        ++cursor_.pos;
        out = builder_.make_array(std::move(elements));
        return true;
      }
      return fail(cursor_.pos, "expected ',' or ']'");
    }
  }

  bool parse_object(std::uint32_t& out, std::size_t depth) {
    if (depth >= max_depth) {
      return fail(cursor_.pos, "maximum nesting depth exceeded");
    }
    ++cursor_.pos;  // consume '{'
    cursor_.skip_whitespace();
    if (cursor_.eof()) {
      return fail(cursor_.pos, "unterminated object");
    }
    if (cursor_.peek() == '}') {
      ++cursor_.pos;
      out = builder_.make_object(std::vector<engine::builder::object_entry>{});
      return true;
    }

    const std::size_t arena_mark = key_arena_.size();
    std::vector<pending_member> pending;
    pending.reserve(4);

    while (true) {
      cursor_.skip_whitespace();
      if (cursor_.eof()) {
        return fail(cursor_.pos, "unterminated object");
      }
      if (cursor_.peek() != '"') {
        return fail(cursor_.pos, "expected string key");
      }

      const std::size_t key_offset = key_arena_.size();
      if (!cursor_.scan_string(key_arena_, error_)) {
        return false;
      }
      const std::size_t key_length = key_arena_.size() - key_offset;

      std::size_t duplicate_index = pending.size();
      const char* const key_data = key_arena_.data();
      for (std::size_t i = 0; i < pending.size(); ++i) {
        if (pending[i].key_length == key_length &&
            std::memcmp(key_data + pending[i].key_offset,
                        key_data + key_offset, key_length) == 0) {
          duplicate_index = i;
          break;
        }
      }

      cursor_.skip_whitespace();
      if (cursor_.eof() || cursor_.peek() != ':') {
        return fail(cursor_.pos, "expected ':' after object key");
      }
      ++cursor_.pos;

      std::uint32_t member_value = 0;
      if (!parse_value(member_value, depth + 1)) {
        return false;
      }

      if (duplicate_index < pending.size()) {
        // Duplicate key policy: last value wins; first occurrence keeps its
        // position in the object.
        pending[duplicate_index].value_index = member_value;
      } else {
        pending.push_back(
            pending_member{key_offset, key_length, member_value});
      }

      cursor_.skip_whitespace();
      if (cursor_.eof()) {
        return fail(cursor_.pos, "expected ',' or '}'");
      }
      const char separator = cursor_.peek();
      if (separator == ',') {
        ++cursor_.pos;
        continue;
      }
      if (separator == '}') {
        ++cursor_.pos;
        break;
      }
      return fail(cursor_.pos, "expected ',' or '}'");
    }

    std::vector<engine::builder::object_entry> members;
    members.reserve(pending.size());
    const char* const key_data = key_arena_.data();
    for (const auto& member : pending) {
      members.push_back(engine::builder::object_entry{
          std::string_view{key_data + member.key_offset, member.key_length},
          member.value_index});
    }
    out = builder_.make_object(std::move(members));
    key_arena_.resize(arena_mark);
    return true;
  }

  bool parse_value(std::uint32_t& out, std::size_t depth) {
    cursor_.skip_whitespace();
    if (cursor_.eof()) {
      return fail(cursor_.pos, "unexpected end of input");
    }
    const char current = cursor_.peek();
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
        scratch_.clear();
        if (!cursor_.scan_string(scratch_, error_)) {
          return false;
        }
        out = builder_.make_string(scratch_);
        return true;
      case '[':
        return parse_array(out, depth);
      case '{':
        return parse_object(out, depth);
      default:
        if (current == '-' || (current >= '0' && current <= '9')) {
          return parse_number(out);
        }
        return fail(cursor_.pos, "expected value");
    }
  }

  lexer::cursor cursor_;
  engine::builder builder_;
  engine::error error_;
  std::string scratch_;
  std::string key_arena_;
};

}  // namespace reflect::json::parser::detail

export namespace reflect::json::parser {

engine::result<engine::document> parse(std::string_view input) {
  detail::parser state{input};
  return state.run();
}

}  // namespace reflect::json::parser
