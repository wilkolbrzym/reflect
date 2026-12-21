module;

#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

export module reflect.json.serializer;

import reflect.engine;

export namespace reflect::json {

struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;
  bool escape_non_ascii = false;
  bool trailing_newline = false;
};

}  // namespace reflect::json

namespace reflect::json::detail {

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_SERIALIZER_INLINE inline __attribute__((always_inline))
#define REFLECT_SERIALIZER_NOINLINE __attribute__((noinline))
#else
#define REFLECT_SERIALIZER_INLINE inline
#define REFLECT_SERIALIZER_NOINLINE
#endif

inline constexpr char hex_digits[] = "0123456789abcdef";

// Returns a mask with bit 7 set in every byte that must be escaped: control
// bytes (< 0x20), '"' or '\\'. Bits are only used to locate the first byte.
inline std::uint64_t escape_mask(std::uint64_t word) noexcept {
  constexpr std::uint64_t high_bits = 0x8080808080808080ULL;
  constexpr std::uint64_t low_bits = 0x0101010101010101ULL;
  constexpr std::uint64_t space_bytes = 0x2020202020202020ULL;
  constexpr std::uint64_t quote_bytes = 0x2222222222222222ULL;
  constexpr std::uint64_t backslash_bytes = 0x5C5C5C5C5C5C5C5CULL;

  const std::uint64_t control =
      (word - space_bytes) & ~word & high_bits;
  const std::uint64_t quoted = word ^ quote_bytes;
  const std::uint64_t quote =
      (quoted - low_bits) & ~quoted & high_bits;
  const std::uint64_t slashed = word ^ backslash_bytes;
  const std::uint64_t backslash =
      (slashed - low_bits) & ~slashed & high_bits;
  return control | quote | backslash;
}

inline std::uint64_t low_bytes_mask(std::size_t count) noexcept {
  if (count >= 8U) {
    return ~std::uint64_t{0};
  }
  return (std::uint64_t{1} << (count * 8U)) - std::uint64_t{1};
}

// Copies a short run into the internal buffer without reading past the end of
// the source. Longer runs use std::memcpy directly.
REFLECT_SERIALIZER_INLINE void copy_bytes(char* destination,
                                          const char* source,
                                          std::size_t length) noexcept {
  if (length >= 8U) {
    if (length <= 16U) {
      std::memcpy(destination, source, 8U);
      if (length != 8U) {
        std::memcpy(destination + length - 8U, source + length - 8U, 8U);
      }
      return;
    }
    std::memcpy(destination, source, length);
    return;
  }
  switch (length) {
    case 0:
      return;
    case 1:
      destination[0] = source[0];
      return;
    case 2:
      std::memcpy(destination, source, 2U);
      return;
    case 3:
      std::memcpy(destination, source, 2U);
      destination[2] = source[2];
      return;
    case 4:
      std::memcpy(destination, source, 4U);
      return;
    case 5:
      std::memcpy(destination, source, 4U);
      destination[4] = source[4];
      return;
    case 6:
      std::memcpy(destination, source, 4U);
      std::memcpy(destination + 4U, source + 4U, 2U);
      return;
    default:
      std::memcpy(destination, source, 4U);
      std::memcpy(destination + 3U, source + 3U, 4U);
      return;
  }
}

// Small stack buffer that batches output into the target std::string. This
// keeps per-token writes cheap and preserves stringify_to buffer reuse.
class output_buffer {
 public:
  static constexpr std::size_t kCapacity = 16384;

  explicit output_buffer(std::string& target) noexcept
      : target_(target),
        cursor_(storage_),
        limit_(storage_ + kCapacity) {}

  output_buffer(const output_buffer&) = delete;
  output_buffer& operator=(const output_buffer&) = delete;

  REFLECT_SERIALIZER_INLINE void put(char value) {
    if (cursor_ == limit_) {
      flush();
    }
    *cursor_ = value;
    ++cursor_;
  }

  REFLECT_SERIALIZER_INLINE void write_bytes(const char* data,
                                             std::size_t length) {
    if (length == 0U) {
      return;
    }
    const std::size_t available =
        static_cast<std::size_t>(limit_ - cursor_);
    if (length <= available) {
      copy_bytes(cursor_, data, length);
      cursor_ += length;
      return;
    }
    flush();
    if (length >= kCapacity) {
      target_.append(data, length);
      return;
    }
    copy_bytes(cursor_, data, length);
    cursor_ += length;
  }

  inline void put_spaces(std::size_t count) {
    while (count != 0U) {
      const std::size_t available =
          static_cast<std::size_t>(limit_ - cursor_);
      if (available == 0U) {
        flush();
        continue;
      }
      const std::size_t chunk = count < available ? count : available;
      std::memset(cursor_, ' ', chunk);
      cursor_ += chunk;
      count -= chunk;
    }
  }

  REFLECT_SERIALIZER_INLINE char* reserve_head(std::size_t minimum) {
    if (static_cast<std::size_t>(limit_ - cursor_) < minimum) {
      flush();
    }
    return cursor_;
  }

  REFLECT_SERIALIZER_INLINE char* limit() const noexcept { return limit_; }

  REFLECT_SERIALIZER_INLINE void commit(char* position) noexcept {
    cursor_ = position;
  }

  void flush() {
    if (cursor_ != storage_) {
      target_.append(storage_,
                     static_cast<std::size_t>(cursor_ - storage_));
      cursor_ = storage_;
    }
  }

 private:
  std::string& target_;
  char storage_[kCapacity];
  char* cursor_;
  char* limit_;
};

inline void put_unicode_escape(output_buffer& out, std::uint32_t unit) {
  char buffer[6];
  buffer[0] = '\\';
  buffer[1] = 'u';
  buffer[2] = hex_digits[static_cast<std::size_t>((unit >> 12U) & 0x0FU)];
  buffer[3] = hex_digits[static_cast<std::size_t>((unit >> 8U) & 0x0FU)];
  buffer[4] = hex_digits[static_cast<std::size_t>((unit >> 4U) & 0x0FU)];
  buffer[5] = hex_digits[static_cast<std::size_t>(unit & 0x0FU)];
  out.write_bytes(buffer, sizeof(buffer));
}

inline void put_escaped_byte(output_buffer& out, unsigned char byte) {
  switch (byte) {
    case 0x22U:
      out.write_bytes("\\\"", 2U);
      return;
    case 0x5CU:
      out.write_bytes("\\\\", 2U);
      return;
    case 0x08U:
      out.write_bytes("\\b", 2U);
      return;
    case 0x0CU:
      out.write_bytes("\\f", 2U);
      return;
    case 0x0AU:
      out.write_bytes("\\n", 2U);
      return;
    case 0x0DU:
      out.write_bytes("\\r", 2U);
      return;
    case 0x09U:
      out.write_bytes("\\t", 2U);
      return;
    default:
      if (byte < 0x20U) {
        put_unicode_escape(out, byte);
      } else {
        out.put(static_cast<char>(byte));
      }
      return;
  }
}

// Decode one UTF-8 scalar. Returns 0 on malformed input.
inline std::uint32_t decode_utf8(std::string_view text, std::size_t pos,
                                 std::size_t& length) noexcept {
  const auto byte_at = [&text](std::size_t index) {
    return static_cast<unsigned char>(text[index]);
  };
  const unsigned char b0 = byte_at(pos);
  if (b0 < 0x80U) {
    length = 1;
    return b0;
  }
  if (b0 >= 0xC2U && b0 <= 0xDFU && pos + 1 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    if ((b1 & 0xC0U) != 0x80U) {
      return 0;
    }
    length = 2;
    return (static_cast<std::uint32_t>(b0 & 0x1FU) << 6) |
           static_cast<std::uint32_t>(b1 & 0x3FU);
  }
  if (b0 >= 0xE0U && b0 <= 0xEFU && pos + 2 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    const unsigned char b2 = byte_at(pos + 2);
    if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U) {
      return 0;
    }
    if (b0 == 0xE0U && b1 < 0xA0U) {
      return 0;
    }
    if (b0 == 0xEDU && b1 >= 0xA0U) {
      return 0;
    }
    length = 3;
    return (static_cast<std::uint32_t>(b0 & 0x0FU) << 12) |
           (static_cast<std::uint32_t>(b1 & 0x3FU) << 6) |
           static_cast<std::uint32_t>(b2 & 0x3FU);
  }
  if (b0 >= 0xF0U && b0 <= 0xF4U && pos + 3 < text.size()) {
    const unsigned char b1 = byte_at(pos + 1);
    const unsigned char b2 = byte_at(pos + 2);
    const unsigned char b3 = byte_at(pos + 3);
    if ((b1 & 0xC0U) != 0x80U || (b2 & 0xC0U) != 0x80U ||
        (b3 & 0xC0U) != 0x80U) {
      return 0;
    }
    if (b0 == 0xF0U && b1 < 0x90U) {
      return 0;
    }
    if (b0 == 0xF4U && b1 >= 0x90U) {
      return 0;
    }
    length = 4;
    return (static_cast<std::uint32_t>(b0 & 0x07U) << 18) |
           (static_cast<std::uint32_t>(b1 & 0x3FU) << 12) |
           (static_cast<std::uint32_t>(b2 & 0x3FU) << 6) |
           static_cast<std::uint32_t>(b3 & 0x3FU);
  }
  return 0;
}

REFLECT_SERIALIZER_NOINLINE void append_escaped_plain_slow(
    output_buffer& out, std::string_view text) {
  out.put('"');
  const char* const data = text.data();
  const std::size_t size = text.size();
  std::size_t run = 0;
  std::size_t pos = 0;
  while (size - pos >= 8U) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + pos, sizeof(word));
    const std::uint64_t special = escape_mask(word);
    if (special == 0U) {
      pos += 8U;
      continue;
    }
    const std::size_t offset =
        static_cast<std::size_t>(std::countr_zero(special)) >> 3;
    const std::size_t hit = pos + offset;
    if (hit > run) {
      out.write_bytes(data + run, hit - run);
    }
    put_escaped_byte(out, static_cast<unsigned char>(data[hit]));
    run = hit + 1U;
    pos = run;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
      if (pos > run) {
        out.write_bytes(data + run, pos - run);
      }
      put_escaped_byte(out, byte);
      run = pos + 1U;
    }
    ++pos;
  }
  if (run < size) {
    out.write_bytes(data + run, size - run);
  }
  out.put('"');
}

REFLECT_SERIALIZER_INLINE void append_escaped_plain(output_buffer& out,
                                                    std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  std::size_t pos = 0;
  while (size - pos >= 8U) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + pos, sizeof(word));
    if (escape_mask(word) != 0U) {
      append_escaped_plain_slow(out, text);
      return;
    }
    pos += 8U;
  }
  if (pos < size) {
    std::uint64_t word = 0;
    const std::size_t remaining = size - pos;
    std::memcpy(&word, data + pos, remaining);
    if ((escape_mask(word) & low_bytes_mask(remaining)) != 0U) {
      append_escaped_plain_slow(out, text);
      return;
    }
  }
  if (size <= output_buffer::kCapacity - 2U) {
    char* const start = out.reserve_head(size + 2U);
    start[0] = '"';
    copy_bytes(start + 1, data, size);
    start[size + 1] = '"';
    out.commit(start + size + 2U);
    return;
  }
  out.put('"');
  out.write_bytes(data, size);
  out.put('"');
}

inline void append_escaped_ascii_only(output_buffer& out,
                                      std::string_view text) {
  out.put('"');
  const char* const data = text.data();
  const std::size_t size = text.size();
  std::size_t run = 0;
  std::size_t pos = 0;
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x80U) {
      if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
        if (pos > run) {
          out.write_bytes(data + run, pos - run);
        }
        put_escaped_byte(out, byte);
        run = pos + 1U;
      }
      ++pos;
      continue;
    }
    std::size_t length = 0;
    const std::uint32_t codepoint = decode_utf8(text, pos, length);
    if (pos > run) {
      out.write_bytes(data + run, pos - run);
    }
    if (codepoint == 0U) {
      put_unicode_escape(out, byte);
      ++pos;
      run = pos;
      continue;
    }
    if (codepoint <= 0xFFFFU) {
      put_unicode_escape(out, codepoint);
    } else {
      const std::uint32_t adjusted = codepoint - 0x10000U;
      put_unicode_escape(out, 0xD800U + (adjusted >> 10U));
      put_unicode_escape(out, 0xDC00U + (adjusted & 0x3FFU));
    }
    pos += length;
    run = pos;
  }
  if (run < size) {
    out.write_bytes(data + run, size - run);
  }
  out.put('"');
}

template <bool EscapeNonAscii>
REFLECT_SERIALIZER_INLINE void append_escaped(output_buffer& out,
                                              std::string_view text) {
  if constexpr (EscapeNonAscii) {
    append_escaped_ascii_only(out, text);
  } else {
    append_escaped_plain(out, text);
  }
}

REFLECT_SERIALIZER_INLINE void append_int64(output_buffer& out,
                                            std::int64_t number) {
  char* const start = out.reserve_head(32U);
  const auto [ptr, ec] = std::to_chars(start, out.limit(), number);
  if (ec == std::errc{}) {
    out.commit(ptr);
  } else {
    out.write_bytes("null", 4U);
  }
}

REFLECT_SERIALIZER_INLINE void append_double(output_buffer& out,
                                             double number) {
  if (!std::isfinite(number)) {
    out.write_bytes("null", 4U);
    return;
  }
  char* const start = out.reserve_head(64U);
  const auto [ptr, ec] = std::to_chars(start, out.limit(), number);
  if (ec == std::errc{}) {
    out.commit(ptr);
  } else {
    out.write_bytes("null", 4U);
  }
}

template <bool Pretty, bool EscapeNonAscii>
class serializer {
 public:
  serializer(std::string& out, const write_options& options) noexcept
      : out_(out),
        indent_(options.indent),
        sort_keys_(options.sort_keys) {}

  void write(const engine::value& root, std::size_t depth = 0) {
    write_item(root, depth);
  }

  void terminate(bool trailing_newline) {
    if (trailing_newline) {
      out_.put('\n');
    }
    out_.flush();
  }

 private:
  REFLECT_SERIALIZER_INLINE void write_item(const engine::value& current,
                                            std::size_t depth) {
    switch (current.type()) {
      case engine::kind::null_value:
        out_.write_bytes("null", 4U);
        return;
      case engine::kind::boolean:
        if (current.as_bool()) {
          out_.write_bytes("true", 4U);
        } else {
          out_.write_bytes("false", 5U);
        }
        return;
      case engine::kind::integer:
        append_int64(out_, current.as_int64());
        return;
      case engine::kind::floating:
        append_double(out_, current.as_double());
        return;
      case engine::kind::string:
        append_escaped<EscapeNonAscii>(out_, current.as_string());
        return;
      case engine::kind::array:
        write_array(current, depth);
        return;
      case engine::kind::object:
        write_object(current, depth);
        return;
      default:
        out_.write_bytes("null", 4U);
        return;
    }
  }

  void newline_indent(std::size_t depth) {
    out_.put('\n');
    out_.put_spaces(depth * indent_);
  }

  REFLECT_SERIALIZER_NOINLINE void write_array(const engine::value& current,
                                               std::size_t depth) {
    const std::size_t count = current.size();
    out_.put('[');
    if (count == 0U) {
      out_.put(']');
      return;
    }
    if constexpr (Pretty) {
      for (std::size_t index = 0; index < count; ++index) {
        if (index != 0U) {
          out_.put(',');
        }
        newline_indent(depth + 1U);
        write_item(current[index], depth + 1U);
      }
      newline_indent(depth);
    } else {
      for (std::size_t index = 0; index < count; ++index) {
        if (index != 0U) {
          out_.put(',');
        }
        write_item(current[index], depth + 1U);
      }
    }
    out_.put(']');
  }

  REFLECT_SERIALIZER_NOINLINE void write_object(const engine::value& current,
                                                std::size_t depth) {
    const std::size_t count = current.size();
    out_.put('{');
    if (count == 0U) {
      out_.put('}');
      return;
    }
    if (sort_keys_) {
      write_object_sorted(current, depth, count);
      return;
    }
    if constexpr (Pretty) {
      for (std::size_t index = 0; index < count; ++index) {
        if (index != 0U) {
          out_.put(',');
        }
        newline_indent(depth + 1U);
        append_escaped<EscapeNonAscii>(out_, current.key_at(index));
        out_.put(':');
        out_.put(' ');
        write_item(current[index], depth + 1U);
      }
      newline_indent(depth);
    } else {
      for (std::size_t index = 0; index < count; ++index) {
        if (index != 0U) {
          out_.put(',');
        }
        append_escaped<EscapeNonAscii>(out_, current.key_at(index));
        out_.put(':');
        write_item(current[index], depth + 1U);
      }
    }
    out_.put('}');
  }

  REFLECT_SERIALIZER_NOINLINE void write_object_sorted(
      const engine::value& current, std::size_t depth, std::size_t count) {
    struct keyed_member {
      std::string_view key;
      std::size_t index;
    };
    std::vector<keyed_member> ordered;
    ordered.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
      ordered.push_back(keyed_member{current.key_at(index), index});
    }
    if (count > 1U) {
      std::stable_sort(ordered.begin(), ordered.end(),
                       [](const keyed_member& left,
                          const keyed_member& right) {
                         return left.key < right.key;
                       });
    }
    for (std::size_t position = 0; position < count; ++position) {
      if (position != 0U) {
        out_.put(',');
      }
      if constexpr (Pretty) {
        newline_indent(depth + 1U);
      }
      append_escaped<EscapeNonAscii>(out_, ordered[position].key);
      out_.put(':');
      if constexpr (Pretty) {
        out_.put(' ');
      }
      write_item(current[ordered[position].index], depth + 1U);
    }
    if constexpr (Pretty) {
      newline_indent(depth);
    }
    out_.put('}');
  }

  output_buffer out_;
  std::size_t indent_;
  bool sort_keys_;
};

template <bool Pretty, bool EscapeNonAscii>
void stringify_value_into(std::string& out, const engine::value& root,
                          const write_options& options) {
  serializer<Pretty, EscapeNonAscii> writer{out, options};
  writer.write(root);
  writer.terminate(options.trailing_newline);
}

void stringify_into(std::string& out, const engine::value& root,
                    const write_options& options) {
  if (options.pretty) {
    if (options.escape_non_ascii) {
      stringify_value_into<true, true>(out, root, options);
    } else {
      stringify_value_into<true, false>(out, root, options);
    }
  } else if (options.escape_non_ascii) {
    stringify_value_into<false, true>(out, root, options);
  } else {
    stringify_value_into<false, false>(out, root, options);
  }
}

}  // namespace reflect::json::detail

export namespace reflect::json {

std::string stringify(const engine::document& doc,
                      const write_options& options = {}) {
  std::string out;
  out.reserve(doc.node_count() * std::size_t{12} + std::size_t{64});
  detail::stringify_into(out, doc.root(), options);
  return out;
}

std::string stringify(const engine::value& root,
                      const write_options& options = {}) {
  std::string out;
  out.reserve(std::size_t{32});
  detail::stringify_into(out, root, options);
  return out;
}

void stringify_to(std::string& out, const engine::document& doc,
                  const write_options& options = {}) {
  out.clear();
  out.reserve(doc.node_count() * std::size_t{12} + std::size_t{64});
  detail::stringify_into(out, doc.root(), options);
}

void stringify_to(std::string& out, const engine::value& root,
                  const write_options& options = {}) {
  out.clear();
  out.reserve(std::size_t{32});
  detail::stringify_into(out, root, options);
}

}  // namespace reflect::json
