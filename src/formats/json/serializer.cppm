module;

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <limits>
#include <map>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.json.serializer;

import reflect.engine;
import reflect.engine.reflection;
import reflect.simd;
import reflect.json.float_format;
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.runtime;
#endif

export namespace reflect::json {

struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;
  bool escape_non_ascii = false;
  bool trailing_newline = false;
};

// Upper bound for pretty-printing indentation per depth level. Larger values
// are rejected before serialization so indentation arithmetic cannot wrap.
inline constexpr std::size_t max_pretty_indent = 65536U;

// Validate write options before calling a throwing serializer or opening a
// file. Returns out_of_range with zero location on oversized pretty indent,
// matching the error returned by try_stringify and the bound enforced by
// stringify/stringify_to; succeeds for all other combinations, and ignores
// indent when pretty is false.
inline engine::result<void> validate_write_options(
    const write_options& options) {
  if (options.pretty && options.indent > max_pretty_indent) {
    return std::unexpected<engine::error>{
        engine::error{0,
                      "write_options::indent exceeds maximum supported value",
                      engine::error_code::out_of_range, 0, 0, {}}};
  }
  return engine::result<void>{};
}

}  // namespace reflect::json

namespace reflect::json::detail {

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_SERIALIZER_INLINE inline __attribute__((always_inline))
#define REFLECT_SERIALIZER_NOINLINE \
  __attribute__((noinline, aligned(64)))
#if defined(__GNUC__) && !defined(__clang__)
#define REFLECT_SERIALIZER_FLATTEN __attribute__((flatten))
#else
#define REFLECT_SERIALIZER_FLATTEN
#endif
// C++26 compilers may zero-fill automatic variables that contain
// uninitialized bytes. The output buffer writes bytes through its cursor
// before flushing only the written range, so it never reads uninitialized
// storage; opting out avoids clearing the full buffer on every call.
#define REFLECT_SERIALIZER_UNINITIALIZED __attribute__((uninitialized))
#else
#define REFLECT_SERIALIZER_INLINE inline
#define REFLECT_SERIALIZER_NOINLINE
#define REFLECT_SERIALIZER_FLATTEN
#define REFLECT_SERIALIZER_UNINITIALIZED
#endif

inline constexpr char hex_digits[] = "0123456789abcdef";

// Returns a mask with bit 7 set in every byte of a word that must be
// escaped: control bytes (< 0x20), '"' or '\\'. Bits are only used to locate
// the first byte. Widths below 64 bits operate on the low bytes of the word.
template <class Word>
REFLECT_SERIALIZER_INLINE Word escape_mask_word(Word word) noexcept {
  constexpr Word high_bits = static_cast<Word>(0x8080808080808080ULL);
  constexpr Word low_bits = static_cast<Word>(0x0101010101010101ULL);
  constexpr Word space_bytes = static_cast<Word>(0x2020202020202020ULL);
  constexpr Word quote_bytes = static_cast<Word>(0x2222222222222222ULL);
  constexpr Word backslash_bytes = static_cast<Word>(0x5C5C5C5C5C5C5C5CULL);

  const Word control = (word - space_bytes) & ~word & high_bits;
  const Word quoted = word ^ quote_bytes;
  const Word quote = (quoted - low_bits) & ~quoted & high_bits;
  const Word slashed = word ^ backslash_bytes;
  const Word backslash = (slashed - low_bits) & ~slashed & high_bits;
  return static_cast<Word>(control | quote | backslash);
}

inline std::uint64_t escape_mask(std::uint64_t word) noexcept {
  return escape_mask_word(word);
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

// Writes `count` space bytes. Short runs use overlapping stores so the
// common indentation path avoids a library memset call.
REFLECT_SERIALIZER_INLINE void fill_spaces(char* destination,
                                           std::size_t count) noexcept {
  constexpr std::uint64_t space_word = 0x2020202020202020ULL;
  if (count > 16U) {
    std::size_t pos = 0;
    while (count - pos >= 8U) {
      std::memcpy(destination + pos, &space_word, sizeof(space_word));
      pos += 8U;
    }
    if (pos < count) {
      std::memcpy(destination + count - 8U, &space_word, sizeof(space_word));
    }
    return;
  }
  if (count >= 8U) {
    constexpr std::uint64_t spaces = 0x2020202020202020ULL;
    std::memcpy(destination, &spaces, sizeof(spaces));
    if (count > 8U) {
      std::memcpy(destination + count - 8U, &spaces, sizeof(spaces));
    }
    return;
  }
  if (count >= 4U) {
    constexpr std::uint32_t spaces = 0x20202020U;
    std::memcpy(destination, &spaces, sizeof(spaces));
    if (count > 4U) {
      std::memcpy(destination + count - 4U, &spaces, sizeof(spaces));
    }
    return;
  }
  if (count >= 2U) {
    constexpr std::uint16_t spaces = 0x2020U;
    std::memcpy(destination, &spaces, sizeof(spaces));
    if (count == 3U) {
      destination[2] = ' ';
    }
    return;
  }
  if (count == 1U) {
    destination[0] = ' ';
  }
}

// Returns true when [data, data + size) intersects the retained allocation of
// `out`, including capacity beyond `out.size()`. Empty outputs can retain the
// allocation their views came from after clear() or resize().
inline bool overlaps_string_storage(const std::string& out, const char* data,
                                    std::size_t size) noexcept {
  if (size == 0U) {
    return false;
  }
  const auto out_begin = reinterpret_cast<std::uintptr_t>(out.data());
  const auto data_begin = reinterpret_cast<std::uintptr_t>(data);
  if (data_begin >= out_begin) {
    return data_begin - out_begin < out.capacity();
  }
  return out_begin - data_begin < size;
}

// Small stack buffer that batches output into the target std::string. This
// keeps per-token writes cheap and preserves stringify_to buffer reuse.
class output_buffer {
 public:
  static constexpr std::size_t kCapacity = 16384;

  REFLECT_SERIALIZER_INLINE explicit output_buffer(std::string& target) noexcept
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
      fill_spaces(cursor_, chunk);
      cursor_ += chunk;
      count -= chunk;
    }
  }

  // Writes an optional comma, a newline, and `count` indentation spaces in
  // one reserved append when they fit in the internal buffer.
  REFLECT_SERIALIZER_INLINE void put_separator_indent(std::size_t count,
                                                       bool comma) {
    const std::size_t prefix = comma ? 2U : 1U;
    if (count > kCapacity - prefix) {
      if (comma) {
        put(',');
      }
      put('\n');
      put_spaces(count);
      return;
    }
    const std::size_t required = count + prefix;
    std::size_t available = static_cast<std::size_t>(limit_ - cursor_);
    if (required > available) {
      flush();
      available = kCapacity;
    }
    if (required > available) {
      if (comma) {
        put(',');
      }
      put('\n');
      put_spaces(count);
      return;
    }
    char* const start = cursor_;
    char* cursor = start;
    if (comma) {
      *cursor++ = ',';
    }
    *cursor++ = '\n';
    fill_spaces(cursor, count);
    cursor_ = start + required;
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

  // Flushes pending bytes and appends a quoted clean string directly to the
  // target. Returns false when `data` overlaps the target's retained storage
  // so the caller can stage through a temporary buffer; otherwise the copy is
  // direct.
  bool write_quoted_clean_direct(const char* data, std::size_t size) {
    if (overlaps_string_storage(target_, data, size)) {
      return false;
    }
    flush();
    target_.reserve(target_.size() + size + 2U);
    target_.push_back('"');
    target_.append(data, size);
    target_.push_back('"');
    return true;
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

struct escape_pair {
  char first;
  char second;
};

inline constexpr std::array<escape_pair, 256> make_escape_pairs() noexcept {
  std::array<escape_pair, 256> table{};
  table[0x22] = escape_pair{'\\', '"'};
  table[0x5C] = escape_pair{'\\', '\\'};
  table[0x08] = escape_pair{'\\', 'b'};
  table[0x0C] = escape_pair{'\\', 'f'};
  table[0x0A] = escape_pair{'\\', 'n'};
  table[0x0D] = escape_pair{'\\', 'r'};
  table[0x09] = escape_pair{'\\', 't'};
  return table;
}

inline constexpr std::array<escape_pair, 256> escape_pairs =
    make_escape_pairs();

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
  const escape_pair pair = escape_pairs[byte];
  if (pair.first != '\0') {
    out.put(pair.first);
    out.put(pair.second);
    return;
  }
  if (byte < 0x20U) {
    put_unicode_escape(out, byte);
  } else {
    out.put(static_cast<char>(byte));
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

inline bool avx2_escape_enabled() noexcept {
  return reflect::simd::active_isa() == reflect::simd::isa::avx2;
}

// Writes one \XXXX escape at a caller-reserved position and returns the end.
REFLECT_SERIALIZER_INLINE char* write_unicode_escape_raw(
    char* destination, std::uint32_t unit) noexcept {
  destination[0] = '\\';
  destination[1] = 'u';
  destination[2] =
      hex_digits[static_cast<std::size_t>((unit >> 12U) & 0x0FU)];
  destination[3] =
      hex_digits[static_cast<std::size_t>((unit >> 8U) & 0x0FU)];
  destination[4] =
      hex_digits[static_cast<std::size_t>((unit >> 4U) & 0x0FU)];
  destination[5] = hex_digits[static_cast<std::size_t>(unit & 0x0FU)];
  return destination + 6U;
}

REFLECT_SERIALIZER_INLINE char* write_escaped_byte_raw(
    char* destination, unsigned char byte) noexcept {
  const escape_pair pair = escape_pairs[byte];
  if (pair.first != '\0') {
    destination[0] = pair.first;
    destination[1] = pair.second;
    return destination + 2U;
  }
  if (byte < 0x20U) {
    return write_unicode_escape_raw(destination, byte);
  }
  destination[0] = static_cast<char>(byte);
  return destination + 1U;
}

inline constexpr std::size_t kEscapeBlockSize = 64U;
// Block classification is used for escaped strings and keys at least this
// long; shorter inputs stay on the scalar SWAR loop.
inline constexpr std::size_t kEscapeBlockThreshold = 64U;
// Upper bound on escaped output for one 64-byte input block: six bytes per
// byte plus the extra cost of a UTF-8 scalar straddling the block boundary.
inline constexpr std::size_t kEscapeBlockExpansion = 64U * 6U + 12U;

// Emits one classified block whose special bytes are in `special`. The caller
// has already flushed the clean prefix up to `run` and reserved
// kEscapeBlockExpansion bytes at `cursor`.
template <bool EscapeNonAscii>
REFLECT_SERIALIZER_INLINE char* emit_escaped_block(
    const char* data, std::string_view text, std::size_t pos,
    std::size_t block_end, std::uint64_t special, std::size_t& run,
    char* cursor) noexcept {
  while (special != 0U) {
    const std::size_t bit =
        static_cast<std::size_t>(std::countr_zero(special));
    special &= special - 1U;
    const std::size_t hit = pos + bit;
    if constexpr (EscapeNonAscii) {
      if (hit < run) {
        continue;
      }
    }
    if (hit > run) {
      copy_bytes(cursor, data + run, hit - run);
      cursor += hit - run;
    }
    const unsigned char byte = static_cast<unsigned char>(data[hit]);
    if constexpr (!EscapeNonAscii) {
      cursor = write_escaped_byte_raw(cursor, byte);
      run = hit + 1U;
    } else if (byte < 0x80U) {
      cursor = write_escaped_byte_raw(cursor, byte);
      run = hit + 1U;
    } else {
      std::size_t length = 0;
      const std::uint32_t codepoint = decode_utf8(text, hit, length);
      if (codepoint == 0U) {
        cursor = write_unicode_escape_raw(cursor, byte);
        run = hit + 1U;
      } else if (codepoint <= 0xFFFFU) {
        cursor = write_unicode_escape_raw(cursor, codepoint);
        run = hit + length;
      } else {
        const std::uint32_t adjusted = codepoint - 0x10000U;
        cursor =
            write_unicode_escape_raw(cursor, 0xD800U + (adjusted >> 10U));
        cursor = write_unicode_escape_raw(
            cursor, 0xDC00U + (adjusted & 0x3FFU));
        run = hit + length;
      }
    }
  }
  if (run < block_end) {
    copy_bytes(cursor, data + run, block_end - run);
    cursor += block_end - run;
    run = block_end;
  }
  return cursor;
}

// Escaped strings long enough to amortize runtime-dispatched block
// classification use block masks to locate escape and non-ASCII positions,
// then emit clean runs and escapes into reserved output space. Short and
// clean strings stay on the scalar and scan fast paths.
template <bool EscapeNonAscii>
REFLECT_SERIALIZER_NOINLINE void append_escaped_blocks_slow(
    output_buffer& out, std::string_view text) {
  out.put('"');
  const char* const data = text.data();
  const std::size_t size = text.size();
  std::size_t run = 0;
  std::size_t pos = 0;
  while (size - pos >= kEscapeBlockSize) {
    const std::uint64_t special =
        reflect::simd::escape_block_mask(data + pos, EscapeNonAscii);
    if (special == 0U) {
      pos += kEscapeBlockSize;
      continue;
    }
    const std::size_t block_end = pos + kEscapeBlockSize;
    const std::size_t first_hit =
        pos + static_cast<std::size_t>(std::countr_zero(special));
    if (first_hit > run) {
      out.write_bytes(data + run, first_hit - run);
      run = first_hit;
    }
    char* cursor = out.reserve_head(kEscapeBlockExpansion);
    cursor = emit_escaped_block<EscapeNonAscii>(data, text, pos, block_end,
                                                special, run, cursor);
    out.commit(cursor);
    pos = run;
  }
  if constexpr (!EscapeNonAscii) {
    while (size - pos >= 8U) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(data + pos);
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
  } else {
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
  }
  if (run < size) {
    out.write_bytes(data + run, size - run);
  }
  out.put('"');
}

REFLECT_SERIALIZER_INLINE void write_quoted_clean(output_buffer& out,
                                                  const char* data,
                                                  std::size_t size) {
  if (size >= 512U) {
    if (out.write_quoted_clean_direct(data, size)) {
      return;
    }
    // The direct path rejected input aliasing the target's retained storage.
    // Copy it before emitting anything so pending flushes cannot invalidate
    // or overwrite the source bytes.
    const std::string staged(data, size);
    out.put('"');
    out.write_bytes(staged.data(), staged.size());
    out.put('"');
    return;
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

REFLECT_SERIALIZER_NOINLINE void append_escaped_plain_slow(
    output_buffer& out, std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size < kEscapeBlockSize) {
    char* cursor = out.reserve_head(kEscapeBlockExpansion);
    *cursor++ = '"';
    std::size_t run = 0;
    std::size_t pos = 0;
    while (size - pos >= 8U) {
      const std::uint64_t word =
          reflect::simd::detail::load_u64_le(data + pos);
      std::uint64_t special = escape_mask(word);
      while (special != 0U) {
        const std::size_t bit =
            static_cast<std::size_t>(std::countr_zero(special));
        special &= special - 1U;
        const std::size_t hit = pos + (bit >> 3);
        if (hit > run) {
          copy_bytes(cursor, data + run, hit - run);
          cursor += hit - run;
        }
        cursor = write_escaped_byte_raw(
            cursor, static_cast<unsigned char>(data[hit]));
        run = hit + 1U;
      }
      pos += 8U;
    }
    while (pos < size) {
      const unsigned char byte = static_cast<unsigned char>(data[pos]);
      if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
        if (pos > run) {
          copy_bytes(cursor, data + run, pos - run);
          cursor += pos - run;
        }
        cursor = write_escaped_byte_raw(cursor, byte);
        run = pos + 1U;
      }
      ++pos;
    }
    if (run < size) {
      copy_bytes(cursor, data + run, size - run);
      cursor += size - run;
    }
    *cursor++ = '"';
    out.commit(cursor);
    return;
  }
  out.put('"');
  std::size_t run = 0;
  std::size_t pos = 0;
  while (size - pos >= 8U) {
    const std::uint64_t word =
        reflect::simd::detail::load_u64_le(data + pos);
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

REFLECT_SERIALIZER_INLINE void copy_short_bytes(char* destination,
                                                const char* source,
                                                std::size_t length) noexcept {
  if (length >= 4U) {
    std::memcpy(destination, source, 4U);
    if (length > 4U) {
      std::memcpy(destination + length - 4U, source + length - 4U, 4U);
    }
  } else if (length >= 2U) {
    std::memcpy(destination, source, 2U);
    if (length == 3U) {
      destination[2] = source[2];
    }
  } else if (length == 1U) {
    destination[0] = source[0];
  }
}

// Tests a string of at most eight bytes for characters that need escaping,
// using overlapping fixed-width loads so no byte outside the string is read.
// The two overlapping windows are packed into one word and checked together.
REFLECT_SERIALIZER_INLINE bool short_has_escape(const char* data,
                                                std::size_t size) noexcept {
  if (size >= 4U) {
    std::uint32_t head = 0;
    std::uint32_t tail = 0;
    std::memcpy(&head, data, 4U);
    std::memcpy(&tail, data + size - 4U, 4U);
    const std::uint64_t word =
        (static_cast<std::uint64_t>(tail) << 32U) | head;
    return escape_mask_word(word) != 0U;
  }
  if (size >= 2U) {
    std::uint16_t head = 0;
    std::uint16_t tail = 0;
    std::memcpy(&head, data, 2U);
    std::memcpy(&tail, data + size - 2U, 2U);
    const std::uint32_t word =
        (static_cast<std::uint32_t>(tail) << 16U) | head;
    return escape_mask_word(word) != 0U;
  }
  if (size == 1U) {
    const unsigned char byte = static_cast<unsigned char>(data[0]);
    return byte < 0x20U || byte == 0x22U || byte == 0x5CU;
  }
  return false;
}

// Tests a string of nine to sixteen bytes using two overlapping 8-byte loads.
REFLECT_SERIALIZER_INLINE bool medium_has_escape(const char* data,
                                                  std::size_t size) noexcept {
  std::uint64_t head = 0;
  std::uint64_t tail = 0;
  std::memcpy(&head, data, 8U);
  std::memcpy(&tail, data + size - 8U, 8U);
  return (escape_mask(head) | escape_mask(tail)) != 0U;
}

// Tests a string of seventeen to thirty-two bytes using in-bounds overlapping
// head and tail 16-byte windows.
REFLECT_SERIALIZER_INLINE bool medium32_has_escape(
    const char* data, std::size_t size) noexcept {
  std::uint64_t words[4] = {};
  std::memcpy(&words[0], data, 8U);
  std::memcpy(&words[1], data + 8U, 8U);
  std::memcpy(&words[2], data + size - 16U, 8U);
  std::memcpy(&words[3], data + size - 8U, 8U);
  return (escape_mask(words[0]) | escape_mask(words[1]) |
          escape_mask(words[2]) | escape_mask(words[3])) != 0U;
}

// Returns true when `text` needs no escaping under default options.
REFLECT_SERIALIZER_INLINE bool plain_text_is_clean(const char* data,
                                                   std::size_t size) noexcept {
  if (size <= 8U) {
    return !short_has_escape(data, size);
  }
  if (size <= 16U) {
    return !medium_has_escape(data, size);
  }
  if (size <= 32U) {
    return !medium32_has_escape(data, size);
  }
  std::size_t pos = 0;
  while (size - pos >= 16U) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::memcpy(&first, data + pos, 8U);
    std::memcpy(&second, data + pos + 8U, 8U);
    if ((escape_mask(first) | escape_mask(second)) != 0U) {
      return false;
    }
    pos += 16U;
  }
  if (size - pos >= 8U) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + pos, 8U);
    if (escape_mask(word) != 0U) {
      return false;
    }
    pos += 8U;
  }
  return pos == size || !short_has_escape(data + pos, size - pos);
}

// Returns true when `text` is already valid escaped JSON content under
// escape_non_ascii: every byte is in 0x20..0x7F and not quote or backslash.
REFLECT_SERIALIZER_INLINE bool ascii_text_is_clean(const char* data,
                                                   std::size_t size) noexcept {
  constexpr std::uint64_t high_bits = 0x8080808080808080ULL;
  if (size == 0U) {
    return true;
  }
  if (size <= 8U) {
    if (size >= 4U) {
      std::uint32_t head = 0;
      std::uint32_t tail = 0;
      std::memcpy(&head, data, 4U);
      std::memcpy(&tail, data + size - 4U, 4U);
      const std::uint64_t word =
          (static_cast<std::uint64_t>(tail) << 32U) | head;
      return (static_cast<std::uint64_t>(escape_mask_word(word)) |
              (word & high_bits)) == 0U;
    }
    if (size >= 2U) {
      std::uint16_t head = 0;
      std::uint16_t tail = 0;
      std::memcpy(&head, data, 2U);
      std::memcpy(&tail, data + size - 2U, 2U);
      const std::uint32_t word =
          (static_cast<std::uint32_t>(tail) << 16U) | head;
      return (static_cast<std::uint32_t>(escape_mask_word(word)) |
              (word & static_cast<std::uint32_t>(high_bits))) == 0U;
    }
    const unsigned char byte = static_cast<unsigned char>(data[0]);
    return byte >= 0x20U && byte < 0x80U && byte != 0x22U && byte != 0x5CU;
  }
  if (size <= 16U) {
    std::uint64_t head = 0;
    std::uint64_t tail = 0;
    std::memcpy(&head, data, 8U);
    std::memcpy(&tail, data + size - 8U, 8U);
    return (escape_mask(head) | escape_mask(tail) |
            ((head | tail) & high_bits)) == 0U;
  }
  if (size <= 32U) {
    std::uint64_t words[4] = {};
    std::memcpy(&words[0], data, 8U);
    std::memcpy(&words[1], data + 8U, 8U);
    std::memcpy(&words[2], data + size - 16U, 8U);
    std::memcpy(&words[3], data + size - 8U, 8U);
    return (escape_mask(words[0]) | escape_mask(words[1]) |
            escape_mask(words[2]) | escape_mask(words[3]) |
            ((words[0] | words[1] | words[2] | words[3]) & high_bits)) == 0U;
  }
  std::size_t pos = 0;
  while (size - pos >= 16U) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::memcpy(&first, data + pos, 8U);
    std::memcpy(&second, data + pos + 8U, 8U);
    if ((escape_mask(first) | escape_mask(second) |
         ((first | second) & high_bits)) != 0U) {
      return false;
    }
    pos += 16U;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte >= 0x80U || byte == 0x22U || byte == 0x5CU) {
      return false;
    }
    ++pos;
  }
  return true;
}

REFLECT_SERIALIZER_INLINE void write_quoted_short(output_buffer& out,
                                                  const char* data,
                                                  std::size_t size) {
  char* const start = out.reserve_head(size + 2U);
  start[0] = '"';
  copy_short_bytes(start + 1U, data, size);
  start[size + 1U] = '"';
  out.commit(start + size + 2U);
}

REFLECT_SERIALIZER_NOINLINE void append_escaped_plain_wide(
    output_buffer& out, std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size >= 32U && avx2_escape_enabled()) {
    const std::size_t stop = reflect::simd::scan_escape_run(text, 0, false);
    if (stop == size) {
      write_quoted_clean(out, data, size);
      return;
    }
    if (size >= kEscapeBlockThreshold) {
      append_escaped_blocks_slow<false>(out, text);
    } else {
      append_escaped_plain_slow(out, text);
    }
    return;
  }
  std::size_t pos = 0;
  while (size - pos >= 16U) {
    std::uint64_t first = 0;
    std::uint64_t second = 0;
    std::memcpy(&first, data + pos, sizeof(first));
    std::memcpy(&second, data + pos + 8U, sizeof(second));
    if ((escape_mask(first) | escape_mask(second)) != 0U) {
      if (size >= kEscapeBlockThreshold && avx2_escape_enabled()) {
        append_escaped_blocks_slow<false>(out, text);
      } else {
        append_escaped_plain_slow(out, text);
      }
      return;
    }
    pos += 16U;
  }
  while (size - pos >= 8U) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + pos, sizeof(word));
    if (escape_mask(word) != 0U) {
      if (size >= kEscapeBlockThreshold && avx2_escape_enabled()) {
        append_escaped_blocks_slow<false>(out, text);
      } else {
        append_escaped_plain_slow(out, text);
      }
      return;
    }
    pos += 8U;
  }
  if (pos < size && short_has_escape(data + pos, size - pos)) {
    if (size >= kEscapeBlockThreshold && avx2_escape_enabled()) {
      append_escaped_blocks_slow<false>(out, text);
    } else {
      append_escaped_plain_slow(out, text);
    }
    return;
  }
  write_quoted_clean(out, data, size);
}

REFLECT_SERIALIZER_INLINE void append_escaped_plain(output_buffer& out,
                                                    std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size <= 8U) {
    if (short_has_escape(data, size)) {
      append_escaped_plain_slow(out, text);
      return;
    }
    write_quoted_short(out, data, size);
    return;
  }
  if (size <= 16U) {
    if (medium_has_escape(data, size)) {
      append_escaped_plain_slow(out, text);
      return;
    }
    write_quoted_clean(out, data, size);
    return;
  }
  if (size <= 32U) {
    if (medium32_has_escape(data, size)) {
      append_escaped_plain_slow(out, text);
      return;
    }
    write_quoted_clean(out, data, size);
    return;
  }
  if (size <= 64U && plain_text_is_clean(data, size)) {
    write_quoted_clean(out, data, size);
    return;
  }
  append_escaped_plain_wide(out, text);
}

REFLECT_SERIALIZER_NOINLINE void append_escaped_ascii_only_slow(
    output_buffer& out, std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size < kEscapeBlockSize) {
    char* cursor = out.reserve_head(kEscapeBlockExpansion);
    *cursor++ = '"';
    std::size_t run = 0;
    std::size_t pos = 0;
    while (pos < size) {
      const unsigned char byte = static_cast<unsigned char>(data[pos]);
      if (byte < 0x80U) {
        if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
          if (pos > run) {
            copy_bytes(cursor, data + run, pos - run);
            cursor += pos - run;
          }
          cursor = write_escaped_byte_raw(cursor, byte);
          run = pos + 1U;
        }
        ++pos;
        continue;
      }
      std::size_t length = 0;
      const std::uint32_t codepoint = decode_utf8(text, pos, length);
      if (pos > run) {
        copy_bytes(cursor, data + run, pos - run);
        cursor += pos - run;
      }
      if (codepoint == 0U) {
        cursor = write_unicode_escape_raw(cursor, byte);
        ++pos;
        run = pos;
        continue;
      }
      if (codepoint <= 0xFFFFU) {
        cursor = write_unicode_escape_raw(cursor, codepoint);
      } else {
        const std::uint32_t adjusted = codepoint - 0x10000U;
        cursor =
            write_unicode_escape_raw(cursor, 0xD800U + (adjusted >> 10U));
        cursor = write_unicode_escape_raw(
            cursor, 0xDC00U + (adjusted & 0x3FFU));
      }
      pos += length;
      run = pos;
    }
    if (run < size) {
      copy_bytes(cursor, data + run, size - run);
      cursor += size - run;
    }
    *cursor++ = '"';
    out.commit(cursor);
    return;
  }
  out.put('"');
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

inline void append_escaped_ascii_only(output_buffer& out,
                                      std::string_view text) {
  const char* const data = text.data();
  const std::size_t size = text.size();
  if (size >= 32U && avx2_escape_enabled()) {
    if (reflect::simd::scan_plain_run(text, 0) == size) {
      write_quoted_clean(out, data, size);
      return;
    }
    if (size >= kEscapeBlockThreshold) {
      append_escaped_blocks_slow<true>(out, text);
      return;
    }
    append_escaped_ascii_only_slow(out, text);
    return;
  }
  if (ascii_text_is_clean(data, size)) {
    write_quoted_clean(out, data, size);
    return;
  }
  append_escaped_ascii_only_slow(out, text);
}

template <bool EscapeNonAscii>
REFLECT_SERIALIZER_INLINE void append_escaped_key(output_buffer& out,
                                                  std::string_view text) {
  if constexpr (!EscapeNonAscii) {
    const char* const data = text.data();
    const std::size_t size = text.size();
    if (size <= 16U) {
      const bool clean = size <= 8U ? !short_has_escape(data, size)
                                    : !medium_has_escape(data, size);
      if (clean) {
        char* const start = out.reserve_head(size + 3U);
        start[0] = '"';
        copy_bytes(start + 1U, data, size);
        start[size + 1U] = '"';
        start[size + 2U] = ':';
        out.commit(start + size + 3U);
        return;
      }
      append_escaped_plain_slow(out, text);
      out.put(':');
      return;
    }
    append_escaped_plain(out, text);
  } else {
    const char* const data = text.data();
    const std::size_t size = text.size();
    if (size <= 16U && ascii_text_is_clean(data, size)) {
      char* const start = out.reserve_head(size + 3U);
      start[0] = '"';
      copy_bytes(start + 1U, data, size);
      start[size + 1U] = '"';
      start[size + 2U] = ':';
      out.commit(start + size + 3U);
      return;
    }
    append_escaped_ascii_only(out, text);
  }
  out.put(':');
}

template <bool EscapeNonAscii>
REFLECT_SERIALIZER_INLINE void append_escaped_key_pretty(
    output_buffer& out, std::string_view text) {
  if constexpr (!EscapeNonAscii) {
    const char* const data = text.data();
    const std::size_t size = text.size();
    if (size <= 16U) {
      const bool clean = size <= 8U ? !short_has_escape(data, size)
                                    : !medium_has_escape(data, size);
      if (clean) {
        char* const start = out.reserve_head(size + 4U);
        start[0] = '"';
        copy_bytes(start + 1U, data, size);
        start[size + 1U] = '"';
        start[size + 2U] = ':';
        start[size + 3U] = ' ';
        out.commit(start + size + 4U);
        return;
      }
      append_escaped_plain_slow(out, text);
      out.write_bytes(": ", 2U);
      return;
    }
    append_escaped_plain(out, text);
  } else {
    const char* const data = text.data();
    const std::size_t size = text.size();
    if (size <= 16U && ascii_text_is_clean(data, size)) {
      char* const start = out.reserve_head(size + 4U);
      start[0] = '"';
      copy_bytes(start + 1U, data, size);
      start[size + 1U] = '"';
      start[size + 2U] = ':';
      start[size + 3U] = ' ';
      out.commit(start + size + 4U);
      return;
    }
    append_escaped_ascii_only(out, text);
  }
  out.write_bytes(": ", 2U);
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

inline constexpr char digit_pairs[] =
    "0001020304050607080910111213141516171819"
    "2021222324252627282930313233343536373839"
    "4041424344454647484950515253545556575859"
    "6061626364656667686970717273747576777879"
    "8081828384858687888990919293949596979899";

inline constexpr std::uint64_t decimal_powers[] = {
    1ULL,
    10ULL,
    100ULL,
    1000ULL,
    10000ULL,
    100000ULL,
    1000000ULL,
    10000000ULL,
    100000000ULL,
    1000000000ULL,
    10000000000ULL,
    100000000000ULL,
    1000000000000ULL,
    10000000000000ULL,
    100000000000000ULL,
    1000000000000000ULL,
    10000000000000000ULL,
    100000000000000000ULL,
    1000000000000000000ULL,
    10000000000000000000ULL,
};

// Returns the number of decimal digits in a non-negative integer.
REFLECT_SERIALIZER_INLINE std::size_t decimal_digits(
    std::uint64_t value) noexcept {
  if (value < 10ULL) {
    return 1U;
  }
  const std::uint32_t bits =
      static_cast<std::uint32_t>(std::bit_width(value));
  std::size_t digits =
      static_cast<std::size_t>((bits * 1233U) >> 12U) + 1U;
  digits -= static_cast<std::size_t>(value < decimal_powers[digits - 1U]);
  return digits;
}

inline char* write_uint32_padded4(char* buffer,
                                  std::uint32_t value) noexcept {
  const std::uint32_t high = (value / 100U) * 2U;
  const std::uint32_t low = (value % 100U) * 2U;
  buffer[0] = digit_pairs[high];
  buffer[1] = digit_pairs[high + 1U];
  buffer[2] = digit_pairs[low];
  buffer[3] = digit_pairs[low + 1U];
  return buffer + 4;
}

// Writes one to four decimal digits in forward order without recursion.
inline char* write_uint32_le4(
    char* buffer, std::uint32_t value) noexcept {
  if (value >= 100U) {
    const std::uint32_t high = value / 100U;
    const std::uint32_t low = value % 100U;
    if (high >= 10U) {
      const std::uint32_t pair = high * 2U;
      buffer[0] = digit_pairs[pair];
      buffer[1] = digit_pairs[pair + 1U];
      buffer += 2;
    } else {
      *buffer++ = static_cast<char>('0' + high);
    }
    const std::uint32_t low_pair = low * 2U;
    buffer[0] = digit_pairs[low_pair];
    buffer[1] = digit_pairs[low_pair + 1U];
    return buffer + 2;
  }
  if (value >= 10U) {
    const std::uint32_t pair = value * 2U;
    buffer[0] = digit_pairs[pair];
    buffer[1] = digit_pairs[pair + 1U];
    return buffer + 2;
  }
  *buffer++ = static_cast<char>('0' + value);
  return buffer;
}

inline char* write_uint32(
    char* buffer, std::uint32_t value) noexcept {
  if (value < 10000U) {
    return write_uint32_le4(buffer, value);
  }
  if (value < 100000000U) {
    const std::uint32_t high = value / 10000U;
    const std::uint32_t low = value % 10000U;
    buffer = write_uint32_le4(buffer, high);
    return write_uint32_padded4(buffer, low);
  }
  const std::uint32_t top = value / 100000000U;
  const std::uint32_t rest = value % 100000000U;
  buffer = write_uint32_le4(buffer, top);
  buffer = write_uint32_padded4(buffer, rest / 10000U);
  return write_uint32_padded4(buffer, rest % 10000U);
}

inline char* write_uint32_padded8(
    char* buffer, std::uint32_t value) noexcept {
  buffer = write_uint32_padded4(buffer, value / 10000U);
  return write_uint32_padded4(buffer, value % 10000U);
}

inline char* write_uint64(
    char* buffer, std::uint64_t value) noexcept {
  constexpr std::uint64_t base = 100000000ULL;
  if (value < base) {
    return write_uint32(buffer, static_cast<std::uint32_t>(value));
  }
  const std::uint64_t high = value / base;
  const std::uint32_t low =
      static_cast<std::uint32_t>(value - high * base);
  if (high < base) {
    buffer = write_uint32(buffer, static_cast<std::uint32_t>(high));
    return write_uint32_padded8(buffer, low);
  }
  const std::uint64_t upper = high / base;
  const std::uint32_t middle = static_cast<std::uint32_t>(high - upper * base);
  buffer = write_uint32(buffer, static_cast<std::uint32_t>(upper));
  buffer = write_uint32_padded8(buffer, middle);
  return write_uint32_padded8(buffer, low);
}

REFLECT_SERIALIZER_INLINE void append_int64(output_buffer& out,
                                            std::int64_t number) {
  const bool negative = number < 0;
  std::uint64_t magnitude = negative
                                ? static_cast<std::uint64_t>(-(number + 1)) +
                                      1ULL
                                : static_cast<std::uint64_t>(number);
  const std::size_t length =
      decimal_digits(magnitude) + static_cast<std::size_t>(negative);
  char* const start = out.reserve_head(length);
  char* cursor = start + length;
  while (magnitude >= 100ULL) {
    const std::uint64_t quotient = magnitude / 100ULL;
    const std::uint32_t remainder =
        static_cast<std::uint32_t>(magnitude - quotient * 100ULL) * 2U;
    cursor -= 2;
    cursor[0] = digit_pairs[remainder];
    cursor[1] = digit_pairs[remainder + 1U];
    magnitude = quotient;
  }
  if (magnitude >= 10ULL) {
    const std::uint32_t pair = static_cast<std::uint32_t>(magnitude) * 2U;
    cursor -= 2;
    cursor[0] = digit_pairs[pair];
    cursor[1] = digit_pairs[pair + 1U];
  } else {
    *--cursor = static_cast<char>('0' + magnitude);
  }
  if (negative) {
    *--cursor = '-';
  }
  out.commit(start + length);
}

// Writes a signed unsigned integer in [0, 100000).
template <class Sink>
REFLECT_SERIALIZER_INLINE void append_small_integer(Sink& out, bool negative,
                                                    std::uint32_t value) {
  char* const start = out.reserve_head(8U);
  char* cursor = start;
  if (negative) {
    *cursor++ = '-';
  }
  cursor = write_uint32(cursor, value);
  out.commit(cursor);
}

// Writes a signed fixed decimal with two fractional digits, trimming a
// trailing fractional zero so the spelling stays shortest.
template <class Sink>
REFLECT_SERIALIZER_INLINE void append_hundredths(Sink& out, bool negative,
                                                 std::uint32_t hundredths) {
  char* const start = out.reserve_head(16U);
  char* cursor = start;
  if (negative) {
    *cursor++ = '-';
  }
  cursor = write_uint32(cursor, hundredths / 100U);
  const std::uint32_t fraction = hundredths % 100U;
  if (fraction != 0U) {
    *cursor++ = '.';
    if (fraction % 10U == 0U) {
      *cursor++ = static_cast<char>('0' + fraction / 10U);
    } else {
      const std::uint32_t pair = fraction * 2U;
      *cursor++ = digit_pairs[pair];
      *cursor++ = digit_pairs[pair + 1U];
    }
  }
  out.commit(cursor);
}

// Formats common small decimal values without the general shortest conversion
// routine. Every candidate is verified to round exactly to the input value,
// and the caller restricts the magnitude below 100000, where the fixed decimal
// spelling matches the one std::to_chars(general) chooses. Returns false when
// the general routine is required.
template <class Sink>
REFLECT_SERIALIZER_INLINE bool append_double_small(Sink& out, double number,
                                                   double magnitude) {
  const bool negative = std::signbit(number);
  if (magnitude < 0.005) {
    if (magnitude != 0.0) {
      return false;
    }
    append_small_integer(out, negative, 0U);
    return true;
  }
  const std::uint32_t truncated = static_cast<std::uint32_t>(magnitude);
  if (static_cast<double>(truncated) == magnitude) {
    append_small_integer(out, negative, truncated);
    return true;
  }
  const std::uint32_t hundredths =
      static_cast<std::uint32_t>(magnitude * 100.0 + 0.5);
  if (static_cast<double>(hundredths) / 100.0 != magnitude) {
    return false;
  }
  append_hundredths(out, negative, hundredths);
  return true;
}

template <class Sink>
REFLECT_SERIALIZER_INLINE bool append_float_small(Sink& out, float number,
                                                  float magnitude) {
  const bool negative = std::signbit(number);
  if (magnitude < 0.005F) {
    if (magnitude != 0.0F) {
      return false;
    }
    append_small_integer(out, negative, 0U);
    return true;
  }
  const std::uint32_t truncated = static_cast<std::uint32_t>(magnitude);
  if (static_cast<float>(truncated) == magnitude) {
    append_small_integer(out, negative, truncated);
    return true;
  }
  const std::uint32_t hundredths =
      static_cast<std::uint32_t>(magnitude * 100.0F + 0.5F);
  if (static_cast<float>(hundredths) / 100.0F != magnitude) {
    return false;
  }
  append_hundredths(out, negative, hundredths);
  return true;
}

// Fixed-capacity sink for formatting a single scalar value without staging
// through output_buffer. Scalar spellings need at most 32 bytes.
struct scalar_number_buffer {
  char* cursor;

  REFLECT_SERIALIZER_INLINE char* reserve_head(std::size_t) noexcept {
    return cursor;
  }

  REFLECT_SERIALIZER_INLINE void commit(char* position) noexcept {
    cursor = position;
  }
};

// Out-of-line general conversion keeps each serializer call site compact and
// gives the shortest formatter a single call site to inline its helpers into.
REFLECT_SERIALIZER_NOINLINE REFLECT_SERIALIZER_FLATTEN void append_double_full(
    output_buffer& out, double number) {
  char* const start = out.reserve_head(32U);
  char* const end = write_double_decimal(start, number);
  out.commit(end);
}

REFLECT_SERIALIZER_INLINE void append_double(output_buffer& out,
                                             double number) {
  const double magnitude = std::fabs(number);
  if (magnitude < 100000.0) {
    if (append_double_small(out, number, magnitude)) {
      return;
    }
  } else if (!(magnitude < std::numeric_limits<double>::infinity())) {
    out.write_bytes("null", 4U);
    return;
  }
  append_double_full(out, number);
}

REFLECT_SERIALIZER_INLINE REFLECT_SERIALIZER_FLATTEN void append_float(output_buffer& out, float number) {
  const float magnitude = std::fabs(number);
  if (magnitude < 100000.0F) {
    if (append_float_small(out, number, magnitude)) {
      return;
    }
  } else if (!(magnitude < std::numeric_limits<float>::infinity())) {
    out.write_bytes("null", 4U);
    return;
  }
  char* const start = out.reserve_head(32U);
  char* const end = write_float_decimal(start, number);
  out.commit(end);
}

// Direct scalar writers append into the destination string without constructing
// an output_buffer or typed serializer object for a single value. They emit
// exactly the same bytes as append_float/append_double.
REFLECT_SERIALIZER_NOINLINE REFLECT_SERIALIZER_FLATTEN void append_double_direct(
    std::string& out, double number) {
  REFLECT_SERIALIZER_UNINITIALIZED char buffer[32];
  scalar_number_buffer staged{buffer};
  const double magnitude = std::fabs(number);
  if (magnitude < 100000.0) {
    if (append_double_small(staged, number, magnitude)) {
      out.append(buffer, static_cast<std::size_t>(staged.cursor - buffer));
      return;
    }
  } else if (!(magnitude < std::numeric_limits<double>::infinity())) {
    out.append("null", 4U);
    return;
  }
  char* const end = write_double_decimal(buffer, number);
  out.append(buffer, static_cast<std::size_t>(end - buffer));
}

REFLECT_SERIALIZER_NOINLINE REFLECT_SERIALIZER_FLATTEN void append_float_direct(
    std::string& out, float number) {
  REFLECT_SERIALIZER_UNINITIALIZED char buffer[32];
  scalar_number_buffer staged{buffer};
  const float magnitude = std::fabs(number);
  if (magnitude < 100000.0F) {
    if (append_float_small(staged, number, magnitude)) {
      out.append(buffer, static_cast<std::size_t>(staged.cursor - buffer));
      return;
    }
  } else if (!(magnitude < std::numeric_limits<float>::infinity())) {
    out.append("null", 4U);
    return;
  }
  char* const end = write_float_decimal(buffer, number);
  out.append(buffer, static_cast<std::size_t>(end - buffer));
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
  using access = engine::detail::value_access;

  struct keyed_member {
    std::string_view key;
    std::size_t index;
  };

  struct iterative_frame {
    access::container view;
    std::size_t next = 0;
    std::size_t depth = 0;
    std::size_t sorted_base = 0;
    bool object = false;
    bool sorted = false;
  };

  // Keep recursive frames shallow enough for sanitizer-instrumented stacks;
  // deeper containers use heap-backed iterative traversal with identical
  // output.
  static constexpr std::size_t kIterativeDepth = 32U;
  static constexpr std::size_t kInlineSort = 16U;

  REFLECT_SERIALIZER_INLINE void write_item(const engine::value& current,
                                            std::size_t depth) {
    switch (current.type()) {
      case engine::kind::null_value:
        out_.write_bytes("null", 4U);
        return;
      case engine::kind::boolean:
        if (access::bool_of(current)) {
          out_.write_bytes("true", 4U);
        } else {
          out_.write_bytes("false", 5U);
        }
        return;
      case engine::kind::integer:
        append_int64(out_, access::int_of(current));
        return;
      case engine::kind::floating:
        append_double(out_, access::double_of(current));
        return;
      case engine::kind::string:
        append_escaped<EscapeNonAscii>(out_, access::string_of(current));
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

  void newline_indent(std::size_t depth, bool comma = false) {
    if (indent_ != 0U &&
        depth > std::numeric_limits<std::size_t>::max() / indent_) {
      throw std::length_error{"indentation size overflow"};
    }
    out_.put_separator_indent(depth * indent_, comma);
  }

  REFLECT_SERIALIZER_NOINLINE void write_array(const engine::value& current,
                                               std::size_t depth) {
    const access::container view = access::array_children(current);
    if (depth >= kIterativeDepth) {
      write_iterative(view, false, depth);
      return;
    }
    const std::size_t count = view.count;
    out_.put('[');
    if (count == 0U) {
      out_.put(']');
      return;
    }
    if constexpr (Pretty) {
      for (std::size_t index = 0; index < count; ++index) {
        newline_indent(depth + 1U, index != 0U);
        write_item(access::array_child(view, index), depth + 1U);
      }
      newline_indent(depth);
    } else {
      write_item(access::array_child(view, 0), depth + 1U);
      for (std::size_t index = 1; index < count; ++index) {
        out_.put(',');
        write_item(access::array_child(view, index), depth + 1U);
      }
    }
    out_.put(']');
  }

  REFLECT_SERIALIZER_NOINLINE void write_object(const engine::value& current,
                                                std::size_t depth) {
    const access::container view = access::object_children(current);
    if (depth >= kIterativeDepth) {
      write_iterative(view, true, depth);
      return;
    }
    const std::size_t count = view.count;
    out_.put('{');
    if (count == 0U) {
      out_.put('}');
      return;
    }
    if (sort_keys_) {
      write_object_sorted(view, depth, count);
      return;
    }
    if constexpr (Pretty) {
      for (std::size_t index = 0; index < count; ++index) {
        newline_indent(depth + 1U, index != 0U);
        append_escaped_key_pretty<EscapeNonAscii>(
            out_, access::object_key(view, index));
        write_item(access::object_child(view, index), depth + 1U);
      }
      newline_indent(depth);
    } else {
      append_escaped_key<EscapeNonAscii>(out_, access::object_key(view, 0));
      write_item(access::object_child(view, 0), depth + 1U);
      for (std::size_t index = 1; index < count; ++index) {
        out_.put(',');
        append_escaped_key<EscapeNonAscii>(out_, access::object_key(view, index));
        write_item(access::object_child(view, index), depth + 1U);
      }
    }
    out_.put('}');
  }

  static void sort_keyed(keyed_member* entries, std::size_t count) {
    if (count <= 1U) {
      return;
    }
    constexpr std::size_t inline_sort_limit = kInlineSort;
    if (count <= inline_sort_limit) {
      for (std::size_t index = 1; index < count; ++index) {
        const keyed_member current = entries[index];
        std::size_t position = index;
        while (position != 0U && current.key < entries[position - 1U].key) {
          entries[position] = entries[position - 1U];
          --position;
        }
        entries[position] = current;
      }
      return;
    }
    std::stable_sort(entries, entries + count,
                     [](const keyed_member& left, const keyed_member& right) {
                       return left.key < right.key;
                     });
  }

  void begin_iterative_container(const access::container& view, bool object,
                                 std::size_t depth,
                                 std::vector<iterative_frame>& stack,
                                 std::vector<keyed_member>& sorted_arena) {
    const std::size_t count = view.count;
    out_.put(object ? '{' : '[');
    if (count == 0U) {
      out_.put(object ? '}' : ']');
      return;
    }
    iterative_frame frame;
    frame.view = view;
    frame.depth = depth;
    frame.object = object;
    if (object && sort_keys_) {
      frame.sorted = true;
      frame.sorted_base = sorted_arena.size();
      for (std::size_t index = 0; index < count; ++index) {
        sorted_arena.push_back(
            keyed_member{access::object_key(view, index), index});
      }
      sort_keyed(sorted_arena.data() + frame.sorted_base, count);
    }
    stack.push_back(frame);
  }

  REFLECT_SERIALIZER_INLINE void write_scalar(const engine::value& current) {
    switch (current.type()) {
      case engine::kind::null_value:
        out_.write_bytes("null", 4U);
        return;
      case engine::kind::boolean:
        if (access::bool_of(current)) {
          out_.write_bytes("true", 4U);
        } else {
          out_.write_bytes("false", 5U);
        }
        return;
      case engine::kind::integer:
        append_int64(out_, access::int_of(current));
        return;
      case engine::kind::floating:
        append_double(out_, access::double_of(current));
        return;
      case engine::kind::string:
        append_escaped<EscapeNonAscii>(out_, access::string_of(current));
        return;
      default:
        out_.write_bytes("null", 4U);
        return;
    }
  }

  // Iterative traversal keeps deep documents stack-safe. Normal documents
  // stay on the recursive fast path below kIterativeDepth.
  REFLECT_SERIALIZER_NOINLINE void write_iterative(
      const access::container& root_view, bool root_object,
      std::size_t root_depth) {
    std::vector<iterative_frame> stack;
    std::vector<keyed_member> sorted_arena;
    begin_iterative_container(root_view, root_object, root_depth, stack,
                              sorted_arena);
    while (!stack.empty()) {
      iterative_frame& top = stack.back();
      if (top.next < top.view.count) {
        const std::size_t index = top.next;
        ++top.next;
        const std::size_t child_depth = top.depth + 1U;
        if constexpr (Pretty) {
          newline_indent(child_depth, index != 0U);
        } else if (index != 0U) {
          out_.put(',');
        }
        engine::value child;
        if (top.object) {
          std::string_view key;
          std::size_t child_index = index;
          if (top.sorted) {
            const keyed_member& entry =
                sorted_arena[top.sorted_base + index];
            key = entry.key;
            child_index = entry.index;
          } else {
            key = access::object_key(top.view, index);
          }
          if constexpr (Pretty) {
            append_escaped_key_pretty<EscapeNonAscii>(out_, key);
          } else {
            append_escaped_key<EscapeNonAscii>(out_, key);
          }
          child = access::object_child(top.view, child_index);
        } else {
          child = access::array_child(top.view, index);
        }
        const engine::kind child_type = child.type();
        if (child_type == engine::kind::array) {
          begin_iterative_container(access::array_children(child), false,
                                    child_depth, stack, sorted_arena);
        } else if (child_type == engine::kind::object) {
          begin_iterative_container(access::object_children(child), true,
                                    child_depth, stack, sorted_arena);
        } else {
          write_scalar(child);
        }
      } else {
        const bool object = top.object;
        const std::size_t depth = top.depth;
        const bool sorted = top.sorted;
        const std::size_t sorted_base = top.sorted_base;
        if constexpr (Pretty) {
          newline_indent(depth);
        }
        out_.put(object ? '}' : ']');
        stack.pop_back();
        if (sorted) {
          sorted_arena.resize(sorted_base);
        }
      }
    }
  }

  REFLECT_SERIALIZER_NOINLINE void write_object_sorted(
      const access::container& view, std::size_t depth, std::size_t count) {
    REFLECT_SERIALIZER_UNINITIALIZED
    std::array<keyed_member, kInlineSort> inline_entries;
    keyed_member* ordered = inline_entries.data();
    std::size_t arena_base = 0;
    bool arena_sorted = false;
    if (count <= kInlineSort) {
      for (std::size_t index = 0; index < count; ++index) {
        inline_entries[index] =
            keyed_member{access::object_key(view, index), index};
      }
      sort_keyed(inline_entries.data(), count);
    } else {
      arena_base = sorted_arena_.size();
      arena_sorted = true;
      sorted_arena_.reserve(arena_base + count);
      for (std::size_t index = 0; index < count; ++index) {
        sorted_arena_.push_back(
            keyed_member{access::object_key(view, index), index});
      }
      sort_keyed(sorted_arena_.data() + arena_base, count);
    }
    for (std::size_t position = 0; position < count; ++position) {
      const keyed_member entry =
          arena_sorted ? sorted_arena_[arena_base + position]
                       : ordered[position];
      if constexpr (Pretty) {
        newline_indent(depth + 1U, position != 0U);
        append_escaped_key_pretty<EscapeNonAscii>(out_, entry.key);
      } else {
        if (position != 0U) {
          out_.put(',');
        }
        append_escaped_key<EscapeNonAscii>(out_, entry.key);
      }
      write_item(access::object_child(view, entry.index), depth + 1U);
    }
    if (arena_sorted) {
      sorted_arena_.resize(arena_base);
    }
    if constexpr (Pretty) {
      newline_indent(depth);
    }
    out_.put('}');
  }

  output_buffer out_;
  std::vector<keyed_member> sorted_arena_;
  std::size_t indent_;
  bool sort_keys_;
};

inline void validate_write_options_or_throw(const write_options& options) {
  if (options.pretty && options.indent > max_pretty_indent) {
    throw std::invalid_argument{
        "write_options::indent exceeds maximum supported value"};
  }
}

template <bool Pretty, bool EscapeNonAscii>
void stringify_value_into(std::string& out, const engine::value& root,
                          const write_options& options) {
  validate_write_options_or_throw(options);
  REFLECT_SERIALIZER_UNINITIALIZED
  serializer<Pretty, EscapeNonAscii> writer{out, options};
  writer.write(root);
  writer.terminate(options.trailing_newline);
}

void stringify_into(std::string& out, const engine::value& root,
                    const write_options& options) {
  validate_write_options_or_throw(options);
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


// ---------------------------------------------------------------------------
// Direct typed serialization
//
// Mirror engine::to_document's value encoding for the default write options
// without materializing an intermediate document. Non-default options and
// types outside this fast path keep using the document path.

template <class T>
using typed_bare_t = std::remove_cvref_t<T>;

template <class... Types>
struct typed_type_list {};

template <class T, class List>
struct typed_type_list_contains : std::false_type {};

template <class T, class... Rest>
struct typed_type_list_contains<T, typed_type_list<T, Rest...>>
    : std::true_type {};

template <class T, class First, class... Rest>
struct typed_type_list_contains<T, typed_type_list<First, Rest...>>
    : typed_type_list_contains<T, typed_type_list<Rest...>> {};

template <class T, class List>
struct typed_type_list_prepend;

template <class T, class... Types>
struct typed_type_list_prepend<T, typed_type_list<Types...>> {
  using type = typed_type_list<T, Types...>;
};

template <class T>
struct typed_optional_traits : std::false_type {};

template <class T>
struct typed_optional_traits<std::optional<T>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_typed_optional_v = typed_optional_traits<T>::value;

template <class T>
struct typed_vector_traits : std::false_type {};

template <class T, class Allocator>
struct typed_vector_traits<std::vector<T, Allocator>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_typed_vector_v = typed_vector_traits<T>::value;

template <class T>
struct typed_array_traits : std::false_type {};

template <class T, std::size_t N>
struct typed_array_traits<std::array<T, N>> : std::true_type {
  using value_type = T;
};

template <class T>
inline constexpr bool is_typed_array_v = typed_array_traits<T>::value;

template <class T>
struct typed_pair_traits : std::false_type {};

template <class A, class B>
struct typed_pair_traits<std::pair<A, B>> : std::true_type {};

template <class T>
inline constexpr bool is_typed_pair_v = typed_pair_traits<T>::value;

template <class T>
struct typed_tuple_traits : std::false_type {};

template <class... Ts>
struct typed_tuple_traits<std::tuple<Ts...>> : std::true_type {};

template <class T>
inline constexpr bool is_typed_tuple_v = typed_tuple_traits<T>::value;

template <class T>
inline constexpr bool is_typed_fixed_sequence_v =
    is_typed_array_v<T> || is_typed_pair_v<T> || is_typed_tuple_v<T>;

template <class T>
struct typed_map_traits : std::false_type {};

template <class Key, class Mapped, class Compare, class Allocator>
struct typed_map_traits<std::map<Key, Mapped, Compare, Allocator>>
    : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
  static constexpr bool is_unordered = false;
};

template <class Key, class Mapped, class Hash, class Equal, class Allocator>
struct typed_map_traits<std::unordered_map<Key, Mapped, Hash, Equal, Allocator>>
    : std::true_type {
  using key_type = Key;
  using mapped_type = Mapped;
  static constexpr bool is_unordered = true;
};

template <class T>
inline constexpr bool is_typed_map_v = typed_map_traits<T>::value;

template <class T>
inline constexpr bool is_typed_string_key_v =
    std::is_same_v<typed_bare_t<T>, std::string> ||
    std::is_same_v<typed_bare_t<T>, std::string_view>;

inline std::string_view typed_map_key_view(const std::string& key) noexcept {
  return key;
}

inline std::string_view typed_map_key_view(std::string_view key) noexcept {
  return key;
}

template <class M>
struct typed_member_pointer_value {};

template <class M, class C>
struct typed_member_pointer_value<M C::*> {
  using type = M;
};

template <class T>
constexpr auto reflect_fields(const T&) = delete;

template <class T>
concept typed_reflectable = requires(const T& value) {
  reflect_fields(value);
};

template <class E>
concept typed_has_enum_table = std::is_enum_v<E> && requires(const E& value) {
  reflect_enum(value);
};

template <class E>
const auto& typed_enum_table() {
  static const auto entries = reflect_enum(E{});
  return entries;
}

template <class T, class SeenList = typed_type_list<>>
consteval bool typed_supported();

template <class T, class SeenList = typed_type_list<>>
consteval bool typed_contains_enum_table();

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool descriptor_members_typed_supported(std::index_sequence<Index...>) {
  return (... &&
          ([]() consteval {
            using descriptor_type = std::tuple_element_t<Index, Tuple>;
            using pointer_type = decltype(
                std::declval<const descriptor_type&>().member);
            using member_type = typed_bare_t<
                typename typed_member_pointer_value<pointer_type>::type>;
            return typed_supported<member_type, SeenList>();
          })());
}

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool descriptor_members_have_enum_table(
    std::index_sequence<Index...>) {
  return (... ||
          ([]() consteval {
            using descriptor_type = std::tuple_element_t<Index, Tuple>;
            using pointer_type = decltype(
                std::declval<const descriptor_type&>().member);
            using member_type = typed_bare_t<
                typename typed_member_pointer_value<pointer_type>::type>;
            return typed_contains_enum_table<member_type, SeenList>();
          })());
}

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool fixed_elements_typed_supported(std::index_sequence<Index...>) {
  return (... &&
          typed_supported<
              typed_bare_t<std::tuple_element_t<Index, Tuple>>, SeenList>());
}

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool fixed_elements_have_enum_table(
    std::index_sequence<Index...>) {
  return (... ||
          typed_contains_enum_table<
              typed_bare_t<std::tuple_element_t<Index, Tuple>>, SeenList>());
}

template <class T, class SeenList>
consteval bool typed_supported() {
  using bare = typed_bare_t<T>;
  if constexpr (typed_type_list_contains<bare, SeenList>::value) {
    // Recursive type graphs use the full engine reflection conversion path.
    return false;
  } else if constexpr (std::is_same_v<bare, bool> ||
                       std::is_integral_v<bare> ||
                       std::is_floating_point_v<bare> ||
                       std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view> ||
                       std::is_enum_v<bare>) {
    return true;
  } else if constexpr (is_typed_optional_v<bare>) {
    return typed_supported<
        typename typed_optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_vector_v<bare>) {
    return typed_supported<
        typename typed_vector_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_fixed_sequence_v<bare>) {
    return fixed_elements_typed_supported<bare, SeenList>(
        std::make_index_sequence<std::tuple_size_v<bare>>{});
  } else if constexpr (is_typed_map_v<bare>) {
    using key_type = typename typed_map_traits<bare>::key_type;
    if constexpr (!is_typed_string_key_v<key_type>) {
      return false;
    } else {
      return typed_supported<
          typename typed_map_traits<bare>::mapped_type, SeenList>();
    }
  } else if constexpr (engine::has_reflect_bases_v<bare>) {
    // The flat typed serializer mirrors reflect_fields only; inherited types
    // use the full engine reflection conversion path instead.
    return false;
  } else if constexpr (typed_reflectable<bare>) {
    using descriptors_type = std::remove_cvref_t<
        decltype(reflect_fields(std::declval<const bare&>()))>;
    using next_seen =
        typename typed_type_list_prepend<bare, SeenList>::type;
    return descriptor_members_typed_supported<
        descriptors_type, next_seen>(
        std::make_index_sequence<std::tuple_size_v<descriptors_type>>{});
  } else {
    return false;
  }
}

template <class T, class SeenList>
consteval bool typed_contains_enum_table() {
  using bare = typed_bare_t<T>;
  if constexpr (std::is_enum_v<bare>) {
    return typed_has_enum_table<bare>;
  } else if constexpr (typed_type_list_contains<bare, SeenList>::value) {
    return false;
  } else if constexpr (is_typed_optional_v<bare>) {
    return typed_contains_enum_table<
        typename typed_optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_vector_v<bare>) {
    return typed_contains_enum_table<
        typename typed_vector_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_fixed_sequence_v<bare>) {
    return fixed_elements_have_enum_table<bare, SeenList>(
        std::make_index_sequence<std::tuple_size_v<bare>>{});
  } else if constexpr (is_typed_map_v<bare>) {
    using key_type = typename typed_map_traits<bare>::key_type;
    if constexpr (!is_typed_string_key_v<key_type>) {
      return false;
    } else {
      return typed_contains_enum_table<
          typename typed_map_traits<bare>::mapped_type, SeenList>();
    }
  } else if constexpr (engine::has_reflect_bases_v<bare>) {
    return false;
  } else if constexpr (typed_reflectable<bare>) {
    using descriptors_type = std::remove_cvref_t<
        decltype(reflect_fields(std::declval<const bare&>()))>;
    using next_seen =
        typename typed_type_list_prepend<bare, SeenList>::type;
    return descriptor_members_have_enum_table<
        descriptors_type, next_seen>(
        std::make_index_sequence<std::tuple_size_v<descriptors_type>>{});
  } else {
    return false;
  }
}

template <class T, class SeenList = typed_type_list<>>
consteval bool typed_contains_alias_view();

template <class Tuple, class SeenList, std::size_t... Index>
consteval bool fixed_elements_have_alias_view(
    std::index_sequence<Index...>) {
  return (... ||
          typed_contains_alias_view<
              typed_bare_t<std::tuple_element_t<Index, Tuple>>, SeenList>());
}

// True when serialization can read a string_view that may point into the
// output storage: strings, enum table names, reflected descriptor names, or
// any recursively nested value with the same property.
template <class T, class SeenList>
consteval bool typed_contains_alias_view() {
  using bare = typed_bare_t<T>;
  if constexpr (std::is_same_v<bare, std::string> ||
                std::is_same_v<bare, std::string_view>) {
    return true;
  } else if constexpr (std::is_enum_v<bare>) {
    return typed_has_enum_table<bare>;
  } else if constexpr (typed_type_list_contains<bare, SeenList>::value) {
    return false;
  } else if constexpr (is_typed_optional_v<bare>) {
    return typed_contains_alias_view<
        typename typed_optional_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_vector_v<bare>) {
    return typed_contains_alias_view<
        typename typed_vector_traits<bare>::value_type, SeenList>();
  } else if constexpr (is_typed_fixed_sequence_v<bare>) {
    return fixed_elements_have_alias_view<bare, SeenList>(
        std::make_index_sequence<std::tuple_size_v<bare>>{});
  } else if constexpr (is_typed_map_v<bare>) {
    using key_type = typename typed_map_traits<bare>::key_type;
    if constexpr (!is_typed_string_key_v<key_type>) {
      return false;
    } else {
      return typed_contains_alias_view<key_type, SeenList>() ||
             typed_contains_alias_view<
                 typename typed_map_traits<bare>::mapped_type, SeenList>();
    }
  } else if constexpr (engine::has_reflect_bases_v<bare>) {
    return false;
  } else if constexpr (typed_reflectable<bare>) {
    using descriptors_type = std::remove_cvref_t<
        decltype(reflect_fields(std::declval<const bare&>()))>;
    return std::tuple_size_v<descriptors_type> != 0U;
  } else {
    return false;
  }
}

template <class T>
inline constexpr bool typed_supported_v = typed_supported<T>();

template <class T>
inline constexpr bool typed_contains_enum_table_v =
    typed_contains_enum_table<T>();

template <class T>
inline constexpr bool typed_contains_alias_view_v =
    typed_contains_alias_view<T>();

template <class E>
std::optional<std::string_view> lookup_enum_name(const E& value) {
  const auto& entries = typed_enum_table<E>();
  std::optional<std::string_view> result;
  std::apply(
      [&](const auto&... entry) {
        auto check = [&](const auto& item) {
          if (!result.has_value() && item.value == value) {
            result = item.name;
          }
        };
        (check(entry), ...);
      },
      entries);
  return result;
}

template <class T>
void validate_enum_tables(const T& input) {
  using bare = typed_bare_t<T>;
  if constexpr (std::is_enum_v<bare>) {
    if constexpr (typed_has_enum_table<bare>) {
      if (!lookup_enum_name(input).has_value()) {
        throw std::invalid_argument(
            "enum value is not listed in reflect_enum");
      }
    }
  } else if constexpr (is_typed_optional_v<bare>) {
    if (input.has_value()) {
      validate_enum_tables(*input);
    }
  } else if constexpr (is_typed_vector_v<bare>) {
    using element_type = typename typed_vector_traits<bare>::value_type;
    if constexpr (!std::is_same_v<element_type, bool>) {
      for (const auto& item : input) {
        validate_enum_tables(item);
      }
    }
  } else if constexpr (is_typed_fixed_sequence_v<bare>) {
    std::apply(
        [&](const auto&... item) {
          (validate_enum_tables(item), ...);
        },
        input);
  } else if constexpr (is_typed_map_v<bare>) {
    for (const auto& entry : input) {
      validate_enum_tables(entry.second);
    }
  } else if constexpr (typed_reflectable<bare>) {
    const auto& descriptors = reflect_fields(input);
    std::apply(
        [&](const auto&... descriptor) {
          (validate_enum_tables(input.*(descriptor.member)), ...);
        },
        descriptors);
  }
}

template <bool Pretty, bool EscapeNonAscii>
class typed_serializer {
 public:
  REFLECT_SERIALIZER_INLINE explicit typed_serializer(output_buffer& out,
                                                       std::size_t indent) noexcept
      : out_(out), indent_(indent) {}

  template <class T>
  void write(const T& input) {
    write_node(input, 0);
  }

  void terminate(bool trailing_newline) {
    if (trailing_newline) {
      out_.put('\n');
    }
    out_.flush();
  }

 private:
  REFLECT_SERIALIZER_INLINE void newline_indent(std::size_t depth,
                                                bool comma = false) {
    if constexpr (Pretty) {
      if (indent_ != 0U &&
          depth > std::numeric_limits<std::size_t>::max() / indent_) {
        throw std::length_error{"indentation size overflow"};
      }
      out_.put_separator_indent(depth * indent_, comma);
    } else {
      (void)depth;
      (void)comma;
    }
  }

  REFLECT_SERIALIZER_INLINE void write_key(std::string_view key) {
    if constexpr (Pretty) {
      append_escaped_key_pretty<EscapeNonAscii>(out_, key);
    } else {
      append_escaped_key<EscapeNonAscii>(out_, key);
    }
  }

  template <class T>
  REFLECT_SERIALIZER_INLINE void write_node(const T& input,
                                            std::size_t depth) {
    (void)depth;
    using bare = typed_bare_t<T>;
    if constexpr (std::is_same_v<bare, bool>) {
      if (input) {
        out_.write_bytes("true", 4U);
      } else {
        out_.write_bytes("false", 5U);
      }
    } else if constexpr (std::is_integral_v<bare>) {
      if constexpr (std::is_signed_v<bare>) {
        append_int64(out_, static_cast<std::int64_t>(input));
      } else if (input <= static_cast<bare>(
                             std::numeric_limits<std::int64_t>::max())) {
        append_int64(out_, static_cast<std::int64_t>(input));
      } else {
        append_double(out_, static_cast<double>(input));
      }
    } else if constexpr (std::is_floating_point_v<bare>) {
      if constexpr (std::is_same_v<bare, float>) {
        append_float(out_, input);
      } else if constexpr (std::is_same_v<bare, double>) {
        append_double(out_, input);
      } else {
        const double narrowed = static_cast<double>(input);
        if (!std::isfinite(narrowed)) {
          out_.write_bytes("null", 4U);
        } else {
          append_double(out_, narrowed);
        }
      }
    } else if constexpr (std::is_same_v<bare, std::string> ||
                         std::is_same_v<bare, std::string_view>) {
      append_escaped<EscapeNonAscii>(out_, std::string_view{input});
    } else if constexpr (is_typed_optional_v<bare>) {
      if (!input.has_value()) {
        out_.write_bytes("null", 4U);
      } else {
        write_node(*input, depth);
      }
    } else if constexpr (is_typed_vector_v<bare>) {
      using element_type = typename typed_vector_traits<bare>::value_type;
      out_.put('[');
      auto it = input.begin();
      if (it != input.end()) {
        if constexpr (std::is_same_v<element_type, bool>) {
          if constexpr (Pretty) {
            newline_indent(depth + 1U, false);
          }
          if (*it) {
            out_.write_bytes("true", 4U);
          } else {
            out_.write_bytes("false", 5U);
          }
          for (++it; it != input.end(); ++it) {
            if constexpr (Pretty) {
              newline_indent(depth + 1U, true);
            } else {
              out_.put(',');
            }
            if (*it) {
              out_.write_bytes("true", 4U);
            } else {
              out_.write_bytes("false", 5U);
            }
          }
        } else {
          if constexpr (Pretty) {
            newline_indent(depth + 1U, false);
          }
          write_node(*it, depth + 1U);
          for (++it; it != input.end(); ++it) {
            if constexpr (Pretty) {
              newline_indent(depth + 1U, true);
            } else {
              out_.put(',');
            }
            write_node(*it, depth + 1U);
          }
        }
        if constexpr (Pretty) {
          newline_indent(depth);
        }
      }
      out_.put(']');
    } else if constexpr (is_typed_fixed_sequence_v<bare>) {
      out_.put('[');
      constexpr std::size_t count = std::tuple_size_v<bare>;
      if constexpr (count != 0U) {
        write_fixed(input, depth, std::make_index_sequence<count>{});
        if constexpr (Pretty) {
          newline_indent(depth);
        }
      }
      out_.put(']');
    } else if constexpr (is_typed_map_v<bare>) {
      using key_type = typename typed_map_traits<bare>::key_type;
      if constexpr (!is_typed_string_key_v<key_type>) {
        static_assert(typed_supported<bare>(),
                      "map key type must be std::string or std::string_view");
      } else {
        out_.put('{');
        if constexpr (typed_map_traits<bare>::is_unordered) {
          if (!input.empty()) {
            std::vector<const typename bare::value_type*> ordered;
            ordered.reserve(input.size());
            for (const auto& entry : input) {
              ordered.push_back(&entry);
            }
            std::sort(ordered.begin(), ordered.end(),
                      [](const auto* left, const auto* right) {
                        return typed_map_key_view(left->first) <
                               typed_map_key_view(right->first);
                      });
            std::size_t index = 0;
            for (const auto* entry : ordered) {
              if constexpr (Pretty) {
                newline_indent(depth + 1U, index != 0U);
              } else if (index != 0U) {
                out_.put(',');
              }
              ++index;
              write_key(typed_map_key_view(entry->first));
              write_node(entry->second, depth + 1U);
            }
            if constexpr (Pretty) {
              newline_indent(depth);
            }
          }
        } else if (!input.empty()) {
          std::size_t index = 0;
          for (const auto& entry : input) {
            if constexpr (Pretty) {
              newline_indent(depth + 1U, index != 0U);
            } else if (index != 0U) {
              out_.put(',');
            }
            ++index;
            write_key(typed_map_key_view(entry.first));
            write_node(entry.second, depth + 1U);
          }
          if constexpr (Pretty) {
            newline_indent(depth);
          }
        }
        out_.put('}');
      }
    } else if constexpr (std::is_enum_v<bare>) {
      if constexpr (typed_has_enum_table<bare>) {
        const auto name = lookup_enum_name(input);
        if (!name.has_value()) {
          throw std::invalid_argument(
              "enum value is not listed in reflect_enum");
        }
        append_escaped<EscapeNonAscii>(out_, *name);
      } else {
        using underlying = std::underlying_type_t<bare>;
        if constexpr (std::is_same_v<underlying, bool>) {
          if (static_cast<underlying>(input)) {
            out_.write_bytes("true", 4U);
          } else {
            out_.write_bytes("false", 5U);
          }
        } else {
          write_node(static_cast<underlying>(input), depth);
        }
      }
    } else if constexpr (typed_reflectable<bare>) {
      const auto& descriptors = reflect_fields(input);
      using descriptors_type = std::remove_cvref_t<decltype(descriptors)>;
      out_.put('{');
      constexpr std::size_t count = std::tuple_size_v<descriptors_type>;
      if constexpr (count != 0U) {
        write_members(input, descriptors, depth,
                      std::make_index_sequence<count>{});
        if constexpr (Pretty) {
          newline_indent(depth);
        }
      }
      out_.put('}');
    } else {
      static_assert(typed_supported<bare>(),
                    "type is not supported by reflection");
    }
  }

  template <std::size_t Index, class T, class Descriptor>
  REFLECT_SERIALIZER_INLINE void write_member_field(
      const T& input, const Descriptor& item, std::size_t depth) {
    if constexpr (Pretty) {
      newline_indent(depth + 1U, Index != 0U);
    } else if constexpr (Index != 0U) {
      out_.put(',');
    }
    write_key(item.name);
    write_node(input.*(item.member), depth + 1U);
  }

  template <class T, class Tuple, std::size_t... Index>
  REFLECT_SERIALIZER_INLINE void write_members(
      const T& input, const Tuple& descriptors, std::size_t depth,
      std::index_sequence<Index...>) {
    (write_member_field<Index>(input, std::get<Index>(descriptors), depth),
     ...);
  }

  template <std::size_t Index, class T>
  REFLECT_SERIALIZER_INLINE void write_fixed_element(const T& input,
                                                     std::size_t depth) {
    if constexpr (Pretty) {
      newline_indent(depth + 1U, Index != 0U);
    } else if constexpr (Index != 0U) {
      out_.put(',');
    }
    write_node(std::get<Index>(input), depth + 1U);
  }

  template <class T, std::size_t... Index>
  REFLECT_SERIALIZER_INLINE void write_fixed(
      const T& input, std::size_t depth, std::index_sequence<Index...>) {
    (write_fixed_element<Index>(input, depth), ...);
  }

  output_buffer& out_;
  std::size_t indent_;
};

inline bool is_default_write_options(const write_options& options) noexcept {
  return !options.pretty && options.indent == 2U && !options.sort_keys &&
         !options.escape_non_ascii && !options.trailing_newline;
}

inline bool output_overlaps_view(const std::string& out,
                                 std::string_view view) noexcept {
  return overlaps_string_storage(out, view.data(), view.size());
}

template <class T>
bool view_aliases_output(const T& input, const std::string& out) noexcept {
  using bare = typed_bare_t<T>;
  if constexpr (std::is_same_v<bare, std::string_view>) {
    return output_overlaps_view(out, input);
  } else if constexpr (std::is_same_v<bare, std::string>) {
    return static_cast<const void*>(&input) ==
           static_cast<const void*>(&out);
  } else if constexpr (is_typed_optional_v<bare>) {
    return input.has_value() && view_aliases_output(*input, out);
  } else if constexpr (is_typed_vector_v<bare>) {
    using element_type = typename typed_vector_traits<bare>::value_type;
    if constexpr (std::is_same_v<element_type, bool>) {
      return false;
    } else {
      for (const auto& item : input) {
        if (view_aliases_output(item, out)) {
          return true;
        }
      }
      return false;
    }
  } else if constexpr (is_typed_fixed_sequence_v<bare>) {
    bool result = false;
    std::apply(
        [&](const auto&... item) {
          auto check = [&](const auto& element) {
            if (view_aliases_output(element, out)) {
              result = true;
            }
          };
          (check(item), ...);
        },
        input);
    return result;
  } else if constexpr (is_typed_map_v<bare>) {
    using key_type = typename typed_map_traits<bare>::key_type;
    if constexpr (!is_typed_string_key_v<key_type>) {
      return false;
    } else {
      for (const auto& entry : input) {
        if constexpr (std::is_same_v<typed_bare_t<key_type>, std::string_view>) {
          if (output_overlaps_view(out, entry.first)) {
            return true;
          }
        } else if constexpr (std::is_same_v<typed_bare_t<key_type>,
                                            std::string>) {
          if (static_cast<const void*>(&entry.first) ==
              static_cast<const void*>(&out)) {
            return true;
          }
        }
        if (view_aliases_output(entry.second, out)) {
          return true;
        }
      }
      return false;
    }
  } else if constexpr (std::is_enum_v<bare>) {
    if constexpr (typed_has_enum_table<bare>) {
      const auto name = lookup_enum_name(input);
      return name.has_value() && output_overlaps_view(out, *name);
    } else {
      return false;
    }
  } else if constexpr (typed_reflectable<bare>) {
    const auto& descriptors = reflect_fields(input);
    bool result = false;
    std::apply(
        [&](const auto&... descriptor) {
          auto check = [&](const auto& item) {
            if (result) {
              return;
            }
            if (output_overlaps_view(out, std::string_view{item.name}) ||
                view_aliases_output(input.*(item.member), out)) {
              result = true;
            }
          };
          (check(descriptor), ...);
        },
        descriptors);
    return result;
  } else {
    return false;
  }
}

REFLECT_SERIALIZER_INLINE void append_int64_direct(std::string& out,
                                                   std::int64_t number) {
  char buffer[24];
  char* cursor = buffer;
  const bool negative = number < 0;
  if (negative) {
    *cursor++ = '-';
  }
  const std::uint64_t magnitude =
      negative ? static_cast<std::uint64_t>(-(number + 1)) + 1ULL
               : static_cast<std::uint64_t>(number);
  cursor = write_uint64(cursor, magnitude);
  out.append(buffer, static_cast<std::size_t>(cursor - buffer));
}

REFLECT_SERIALIZER_INLINE void append_clean_string_direct(
    std::string& out, std::string_view text) {
  const std::size_t size = text.size();
  out.reserve(out.size() + size + 2U);
  out.push_back('"');
  if (size != 0U) {
    out.append(text.data(), size);
  }
  out.push_back('"');
}

template <class T>
REFLECT_SERIALIZER_NOINLINE void write_typed_buffered_into(
    std::string& out, const T& input) {
  REFLECT_SERIALIZER_UNINITIALIZED
  output_buffer buffer(out);
  typed_serializer<false, false> writer(buffer, 2U);
  writer.write(input);
  buffer.flush();
}

template <bool EscapeNonAscii, class T>
REFLECT_SERIALIZER_NOINLINE void write_typed_pretty_buffered_into(
    std::string& out, const T& input, const write_options& options) {
  validate_write_options_or_throw(options);
  REFLECT_SERIALIZER_UNINITIALIZED
  output_buffer buffer(out);
  typed_serializer<true, EscapeNonAscii> writer(buffer, options.indent);
  writer.write(input);
  writer.terminate(options.trailing_newline);
}

template <class T>
void write_typed_pretty_into(std::string& out, const T& input,
                             const write_options& options) {
  if (options.escape_non_ascii) {
    write_typed_pretty_buffered_into<true>(out, input, options);
  } else {
    write_typed_pretty_buffered_into<false>(out, input, options);
  }
}

template <class T>
REFLECT_SERIALIZER_INLINE void write_typed_into(std::string& out,
                                               const T& input) {
  using bare = typed_bare_t<T>;
  if constexpr (std::is_same_v<bare, bool>) {
    if (input) {
      out.append("true", 4U);
    } else {
      out.append("false", 5U);
    }
    return;
  } else if constexpr (std::is_integral_v<bare>) {
    if constexpr (std::is_signed_v<bare>) {
      append_int64_direct(out, static_cast<std::int64_t>(input));
      return;
    } else if (input <= static_cast<bare>(
                           std::numeric_limits<std::int64_t>::max())) {
      append_int64_direct(out, static_cast<std::int64_t>(input));
      return;
    }
  } else if constexpr (std::is_same_v<bare, float>) {
    append_float_direct(out, input);
    return;
  } else if constexpr (std::is_same_v<bare, double>) {
    append_double_direct(out, input);
    return;
  } else if constexpr (std::is_same_v<bare, std::string> ||
                       std::is_same_v<bare, std::string_view>) {
    const std::string_view text{input};
    if (plain_text_is_clean(text.data(), text.size())) {
      append_clean_string_direct(out, text);
      return;
    }
  }
  write_typed_buffered_into(out, input);
}

}  // namespace reflect::json::detail

export namespace reflect::json {

namespace detail {

// The staged output buffer flushes in capacity-sized chunks. Reserving only
// once the node-based estimate exceeds one chunk avoids forcing a heap
// allocation for tiny documents that fit in the string's inline storage and
// avoids an extra reserve-then-grow step for small values.
inline void reserve_document_output(std::string& out,
                                    const engine::document& doc) {
  const std::size_t estimate =
      doc.node_count() * std::size_t{12} + std::size_t{64};
  if (estimate > output_buffer::kCapacity) {
    out.reserve(estimate);
  }
}

inline bool borrowed_source_aliases_output(const std::string& out,
                                           std::string_view source) noexcept {
  return output_overlaps_view(out, source);
}

}  // namespace detail

std::string stringify(const engine::document& doc,
                      const write_options& options = {}) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  doc.sanitize_dom(reflect::sanitize::runtime::site_serializer_stringify);
#endif
  std::string out;
  detail::reserve_document_output(out, doc);
  detail::stringify_into(out, doc.root(), options);
  return out;
}

std::string stringify(const engine::value& root,
                      const write_options& options = {}) {
  std::string out;
  detail::stringify_into(out, root, options);
  return out;
}

void stringify_to(std::string& out, const engine::document& doc,
                  const write_options& options = {}) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  doc.sanitize_dom(reflect::sanitize::runtime::site_serializer_stringify);
#endif
  detail::validate_write_options_or_throw(options);
  if (detail::borrowed_source_aliases_output(
          out, engine::detail::value_access::borrowed_source(doc))) {
    std::string serialized;
    detail::reserve_document_output(serialized, doc);
    detail::stringify_into(serialized, doc.root(), options);
    out = std::move(serialized);
    return;
  }
  out.clear();
  detail::reserve_document_output(out, doc);
  detail::stringify_into(out, doc.root(), options);
}

void stringify_to(std::string& out, const engine::value& root,
                  const write_options& options = {}) {
  detail::validate_write_options_or_throw(options);
  if (detail::borrowed_source_aliases_output(
          out, engine::detail::value_access::borrowed_source(root))) {
    std::string serialized;
    detail::stringify_into(serialized, root, options);
    out = std::move(serialized);
    return;
  }
  out.clear();
  detail::stringify_into(out, root, options);
}

template <class T>
std::string stringify(const T& input, const write_options& options = {}) {
  if constexpr (detail::typed_supported_v<T>) {
    detail::validate_write_options_or_throw(options);
    if (detail::is_default_write_options(options)) {
      std::string out;
      detail::write_typed_into(out, input);
      return out;
    }
    if (options.pretty && !options.sort_keys) {
      std::string out;
      detail::write_typed_pretty_into(out, input, options);
      return out;
    }
  }
  const engine::document doc = engine::to_document(input);
  return reflect::json::stringify(doc, options);
}

template <class T>
void stringify_to(std::string& out, const T& input,
                  const write_options& options = {}) {
  if constexpr (detail::typed_supported_v<T>) {
    detail::validate_write_options_or_throw(options);
    if (detail::is_default_write_options(options)) {
      if constexpr (detail::typed_contains_enum_table_v<T>) {
        detail::validate_enum_tables(input);
      }
      bool aliases = false;
      if constexpr (detail::typed_contains_alias_view_v<T>) {
        aliases = detail::view_aliases_output(input, out);
      }
      if (aliases) {
        std::string serialized;
        detail::write_typed_into(serialized, input);
        out = std::move(serialized);
        return;
      }
      out.clear();
      detail::write_typed_into(out, input);
      return;
    }
    if (options.pretty && !options.sort_keys) {
      if constexpr (detail::typed_contains_enum_table_v<T>) {
        detail::validate_enum_tables(input);
      }
      bool aliases = false;
      if constexpr (detail::typed_contains_alias_view_v<T>) {
        aliases = detail::view_aliases_output(input, out);
      }
      if (aliases) {
        std::string serialized;
        detail::write_typed_pretty_into(serialized, input, options);
        out = std::move(serialized);
        return;
      }
      out.clear();
      detail::write_typed_pretty_into(out, input, options);
      return;
    }
  }
  const engine::document doc = engine::to_document(input);
  reflect::json::stringify_to(out, doc, options);
}

// Fallible typed serialization counterpart to stringify<T>. Conversion errors
// (unlisted reflect_enum values, reflection_max_depth overflow) and invalid
// pretty-print options are returned as error values; output matches
// stringify<T> for valid inputs. Allocation failures can still propagate as
// std::bad_alloc.
template <class T>
engine::result<std::string> try_stringify(
    const T& input, const write_options& options = {}) {
  const auto invalid_indent = []() {
    return engine::result<std::string>{
        std::unexpect,
        engine::error{0,
                      "write_options::indent exceeds maximum supported value",
                      engine::error_code::out_of_range, 0, 0, {}}};
  };
  const bool bad_indent =
      options.pretty && options.indent > max_pretty_indent;
  if constexpr (detail::typed_supported_v<T>) {
    // The direct typed paths validate write_options before conversion, matching
    // stringify<T>. Types outside the flat path consult conversion first.
    if (bad_indent) {
      return invalid_indent();
    }
    engine::result<engine::document> doc = engine::try_to_document(input);
    if (!doc) {
      return std::unexpected<engine::error>{std::move(doc.error())};
    }
    if (detail::is_default_write_options(options)) {
      std::string out;
      detail::write_typed_into(out, input);
      return out;
    }
    if (options.pretty && !options.sort_keys) {
      std::string out;
      detail::write_typed_pretty_into(out, input, options);
      return out;
    }
    return reflect::json::stringify(*doc, options);
  } else {
    engine::result<engine::document> doc = engine::try_to_document(input);
    if (!doc) {
      return std::unexpected<engine::error>{std::move(doc.error())};
    }
    if (bad_indent) {
      return invalid_indent();
    }
    return reflect::json::stringify(*doc, options);
  }
}

}  // namespace reflect::json
