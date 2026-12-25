module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <new>
#include <string_view>
#include <vector>

module reflect.json.scanner;

namespace reflect::json::scanner::detail {

namespace {

// Direct parser for tiny documents. It accepts exactly the same strict JSON
// grammar, depth, string/UTF-8, and scalar checks as the stage-1/stage-2 fast
// path, writing the same preorder tape when requested, but without building
// event arrays. Any unsupported or malformed input returns false so the
// caller falls back to the exact legacy tokenizer/tape builder for
// diagnostics.
template <bool StoreTokens>
class tiny_parser {
 public:
  tiny_parser(std::string_view input,
              const engine::format::parse_options& options,
              token* out) noexcept
      : data_(input.data()),
        size_(input.size()),
        max_depth_(options.max_depth),
        validate_utf8_(options.validate_utf8),
        out_(out) {}

  bool run() noexcept {
    std::size_t pos = skip_ws(0);
    if (!parse_value(pos, 0)) {
      return false;
    }
    pos = skip_ws(pos);
    return pos == size_;
  }

  std::size_t token_count() const noexcept { return written_; }

 private:
  static bool is_delimiter(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '{' ||
           c == '}' || c == '[' || c == ']' || c == ',' || c == ':' ||
           c == '"';
  }

  std::size_t skip_ws(std::size_t pos) const noexcept {
    while (pos < size_) {
      const char c = data_[pos];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++pos;
        continue;
      }
      break;
    }
    return pos;
  }

  bool push(std::size_t begin, std::size_t end, std::size_t subtree_end,
            std::size_t count, token_kind kind) noexcept {
    if constexpr (StoreTokens) {
      if (written_ >= kTinyInputLimit) {
        return false;
      }
      out_[written_] = token{static_cast<std::uint32_t>(begin),
                             static_cast<std::uint32_t>(end),
                             static_cast<std::uint32_t>(subtree_end),
                             static_cast<std::uint32_t>(count), kind};
    }
    ++written_;
    return true;
  }

  void set_container(std::size_t index, std::size_t begin, std::size_t end,
                     std::size_t count, token_kind kind) noexcept {
    if constexpr (StoreTokens) {
      out_[index] = token{static_cast<std::uint32_t>(begin),
                          static_cast<std::uint32_t>(end),
                          static_cast<std::uint32_t>(written_),
                          static_cast<std::uint32_t>(count), kind};
    }
  }

  bool parse_string_lexeme(std::size_t& pos, std::size_t& begin,
                           std::size_t& end, token_kind& kind) const noexcept {
    begin = pos;
    std::size_t i = pos + 1;
    bool escaped = false;
    bool needs_validation = false;
    while (i < size_) {
      // Skip safe ASCII runs eight bytes at a time. Any chunk containing a
      // quote, backslash, control, or non-ASCII byte is resumed byte-wise so
      // the lowest set bit matches the first significant byte.
      while (i + 8 <= size_) {
        const std::uint64_t word = load_u64_fast(data_ + i);
        constexpr std::uint64_t kQuoteBytes = 0x2222222222222222ULL;
        constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
        constexpr std::uint64_t kOnes = 0x0101010101010101ULL;
        const std::uint64_t quoted = word ^ kQuoteBytes;
        const std::uint64_t quotes = (quoted - kOnes) & ~quoted & kHigh;
        const std::uint64_t specials =
            string_special_high_bits(word) | quotes;
        if (specials == 0) {
          i += 8;
          continue;
        }
        i += static_cast<std::size_t>(std::countr_zero(specials)) / 8;
        break;
      }
      if (i >= size_) {
        break;
      }
      const unsigned char c = static_cast<unsigned char>(data_[i]);
      if (c == static_cast<unsigned char>('\\')) {
        escaped = true;
        needs_validation = true;
        i += 2;
        continue;
      }
      if (c == static_cast<unsigned char>('"')) {
        if (needs_validation) {
          const std::string_view body{data_ + begin + 1, i - begin - 1};
          if (!validate_string_body_fast(body, validate_utf8_)) {
            return false;
          }
        }
        end = i + 1;
        kind = escaped ? token_kind::string_escaped : token_kind::string;
        pos = end;
        return true;
      }
      if (c < 0x20U) {
        return false;
      }
      if (c >= 0x80U && validate_utf8_) {
        needs_validation = true;
      }
      ++i;
    }
    return false;
  }

  bool parse_string_value(std::size_t& pos) {
    std::size_t begin = 0;
    std::size_t end = 0;
    token_kind kind = token_kind::string;
    if (!parse_string_lexeme(pos, begin, end, kind)) {
      return false;
    }
    return push(begin, end, 0, 0, kind);
  }

  bool parse_scalar(std::size_t& pos) {
    const std::size_t begin = pos;
    std::size_t i = pos;
    while (i < size_ && !is_delimiter(data_[i])) {
      ++i;
    }
    if (i == begin) {
      return false;
    }
    token_kind kind = token_kind::null_value;
    if (!classify_scalar_fast(data_ + begin, i - begin, size_ - begin,
                              kind)) {
      return false;
    }
    if (!push(begin, i, 0, 0, kind)) {
      return false;
    }
    pos = i;
    return true;
  }

  bool parse_array(std::size_t& pos, std::size_t depth) {
    if (depth + 1 > max_depth_) {
      return false;
    }
    const std::size_t begin = pos;
    const std::size_t token_index = written_;
    if (!push(begin, begin, 0, 0, token_kind::array)) {
      return false;
    }
    ++pos;
    const std::size_t child_depth = depth + 1;
    std::size_t count = 0;
    pos = skip_ws(pos);
    if (pos < size_ && data_[pos] == ']') {
      ++pos;
      set_container(token_index, begin, pos, count, token_kind::array);
      return true;
    }
    for (;;) {
      pos = skip_ws(pos);
      if (!parse_value(pos, child_depth)) {
        return false;
      }
      ++count;
      pos = skip_ws(pos);
      if (pos >= size_) {
        return false;
      }
      if (data_[pos] == ',') {
        ++pos;
        pos = skip_ws(pos);
        if (pos < size_ && data_[pos] == ']') {
          return false;
        }
        continue;
      }
      if (data_[pos] == ']') {
        ++pos;
        set_container(token_index, begin, pos, count, token_kind::array);
        return true;
      }
      return false;
    }
  }

  bool parse_object(std::size_t& pos, std::size_t depth) {
    if (depth + 1 > max_depth_) {
      return false;
    }
    const std::size_t begin = pos;
    const std::size_t token_index = written_;
    if (!push(begin, begin, 0, 0, token_kind::object)) {
      return false;
    }
    ++pos;
    const std::size_t child_depth = depth + 1;
    std::size_t count = 0;
    pos = skip_ws(pos);
    if (pos < size_ && data_[pos] == '}') {
      ++pos;
      set_container(token_index, begin, pos, count, token_kind::object);
      return true;
    }
    for (;;) {
      pos = skip_ws(pos);
      if (pos >= size_ || data_[pos] != '"') {
        return false;
      }
      std::size_t key_begin = 0;
      std::size_t key_end = 0;
      token_kind key_kind = token_kind::string;
      if (!parse_string_lexeme(pos, key_begin, key_end, key_kind)) {
        return false;
      }
      if (!push(key_begin, key_end, 0, 0, key_kind)) {
        return false;
      }
      pos = skip_ws(pos);
      if (pos >= size_ || data_[pos] != ':') {
        return false;
      }
      ++pos;
      pos = skip_ws(pos);
      if (!parse_value(pos, child_depth)) {
        return false;
      }
      ++count;
      pos = skip_ws(pos);
      if (pos >= size_) {
        return false;
      }
      if (data_[pos] == ',') {
        ++pos;
        pos = skip_ws(pos);
        if (pos < size_ && data_[pos] == '}') {
          return false;
        }
        continue;
      }
      if (data_[pos] == '}') {
        ++pos;
        set_container(token_index, begin, pos, count, token_kind::object);
        return true;
      }
      return false;
    }
  }

  bool parse_value(std::size_t& pos, std::size_t depth) {
    if (pos >= size_) {
      return false;
    }
    const char c = data_[pos];
    if (c == '"') {
      return parse_string_value(pos);
    }
    if (c == '{') {
      return parse_object(pos, depth);
    }
    if (c == '[') {
      return parse_array(pos, depth);
    }
    return parse_scalar(pos);
  }

  const char* data_;
  std::size_t size_;
  std::size_t max_depth_;
  bool validate_utf8_;
  token* out_;
  std::size_t written_ = 0;
};

}  // namespace

bool build_tiny_tokens(std::string_view input,
                       const engine::format::parse_options& options,
                       std::vector<token>& out) noexcept {
  token tiny_tokens[kTinyInputLimit];
  tiny_parser<true> parser{input, options, tiny_tokens};
  if (!parser.run()) {
    return false;
  }
  const std::size_t token_count = parser.token_count();
  if (token_count > kTinyInputLimit) {
    return false;
  }
  try {
    out.assign(tiny_tokens, tiny_tokens + token_count);
  } catch (const std::bad_alloc&) {
    return false;
  }
  return true;
}

bool validate_tiny(std::string_view input,
                   const engine::format::parse_options& options) noexcept {
  tiny_parser<false> parser{input, options, nullptr};
  return parser.run();
}

}  // namespace reflect::json::scanner::detail
