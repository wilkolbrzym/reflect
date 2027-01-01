module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string_view>
#include <type_traits>
#include <vector>

module reflect.json.scanner;

#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 16
// GCC 16 in C++26 mode zero-initializes automatic storage by default
// (P2795R5). Every slot read by the tiny parser is written before use, so
// opt the token scratch array out of the eager zero-fill.
#define REFLECT_TINY_INDETERMINATE [[indeterminate]]
#else
#define REFLECT_TINY_INDETERMINATE
#endif

namespace reflect::json::scanner::detail {

namespace {

// Per-object duplicate-key tracking for the tiny reject policy. Decoded keys
// live in a fixed arena and are popped when the owning object closes so nested
// objects only compare against keys in their own scope. Capacity exhaustion or
// any decoding mismatch returns false so the caller falls back to the legacy
// tokenizer/tape builder.
struct tiny_duplicate_state {
  struct entry {
    std::uint16_t begin;
    std::uint16_t end;
  };
  static constexpr std::size_t kCapacity = 64;

  static int hex_digit(char c) noexcept {
    if (c >= '0' && c <= '9') {
      return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
      return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
      return c - 'A' + 10;
    }
    return -1;
  }

  static bool append_utf8(char* out, std::size_t limit, std::size_t& used,
                          std::uint32_t codepoint) noexcept {
    if (codepoint <= 0x7FU) {
      if (used + 1 > limit) {
        return false;
      }
      out[used++] = static_cast<char>(codepoint);
      return true;
    }
    if (codepoint <= 0x7FFU) {
      if (used + 2 > limit) {
        return false;
      }
      out[used++] = static_cast<char>(0xC0U | (codepoint >> 6));
      out[used++] = static_cast<char>(0x80U | (codepoint & 0x3FU));
      return true;
    }
    if (codepoint <= 0xFFFFU) {
      if (used + 3 > limit) {
        return false;
      }
      out[used++] = static_cast<char>(0xE0U | (codepoint >> 12));
      out[used++] =
          static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU));
      out[used++] = static_cast<char>(0x80U | (codepoint & 0x3FU));
      return true;
    }
    if (used + 4 > limit) {
      return false;
    }
    out[used++] = static_cast<char>(0xF0U | (codepoint >> 18));
    out[used++] = static_cast<char>(0x80U | ((codepoint >> 12) & 0x3FU));
    out[used++] = static_cast<char>(0x80U | ((codepoint >> 6) & 0x3FU));
    out[used++] = static_cast<char>(0x80U | (codepoint & 0x3FU));
    return true;
  }

  static bool decode_key(const char* data, std::size_t begin,
                         std::size_t end, char* out, std::size_t limit,
                         std::size_t& decoded_size) noexcept {
    std::size_t out_size = 0;
    std::size_t i = begin + 1;
    const std::size_t stop = end - 1;
    while (i < stop) {
      if (data[i] != '\\') {
        if (out_size >= limit) {
          return false;
        }
        out[out_size++] = data[i++];
        continue;
      }
      ++i;
      if (i >= stop) {
        return false;
      }
      const char escaped = data[i++];
      char simple = 0;
      switch (escaped) {
        case '"':
          simple = '"';
          break;
        case '\\':
          simple = '\\';
          break;
        case '/':
          simple = '/';
          break;
        case 'b':
          simple = '\b';
          break;
        case 'f':
          simple = '\f';
          break;
        case 'n':
          simple = '\n';
          break;
        case 'r':
          simple = '\r';
          break;
        case 't':
          simple = '\t';
          break;
        case 'u': {
          if (i + 4 > stop) {
            return false;
          }
          std::uint32_t value = 0;
          for (int k = 0; k < 4; ++k) {
            const int digit = hex_digit(data[i + static_cast<std::size_t>(k)]);
            if (digit < 0) {
              return false;
            }
            value = (value << 4) | static_cast<std::uint32_t>(digit);
          }
          i += 4;
          if (value >= 0xD800U && value <= 0xDBFFU) {
            if (i + 6 > stop || data[i] != '\\' || data[i + 1] != 'u') {
              return false;
            }
            i += 2;
            std::uint32_t low = 0;
            for (int k = 0; k < 4; ++k) {
              const int digit =
                  hex_digit(data[i + static_cast<std::size_t>(k)]);
              if (digit < 0) {
                return false;
              }
              low = (low << 4) | static_cast<std::uint32_t>(digit);
            }
            i += 4;
            if (low < 0xDC00U || low > 0xDFFFU) {
              return false;
            }
            value = 0x10000U + ((value - 0xD800U) << 10) +
                    (low - 0xDC00U);
          } else if (value >= 0xDC00U && value <= 0xDFFFU) {
            return false;
          }
          if (!append_utf8(out, limit, out_size, value)) {
            return false;
          }
          continue;
        }
        default:
          return false;
      }
      if (out_size >= limit) {
        return false;
      }
      out[out_size++] = simple;
    }
    decoded_size = out_size;
    return true;
  }

  bool record(const char* data, std::size_t begin, std::size_t end,
              std::size_t scope_begin) noexcept {
    std::size_t decoded = 0;
    if (!decode_key(data, begin, end, arena + arena_used,
                    kTinyInputLimit - arena_used, decoded)) {
      return false;
    }
    for (std::size_t i = scope_begin; i < entry_count; ++i) {
      const entry& seen = entries[i];
      const std::size_t seen_size =
          static_cast<std::size_t>(seen.end - seen.begin);
      if (seen_size == decoded &&
          std::memcmp(arena + seen.begin, arena + arena_used, decoded) ==
              0) {
        if (first_duplicate == kTinyNoDuplicate) {
          first_duplicate = begin;
        }
        return true;
      }
    }
    if (entry_count >= kCapacity) {
      return false;
    }
    entries[entry_count++] = entry{
        static_cast<std::uint16_t>(arena_used),
        static_cast<std::uint16_t>(arena_used + decoded)};
    arena_used += decoded;
    return true;
  }

  void restore(std::size_t scope_begin, std::size_t arena_begin) noexcept {
    entry_count = scope_begin;
    arena_used = arena_begin;
  }

  char arena[kTinyInputLimit];
  entry entries[kCapacity];
  std::size_t entry_count = 0;
  std::size_t arena_used = 0;
  std::size_t first_duplicate = kTinyNoDuplicate;
};

struct tiny_duplicate_empty {};

template <bool CheckDuplicates>
using tiny_duplicate_base =
    std::conditional_t<CheckDuplicates, tiny_duplicate_state,
                       tiny_duplicate_empty>;

// Direct parser for tiny documents. It accepts exactly the same strict JSON
// grammar, depth, string/UTF-8, and scalar checks as the stage-1/stage-2 fast
// path, writing the same preorder tape when requested, but without building
// event arrays. With CheckDuplicates enabled it also records the first
// duplicate object key in each object scope under the reject policy. Any
// unsupported or malformed input returns false so the caller falls back to the
// exact legacy tokenizer/tape builder for diagnostics.
template <bool StoreTokens, bool CheckDuplicates = false>
class tiny_parser : private tiny_duplicate_base<CheckDuplicates> {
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

  std::size_t duplicate_offset() const noexcept {
    if constexpr (CheckDuplicates) {
      const auto& duplicates =
          static_cast<const tiny_duplicate_state&>(*this);
      return duplicates.first_duplicate;
    }
    return kTinyNoDuplicate;
  }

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

  bool record_key(std::size_t begin, std::size_t end,
                  std::size_t scope_begin) noexcept {
    if constexpr (CheckDuplicates) {
      auto& duplicates = static_cast<tiny_duplicate_state&>(*this);
      return duplicates.record(data_, begin, end, scope_begin);
    }
    static_cast<void>(begin);
    static_cast<void>(end);
    static_cast<void>(scope_begin);
    return true;
  }

  void restore_keys(std::size_t scope_begin,
                    std::size_t arena_begin) noexcept {
    if constexpr (CheckDuplicates) {
      auto& duplicates = static_cast<tiny_duplicate_state&>(*this);
      duplicates.restore(scope_begin, arena_begin);
    }
    static_cast<void>(scope_begin);
    static_cast<void>(arena_begin);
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
    std::size_t duplicate_scope = 0;
    std::size_t duplicate_arena = 0;
    if constexpr (CheckDuplicates) {
      const auto& duplicates =
          static_cast<const tiny_duplicate_state&>(*this);
      duplicate_scope = duplicates.entry_count;
      duplicate_arena = duplicates.arena_used;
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
      restore_keys(duplicate_scope, duplicate_arena);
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
      if (!record_key(key_begin, key_end, duplicate_scope)) {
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
        restore_keys(duplicate_scope, duplicate_arena);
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

template <bool CheckDuplicates>
bool build_tiny_impl(std::string_view input,
                     const engine::format::parse_options& options,
                     std::vector<token>& out,
                     std::size_t& duplicate_offset) noexcept {
  REFLECT_TINY_INDETERMINATE token tiny_tokens[kTinyInputLimit];
  tiny_parser<true, CheckDuplicates> parser{input, options, tiny_tokens};
  duplicate_offset = kTinyNoDuplicate;
  if (!parser.run()) {
    return false;
  }
  if constexpr (CheckDuplicates) {
    duplicate_offset = parser.duplicate_offset();
    if (duplicate_offset != kTinyNoDuplicate) {
      return true;
    }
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

}  // namespace

bool build_tiny_tokens(std::string_view input,
                       const engine::format::parse_options& options,
                       std::vector<token>& out,
                       std::size_t& duplicate_offset) noexcept {
  if (options.duplicates == engine::format::duplicate_keys::reject) {
    return build_tiny_impl<true>(input, options, out, duplicate_offset);
  }
  return build_tiny_impl<false>(input, options, out, duplicate_offset);
}

bool validate_tiny(std::string_view input,
                   const engine::format::parse_options& options) noexcept {
  tiny_parser<false> parser{input, options, nullptr};
  return parser.run();
}

}  // namespace reflect::json::scanner::detail
