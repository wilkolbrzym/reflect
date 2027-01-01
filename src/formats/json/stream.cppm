module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <iterator>
#include <limits>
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
import reflect.sanitize.core;
import reflect.sanitize.runtime;
#endif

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
  while (pos < input.size() && is_whitespace(input[pos])) {
    ++pos;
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

inline constexpr std::size_t no_newline = static_cast<std::size_t>(-1);

constexpr std::uint64_t repeat_byte(unsigned char byte) noexcept {
  return 0x0101010101010101ULL * byte;
}

// Loads eight bytes in little-endian lane order so bit 8 * i corresponds to
// data[i] on every host byte order.
inline std::uint64_t load_u64(const char* data) noexcept {
  return reflect::simd::detail::load_u64_le(data);
}

// Exact high-bit mask for bytes equal to the repeated byte `pattern`. `word`
// must come from load_u64 so the lowest set bit matches the first byte. Each
// byte adds independently without carries, so every set bit identifies one
// matching byte.
inline std::uint64_t byte_match_mask(std::uint64_t word,
                                     std::uint64_t pattern) noexcept {
  constexpr std::uint64_t kLow7 = 0x7F7F7F7F7F7F7F7FULL;
  constexpr std::uint64_t kHigh = 0x8080808080808080ULL;
  const std::uint64_t diff = word ^ pattern;
  return ~(((diff & kLow7) + kLow7) | diff) & kHigh;
}

inline std::size_t first_byte_offset(std::uint64_t mask) noexcept {
  return static_cast<std::size_t>(std::countr_zero(mask)) / 8U;
}

// Finds the next LF byte using four unrolled SWAR words per iteration. The
// scalar tail never reads past the end of the input.
inline std::size_t find_newline(const char* data, std::size_t pos,
                                std::size_t size) noexcept {
  constexpr std::uint64_t newline_pattern = repeat_byte('\n');
  std::size_t i = pos;
  while (i + 32U <= size) {
    const std::uint64_t first =
        byte_match_mask(load_u64(data + i), newline_pattern);
    const std::uint64_t second =
        byte_match_mask(load_u64(data + i + 8U), newline_pattern);
    const std::uint64_t third =
        byte_match_mask(load_u64(data + i + 16U), newline_pattern);
    const std::uint64_t fourth =
        byte_match_mask(load_u64(data + i + 24U), newline_pattern);
    if ((first | second | third | fourth) != 0U) {
      if (first != 0U) {
        return i + first_byte_offset(first);
      }
      if (second != 0U) {
        return i + 8U + first_byte_offset(second);
      }
      if (third != 0U) {
        return i + 16U + first_byte_offset(third);
      }
      return i + 24U + first_byte_offset(fourth);
    }
    i += 32U;
  }
  while (i + 8U <= size) {
    const std::uint64_t mask =
        byte_match_mask(load_u64(data + i), newline_pattern);
    if (mask != 0U) {
      return i + first_byte_offset(mask);
    }
    i += 8U;
  }
  while (i < size) {
    if (data[i] == '\n') {
      return i;
    }
    ++i;
  }
  return size;
}

// Find the end of a quoted string; an unterminated string runs to the end of
// input so the per-document parser reports the exact string diagnostic. In
// newline-delimited mode the first raw LF byte (including one escaped by a
// backslash) stops the scan and is reported through `newline_pos`.
template <bool StopAtNewline>
inline std::size_t scan_quoted(std::string_view input, std::size_t start,
                               std::size_t& newline_pos) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  constexpr std::uint64_t quote_pattern = repeat_byte('"');
  constexpr std::uint64_t backslash_pattern = repeat_byte('\\');
  constexpr std::uint64_t newline_pattern = repeat_byte('\n');
  std::size_t i = start + 1;
  while (i < size) {
    while (i + 8 <= size) {
      const std::uint64_t word = load_u64(data + i);
      std::uint64_t matches = byte_match_mask(word, quote_pattern) |
                              byte_match_mask(word, backslash_pattern);
      if constexpr (StopAtNewline) {
        matches |= byte_match_mask(word, newline_pattern);
      }
      if (matches == 0) {
        i += 8;
        continue;
      }
      i += first_byte_offset(matches);
      break;
    }
    if (i >= size) {
      break;
    }
    const char c = data[i];
    if (c == '\\') {
      if constexpr (StopAtNewline) {
        if (i + 1 < size && data[i + 1] == '\n') {
          newline_pos = i + 1;
          return size;
        }
      }
      i += 2;
      continue;
    }
    if (c == '"') {
      return i + 1;
    }
    if constexpr (StopAtNewline) {
      if (c == '\n') {
        newline_pos = i;
        return size;
      }
    }
    ++i;
  }
  return size;
}

// Track container depth outside strings. Mismatched brackets stop the scan at
// depth zero and are diagnosed by the per-document parser, which sees the
// offending byte inside the slice.
template <bool StopAtNewline>
inline std::size_t scan_container(std::string_view input, std::size_t start,
                                  std::size_t& newline_pos) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  std::size_t depth = 0;
  std::size_t i = start;
  while (i < size) {
    const char c = data[i];
    if (c == '"') {
      i = scan_quoted<StopAtNewline>(input, i, newline_pos);
      if constexpr (StopAtNewline) {
        if (newline_pos != no_newline) {
          return size;
        }
      }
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
    if constexpr (StopAtNewline) {
      if (c == '\n') {
        newline_pos = i;
        return size;
      }
    }
    ++i;
  }
  return size;
}

template <bool StopAtNewline>
inline bool scan_value_impl(std::string_view input, std::size_t pos,
                            boundary& out,
                            std::size_t& newline_pos) noexcept {
  const std::size_t size = input.size();
  if (pos >= size) {
    return false;
  }
  const char first = input[pos];
  if (first == '"') {
    out.begin = pos;
    out.end = scan_quoted<StopAtNewline>(input, pos, newline_pos);
    return true;
  }
  if (first == '{' || first == '[') {
    out.begin = pos;
    out.end = scan_container<StopAtNewline>(input, pos, newline_pos);
    return true;
  }
  if (is_scalar_delimiter(first)) {
    return false;
  }
  std::size_t i = pos;
  while (i < size && !is_scalar_delimiter(input[i])) {
    ++i;
  }
  if (i == pos) {
    return false;
  }
  out.begin = pos;
  out.end = i;
  return true;
}

inline bool scan_value(std::string_view input, std::size_t pos,
                       boundary& out) noexcept {
  std::size_t ignored = no_newline;
  return scan_value_impl<false>(input, pos, out, ignored);
}

inline bool scan_value_newline(std::string_view input, std::size_t pos,
                               boundary& out,
                               std::size_t& newline_pos) noexcept {
  newline_pos = no_newline;
  return scan_value_impl<true>(input, pos, out, newline_pos);
}

inline std::uint64_t prefix_xor64(std::uint64_t value) noexcept {
  value ^= value << 1;
  value ^= value << 2;
  value ^= value << 4;
  value ^= value << 8;
  value ^= value << 16;
  value ^= value << 32;
  return value;
}

// Marks bytes preceded by an odd run of backslashes and carries the escape
// state across 64-byte blocks, matching the scanner stage-1 representation.
inline std::uint64_t escaped_byte_mask(std::uint64_t backslash,
                                       std::uint64_t& next_is_escaped) noexcept {
  if (backslash == 0) {
    const std::uint64_t escaped = next_is_escaped;
    next_is_escaped = 0;
    return escaped;
  }
  constexpr std::uint64_t kOddBits = 0xAAAAAAAAAAAAAAAAULL;
  const std::uint64_t potential_escape = backslash & ~next_is_escaped;
  const std::uint64_t maybe_escaped = potential_escape << 1;
  const std::uint64_t maybe_escaped_and_odd = maybe_escaped | kOddBits;
  const std::uint64_t even_series_codes_and_odd =
      maybe_escaped_and_odd - potential_escape;
  const std::uint64_t escape_and_terminal_code =
      even_series_codes_and_odd ^ kOddBits;
  const std::uint64_t escaped =
      escape_and_terminal_code ^ (backslash | next_is_escaped);
  const std::uint64_t escape = escape_and_terminal_code & backslash;
  next_is_escaped = escape >> 63;
  return escaped;
}

// Candidate boundary scans for non-newline framing. They use the shared
// 64-byte classifier and keep quote/escape state across blocks so string
// contents are never scanned twice. Malformed input may be cut differently
// from scan_value; callers parse or validate the candidate slice and fall
// back to the exact framing scanners whenever it is rejected.
inline std::size_t scan_quoted_fast(std::string_view input,
                                    std::size_t start) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  std::size_t i = start + 1;
  std::uint64_t next_is_escaped = 0;
  reflect::simd::block_masks batch[4];
  while (i < size) {
    const std::size_t remaining = size - i;
    if (remaining >= 64) {
      const std::size_t full = remaining / 64;
      const std::size_t count = full < 4 ? full : 4;
      reflect::simd::classify_blocks(data + i, count, batch);
      for (std::size_t block = 0; block < count; ++block) {
        const std::uint64_t escaped =
            escaped_byte_mask(batch[block].backslash, next_is_escaped);
        const std::uint64_t real_quote = batch[block].quote & ~escaped;
        if (real_quote != 0) {
          return i + block * 64 +
                 static_cast<std::size_t>(std::countr_zero(real_quote)) + 1;
        }
      }
      i += count * 64;
      continue;
    }
    const reflect::simd::block_masks masks =
        reflect::simd::classify_tail(data + i, remaining);
    const std::uint64_t escaped =
        escaped_byte_mask(masks.backslash, next_is_escaped);
    const std::uint64_t real_quote = masks.quote & ~escaped;
    if (real_quote != 0) {
      return i + static_cast<std::size_t>(std::countr_zero(real_quote)) + 1;
    }
    i += remaining;
  }
  return size;
}

inline std::size_t scan_container_fast(std::string_view input,
                                       std::size_t start) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  std::size_t i = start;
  std::size_t depth = 0;
  std::uint64_t next_is_escaped = 0;
  std::uint64_t inside_mask = 0;
  reflect::simd::block_masks batch[4];
  while (i < size) {
    const std::size_t remaining = size - i;
    bool tail = false;
    std::size_t count = 1;
    reflect::simd::block_masks tail_masks{};
    if (remaining >= 64) {
      const std::size_t full = remaining / 64;
      count = full < 4 ? full : 4;
      reflect::simd::classify_blocks(data + i, count, batch);
    } else {
      tail = true;
      tail_masks = reflect::simd::classify_tail(data + i, remaining);
    }
    for (std::size_t block = 0; block < count; ++block) {
      const reflect::simd::block_masks& masks =
          tail ? tail_masks : batch[block];
      const std::uint64_t escaped =
          escaped_byte_mask(masks.backslash, next_is_escaped);
      const std::uint64_t real_quote = masks.quote & ~escaped;
      const std::uint64_t parity = prefix_xor64(real_quote) ^ inside_mask;
      const std::uint64_t outside = ~parity & ~real_quote;
      std::uint64_t structural = masks.structural & outside;
      const std::size_t base = i + block * 64;
      while (structural != 0) {
        const std::size_t bit =
            static_cast<std::size_t>(std::countr_zero(structural));
        structural &= structural - 1;
        const char c = data[base + bit];
        if (c == '{' || c == '[') {
          ++depth;
        } else if (c == '}' || c == ']') {
          --depth;
          if (depth == 0) {
            return base + bit + 1;
          }
        }
      }
      inside_mask = static_cast<std::uint64_t>(
          static_cast<std::int64_t>(parity) >> 63);
    }
    if (tail) {
      return size;
    }
    i += count * 64;
  }
  return size;
}

inline bool scan_value_fast(std::string_view input, std::size_t pos,
                            boundary& out) noexcept {
  const std::size_t size = input.size();
  if (pos >= size) {
    return false;
  }
  const char first = input[pos];
  if (first == '"') {
    out.begin = pos;
    out.end = scan_quoted_fast(input, pos);
    return true;
  }
  if (first == '{' || first == '[') {
    out.begin = pos;
    out.end = scan_container_fast(input, pos);
    return true;
  }
  if (is_scalar_delimiter(first)) {
    return false;
  }
  std::size_t i = pos;
  while (i < size && !is_scalar_delimiter(input[i])) {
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
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
  reflect::sanitize::runtime::check_stream_rebase_witness(
      full_source.size(), base, problem.offset,
      reflect::sanitize::runtime::site_stream_rebase_error);
#endif
  problem.offset += base;
  problem.line = 0;
  problem.column = 0;
  problem.path = path_with_index(index, problem.path);
  engine::locate_error(full_source, problem);
}

// Shared framing cursor. Both document_stream and stream validation advance
// the same cursor so framing boundaries and diagnostics stay identical.
struct frame_state {
  std::size_t position = 0;
  std::size_t next_index = 0;
  bool started = false;
  bool array_need_comma = false;
};

inline engine::result<std::optional<boundary>> frame_fail(
    std::string_view input, const frame_state& state, std::size_t offset,
    engine::error_code code, std::string message) {
  engine::error problem =
      located_error(input, offset, code, std::move(message));
  problem.path = path_with_index(state.next_index, {});
  return std::unexpected<engine::error>{std::move(problem)};
}

inline void commit_frame(frame_state& state, stream_format format,
                         std::size_t end) noexcept {
  state.position = end;
  if (format == stream_format::comma_delimited_array) {
    state.array_need_comma = true;
  }
  ++state.next_index;
}

inline engine::result<std::optional<boundary>> frame_whitespace(
    std::string_view input, frame_state& state) {
  const std::size_t size = input.size();
  std::size_t pos = state.position;
  if (state.next_index > 0 && pos < size &&
      !is_whitespace(input[pos])) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected whitespace between JSON values");
  }
  pos = skip_whitespace(input, pos);
  if (pos >= size) {
    state.position = pos;
    return std::optional<boundary>{};
  }
  boundary range{};
  if (!scan_value(input, pos, range)) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected JSON value");
  }
  return std::optional<boundary>{range};
}

inline engine::result<std::optional<boundary>> frame_newline(
    std::string_view input, frame_state& state) {
  const std::size_t size = input.size();
  std::size_t pos = state.position;
  if (state.next_index > 0) {
    while (pos < size) {
      const char c = input[pos];
      if (c == '\n') {
        break;
      }
      if (c == ' ' || c == '\t' || c == '\r') {
        ++pos;
        continue;
      }
      return frame_fail(input, state, pos, engine::error_code::syntax,
                        "expected newline after JSON value");
    }
    if (pos < size) {
      ++pos;
    }
  }
  pos = skip_whitespace(input, pos);
  if (pos >= size) {
    state.position = pos;
    return std::optional<boundary>{};
  }
  boundary range{};
  std::size_t newline_pos = no_newline;
  if (!scan_value_newline(input, pos, range, newline_pos)) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected JSON value");
  }
  if (newline_pos != no_newline) {
    return frame_fail(input, state, newline_pos, engine::error_code::syntax,
                      "unexpected newline inside newline_delimited document");
  }
  return std::optional<boundary>{range};
}

enum class line_status : std::uint8_t {
  value,
  end,
  fallback,
};

// Direct framing fast path for every format except newline_delimited (which
// has its own line candidate below). It performs exactly the same boundary
// scan and state transition as the corresponding frame_* function, returning
// a candidate slice on success. Any malformed or partial input falls back to
// frame_next so framing errors, offsets, and diagnostic precedence stay
// identical. In comma_delimited_array mode, the one state transition made
// before scanning a value (consuming the leading '[') is applied exactly as
// frame_array applies it, so a fallback starts from the same cursor.
inline line_status try_frame_fast(std::string_view input, stream_format format,
                                  frame_state& state, boundary& out) noexcept {
  const std::size_t size = input.size();
  switch (format) {
    case stream_format::whitespace_delimited: {
      std::size_t pos = state.position;
      if (state.next_index > 0) {
        if (pos >= size) {
          state.position = pos;
          return line_status::end;
        }
        if (!is_whitespace(input[pos])) {
          return line_status::fallback;
        }
      }
      pos = skip_whitespace(input, pos);
      if (pos >= size) {
        state.position = pos;
        return line_status::end;
      }
      boundary range{};
      if (!scan_value(input, pos, range)) {
        return line_status::fallback;
      }
      out = range;
      return line_status::value;
    }
    case stream_format::comma_delimited: {
      std::size_t pos = skip_whitespace(input, state.position);
      if (pos >= size) {
        state.position = pos;
        return line_status::end;
      }
      if (state.next_index > 0) {
        if (input[pos] != ',') {
          return line_status::fallback;
        }
        ++pos;
        pos = skip_whitespace(input, pos);
        if (pos >= size) {
          return line_status::fallback;
        }
      }
      boundary range{};
      if (!scan_value(input, pos, range)) {
        return line_status::fallback;
      }
      out = range;
      return line_status::value;
    }
    case stream_format::comma_delimited_array: {
      if (!state.started) {
        const std::size_t start = skip_whitespace(input, 0);
        if (start >= size || input[start] != '[') {
          return line_status::fallback;
        }
        state.started = true;
        state.position = start + 1;
      }
      std::size_t pos = skip_whitespace(input, state.position);
      if (pos >= size) {
        return line_status::fallback;
      }
      if (state.array_need_comma) {
        if (input[pos] == ']') {
          ++pos;
          const std::size_t trailing = skip_whitespace(input, pos);
          if (trailing < size) {
            return line_status::fallback;
          }
          state.position = trailing;
          return line_status::end;
        }
        if (input[pos] != ',') {
          return line_status::fallback;
        }
        ++pos;
        pos = skip_whitespace(input, pos);
        if (pos >= size || input[pos] == ']') {
          return line_status::fallback;
        }
      } else if (input[pos] == ']') {
        ++pos;
        const std::size_t trailing = skip_whitespace(input, pos);
        if (trailing < size) {
          return line_status::fallback;
        }
        state.position = trailing;
        return line_status::end;
      }
      boundary range{};
      if (!scan_value(input, pos, range)) {
        return line_status::fallback;
      }
      out = range;
      return line_status::value;
    }
    case stream_format::json_sequence: {
      std::size_t pos = skip_whitespace(input, state.position);
      if (pos >= size) {
        state.position = pos;
        return line_status::end;
      }
      if (input[pos] != record_separator) {
        return line_status::fallback;
      }
      ++pos;
      pos = skip_whitespace(input, pos);
      if (pos >= size) {
        return line_status::fallback;
      }
      boundary range{};
      if (!scan_value(input, pos, range)) {
        return line_status::fallback;
      }
      out = range;
      return line_status::value;
    }
    case stream_format::newline_delimited:
      return line_status::fallback;
  }
  return line_status::fallback;
}

// Fast newline-delimited framing for callers that validate or parse the
// returned slice. A valid newline-delimited document contains no LF byte, so
// its exact framing boundary is the trimmed content of one line. Returning a
// candidate slice is equivalent to frame_newline succeeding on valid input;
// callers fall back to frame_newline whenever the candidate fails to parse,
// preserving exact framing diagnostics and precedence on malformed input.
inline line_status try_frame_newline_line(std::string_view input,
                                          frame_state& state,
                                          boundary& out) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  std::size_t cursor = state.position;
  if (state.next_index > 0) {
    while (cursor < size) {
      const char c = data[cursor];
      if (c == '\n') {
        ++cursor;
        break;
      }
      if (c == ' ' || c == '\t' || c == '\r') {
        ++cursor;
        continue;
      }
      return line_status::fallback;
    }
  }
  while (cursor < size) {
    const std::size_t line_end = find_newline(data, cursor, size);
    std::size_t begin = cursor;
    while (begin < line_end &&
           (data[begin] == ' ' || data[begin] == '\t' ||
            data[begin] == '\r')) {
      ++begin;
    }
    std::size_t end = line_end;
    while (end > begin &&
           (data[end - 1] == ' ' || data[end - 1] == '\t' ||
            data[end - 1] == '\r')) {
      --end;
    }
    if (begin < end) {
      out.begin = begin;
      out.end = end;
      return line_status::value;
    }
    if (line_end == size) {
      cursor = size;
      break;
    }
    cursor = line_end + 1;
  }
  state.position = size;
  return line_status::end;
}

inline engine::result<std::optional<boundary>> frame_comma(
    std::string_view input, frame_state& state) {
  const std::size_t size = input.size();
  std::size_t pos = skip_whitespace(input, state.position);
  if (pos >= size) {
    state.position = pos;
    return std::optional<boundary>{};
  }
  if (state.next_index > 0) {
    if (input[pos] != ',') {
      return frame_fail(input, state, pos, engine::error_code::syntax,
                        "expected ',' between JSON values");
    }
    ++pos;
    pos = skip_whitespace(input, pos);
    if (pos >= size) {
      return frame_fail(input, state, size, engine::error_code::unexpected_eof,
                        "unexpected end of input after ','");
    }
  }
  boundary range{};
  if (!scan_value(input, pos, range)) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected JSON value");
  }
  return std::optional<boundary>{range};
}

inline engine::result<std::optional<boundary>> frame_sequence(
    std::string_view input, frame_state& state) {
  const std::size_t size = input.size();
  std::size_t pos = skip_whitespace(input, state.position);
  if (pos >= size) {
    state.position = pos;
    return std::optional<boundary>{};
  }
  if (input[pos] != record_separator) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected record separator (0x1E) before JSON text");
  }
  ++pos;
  pos = skip_whitespace(input, pos);
  if (pos >= size) {
    return frame_fail(input, state, size, engine::error_code::unexpected_eof,
                      "unexpected end of input after record separator");
  }
  boundary range{};
  if (!scan_value(input, pos, range)) {
    return frame_fail(input, state, pos, engine::error_code::syntax,
                      "expected JSON value after record separator");
  }
  return std::optional<boundary>{range};
}

inline engine::result<std::optional<boundary>> frame_array(
    std::string_view input, frame_state& state) {
  const std::size_t size = input.size();
  if (!state.started) {
    const std::size_t start = skip_whitespace(input, 0);
    if (start >= size) {
      return frame_fail(input, state, size, engine::error_code::unexpected_eof,
                        "unexpected end of input, expected '['");
    }
    if (input[start] != '[') {
      return frame_fail(
          input, state, start, engine::error_code::syntax,
          "expected '[' at start of comma_delimited_array stream");
    }
    state.started = true;
    state.position = start + 1;
  }
  std::size_t pos = skip_whitespace(input, state.position);
  if (pos >= size) {
    return frame_fail(
        input, state, size, engine::error_code::unexpected_eof,
        "unexpected end of input in comma_delimited_array stream");
  }
  if (state.array_need_comma) {
    if (input[pos] == ']') {
      ++pos;
      const std::size_t trailing = skip_whitespace(input, pos);
      if (trailing < size) {
        return frame_fail(input, state, trailing,
                          engine::error_code::trailing_data,
                          "trailing data after comma_delimited_array");
      }
      state.position = trailing;
      return std::optional<boundary>{};
    }
    if (input[pos] != ',') {
      return frame_fail(
          input, state, pos, engine::error_code::syntax,
          "expected ',' or ']' in comma_delimited_array stream");
    }
    ++pos;
    pos = skip_whitespace(input, pos);
    if (pos >= size) {
      return frame_fail(input, state, size, engine::error_code::unexpected_eof,
                        "unexpected end of input after ','");
    }
    if (input[pos] == ']') {
      return frame_fail(
          input, state, pos, engine::error_code::syntax,
          "trailing comma in comma_delimited_array stream");
    }
  } else if (input[pos] == ']') {
    ++pos;
    const std::size_t trailing = skip_whitespace(input, pos);
    if (trailing < size) {
      return frame_fail(input, state, trailing,
                        engine::error_code::trailing_data,
                        "trailing data after comma_delimited_array");
    }
    state.position = trailing;
    return std::optional<boundary>{};
  }
  boundary range{};
  if (!scan_value(input, pos, range)) {
    return frame_fail(
        input, state, pos, engine::error_code::syntax,
        "expected JSON value in comma_delimited_array stream");
  }
  return std::optional<boundary>{range};
}

inline bool try_frame_fast(std::string_view input, stream_format format,
                           const frame_state& state, boundary& out,
                           frame_state& next) noexcept {
  next = state;
  const std::size_t size = input.size();
  std::size_t pos = 0;
  switch (format) {
    case stream_format::whitespace_delimited: {
      pos = state.position;
      if (state.next_index > 0 && pos < size &&
          !is_whitespace(input[pos])) {
        return false;
      }
      pos = skip_whitespace(input, pos);
      if (pos >= size) {
        return false;
      }
      break;
    }
    case stream_format::comma_delimited: {
      pos = skip_whitespace(input, state.position);
      if (pos >= size) {
        return false;
      }
      if (state.next_index > 0) {
        if (input[pos] != ',') {
          return false;
        }
        ++pos;
        pos = skip_whitespace(input, pos);
        if (pos >= size) {
          return false;
        }
      }
      break;
    }
    case stream_format::comma_delimited_array: {
      if (!state.started) {
        const std::size_t start = skip_whitespace(input, 0);
        if (start >= size || input[start] != '[') {
          return false;
        }
        next.started = true;
        pos = start + 1;
      } else {
        pos = state.position;
      }
      pos = skip_whitespace(input, pos);
      if (pos >= size) {
        return false;
      }
      if (state.array_need_comma) {
        if (input[pos] == ']' || input[pos] != ',') {
          return false;
        }
        ++pos;
        pos = skip_whitespace(input, pos);
        if (pos >= size || input[pos] == ']') {
          return false;
        }
      } else if (input[pos] == ']') {
        return false;
      }
      break;
    }
    case stream_format::json_sequence: {
      pos = skip_whitespace(input, state.position);
      if (pos >= size || input[pos] != record_separator) {
        return false;
      }
      ++pos;
      pos = skip_whitespace(input, pos);
      if (pos >= size) {
        return false;
      }
      break;
    }
    case stream_format::newline_delimited:
      return false;
    default:
      return false;
  }
  return scan_value_fast(input, pos, out);
}

inline engine::result<std::optional<boundary>> frame_next(
    std::string_view input, const stream_options& options,
    frame_state& state) {
  switch (options.format) {
    case stream_format::whitespace_delimited:
      return frame_whitespace(input, state);
    case stream_format::newline_delimited:
      return frame_newline(input, state);
    case stream_format::comma_delimited:
      return frame_comma(input, state);
    case stream_format::comma_delimited_array:
      return frame_array(input, state);
    case stream_format::json_sequence:
      return frame_sequence(input, state);
  }
  return frame_fail(input, state, 0, engine::error_code::custom,
                    "unknown stream format");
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
    const std::size_t length = source().size();
    return offset_ + (relative < length ? relative : length);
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

  // Internal constructor used by document_stream to place a parsed document
  // directly into the yielded optional without an intermediate move.
  stream_document(ondemand::document&& doc, std::size_t index,
                  std::size_t offset, std::string_view full_source,
                  std::uint32_t start_line, std::size_t start_line_start,
                  std::shared_ptr<const std::string> input_owner = {})
      : document_(std::move(doc)),
        full_source_(full_source),
        index_(index),
        offset_(offset),
        start_line_(start_line),
        start_line_start_(start_line_start),
        input_owner_(std::move(input_owner)) {}

 private:
  friend class document_stream;

  template <class T>
  engine::result<T> rebase(engine::result<T> value) const {
    if (value) {
      return value;
    }
    engine::error problem = std::move(value.error());
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_stream_rebase_witness(
        full_source_.size(), offset_, problem.offset,
        reflect::sanitize::runtime::site_stream_rebase);
#endif
    problem.offset += offset_;
    problem.line = 0;
    problem.column = 0;
    problem.path = detail::path_with_index(index_, problem.path);
    const std::size_t source_size = full_source_.size();
    const std::size_t start =
        offset_ <= source_size ? offset_ : source_size;
    const std::size_t limit =
        problem.offset <= source_size ? problem.offset : source_size;
    if (limit < start) {
      engine::locate_error(full_source_, problem);
    } else {
      constexpr std::uint32_t line_limit =
          std::numeric_limits<std::uint32_t>::max();
      std::uint32_t line = start_line_;
      std::size_t line_start = start_line_start_;
      for (std::size_t position = start; position < limit; ++position) {
        if (full_source_[position] == '\n') {
          if (line < line_limit) {
            ++line;
          }
          line_start = position + 1U;
        }
      }
      const std::size_t column =
          limit >= line_start ? limit - line_start + 1U : 1U;
      constexpr std::size_t column_limit =
          static_cast<std::size_t>(line_limit);
      problem.line = line;
      problem.column = static_cast<std::uint32_t>(
          column > column_limit ? column_limit : column);
    }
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
  std::uint32_t start_line_ = 1;
  std::size_t start_line_start_ = 0;
  // Retains the owning stream's input storage when this document came from an
  // owning_document_stream, so yielded documents stay valid across stream
  // moves, move-assignment overwrites, and stream destruction. Null for
  // borrowing streams, where the caller owns the input lifetime.
  std::shared_ptr<const std::string> input_owner_;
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
      input_owner_ = std::move(other.input_owner_);
      options_ = other.options_;
      state_ = other.state_;
      done_ = other.done_;
      error_ = std::move(other.error_);
      current_ = std::move(other.current_);
      line_scan_position_ = other.line_scan_position_;
      current_line_ = other.current_line_;
      current_line_start_ = other.current_line_start_;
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
    detail::boundary range{};
    if (options_.format == stream_format::newline_delimited &&
        !options_.value_options.allow_trailing &&
        options_.value_options.duplicates !=
            engine::format::duplicate_keys::reject) {
      const detail::line_status status =
          detail::try_frame_newline_line(input_, state_, range);
      if (status == detail::line_status::end) {
        done_ = true;
        return std::optional<stream_document>{};
      }
      if (status == detail::line_status::value) {
        engine::result<ondemand::document> parsed = parse_slice(range);
        if (parsed) {
          return yield(std::move(parsed), range);
        }
      }
    } else if (options_.format != stream_format::newline_delimited) {
      detail::frame_state candidate_state{};
      if (detail::try_frame_fast(input_, options_.format, state_, range,
                                 candidate_state)) {
        engine::result<ondemand::document> parsed = parse_slice(range);
        if (parsed) {
          state_ = candidate_state;
          return yield(std::move(parsed), range);
        }
      }
    }
    engine::result<std::optional<detail::boundary>> framed =
        detail::frame_next(input_, options_, state_);
    if (!framed) {
      return fail_with(std::move(framed.error()));
    }
    if (!*framed) {
      done_ = true;
      return std::optional<stream_document>{};
    }
    range = **framed;
    engine::result<ondemand::document> parsed = parse_slice(range);
    if (!parsed) {
      return fail_range(std::move(parsed.error()), range);
    }
    return yield(std::move(parsed), range);
  }

  bool at_end() const noexcept { return done_; }
  bool failed() const noexcept { return error_.has_value(); }
  const engine::error* error() const noexcept {
    return error_ ? &*error_ : nullptr;
  }
  const stream_options& options() const noexcept { return options_; }
  std::string_view input() const noexcept { return input_; }
  std::size_t position() const noexcept { return state_.position; }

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

  next_type fail_with(engine::error problem) {
    error_.emplace(std::move(problem));
    done_ = true;
    return std::unexpected<engine::error>{*error_};
  }

  engine::result<ondemand::document> parse_slice(
      detail::boundary range) {
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    reflect::sanitize::runtime::check_stream_segment_witness(
        input_.size(), range.begin, range.end,
        reflect::sanitize::runtime::site_stream_segment_bounds);
#endif
    return ondemand::document::parse(
        input_.substr(range.begin, range.end - range.begin),
        options_.value_options);
  }

  next_type fail_range(engine::error problem, detail::boundary range) {
    detail::rebase_error(problem, range.begin, state_.next_index, input_);
    return fail_with(std::move(problem));
  }

  void update_line_position(std::size_t position) noexcept {
    if (position < line_scan_position_) {
      line_scan_position_ = 0;
      current_line_ = 1;
      current_line_start_ = 0;
    }
    const std::size_t limit =
        position <= input_.size() ? position : input_.size();
    constexpr std::uint32_t line_limit =
        std::numeric_limits<std::uint32_t>::max();
    while (line_scan_position_ < limit) {
      if (input_[line_scan_position_] == '\n') {
        if (current_line_ < line_limit) {
          ++current_line_;
        }
        current_line_start_ = line_scan_position_ + 1U;
      }
      ++line_scan_position_;
    }
  }

  next_type yield(engine::result<ondemand::document>&& parsed,
                  detail::boundary range) {
    const std::size_t index = state_.next_index;
    update_line_position(range.begin);
    const std::uint32_t start_line = current_line_;
    const std::size_t start_line_start = current_line_start_;
    detail::commit_frame(state_, options_.format, range.end);
    return next_type{std::in_place, std::in_place, std::move(*parsed), index,
                     range.begin, input_, start_line, start_line_start,
                     input_owner_};
  }

  std::string_view input_;
  std::shared_ptr<const std::string> input_owner_;
  stream_options options_;
  detail::frame_state state_;
  bool done_ = false;
  std::optional<engine::error> error_;
  std::optional<stream_document> current_;
  std::size_t line_scan_position_ = 0;
  std::uint32_t current_line_ = 1;
  std::size_t current_line_start_ = 0;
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
      : storage_(std::make_shared<std::string>(std::move(input))),
        stream_(*storage_, options) {
    stream_.input_owner_ = storage_;
  }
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
  std::shared_ptr<std::string> storage_;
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
