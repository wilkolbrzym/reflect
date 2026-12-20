module;

#include <bit>
#include <charconv>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <system_error>

export module reflect.json.serializer;

import reflect.engine;

namespace reflect::json::detail {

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

inline void append_escaped_byte(std::string& out, unsigned char byte) {
  switch (byte) {
    case 0x22U:
      out += "\\\"";
      return;
    case 0x5CU:
      out += "\\\\";
      return;
    case 0x08U:
      out += "\\b";
      return;
    case 0x0CU:
      out += "\\f";
      return;
    case 0x0AU:
      out += "\\n";
      return;
    case 0x0DU:
      out += "\\r";
      return;
    case 0x09U:
      out += "\\t";
      return;
    default:
      if (byte < 0x20U) {
        out += "\\u00";
        out.push_back(hex_digits[static_cast<std::size_t>((byte >> 4U) & 0x0FU)]);
        out.push_back(hex_digits[static_cast<std::size_t>(byte & 0x0FU)]);
      } else {
        out.push_back(static_cast<char>(byte));
      }
      return;
  }
}

inline void append_escaped(std::string& out, std::string_view text) {
  out.push_back('"');
  const char* const data = text.data();
  const std::size_t size = text.size();
  std::size_t run = 0;
  std::size_t pos = 0;
  while (size - pos >= 8) {
    std::uint64_t word = 0;
    std::memcpy(&word, data + pos, sizeof(word));
    const std::uint64_t special = escape_mask(word);
    if (special == 0) {
      pos += 8;
      continue;
    }
    const std::size_t offset =
        static_cast<std::size_t>(std::countr_zero(special)) >> 3;
    const std::size_t hit = pos + offset;
    if (hit > run) {
      out.append(data + run, hit - run);
    }
    append_escaped_byte(out, static_cast<unsigned char>(data[hit]));
    run = hit + 1;
    pos = run;
  }
  while (pos < size) {
    const unsigned char byte = static_cast<unsigned char>(data[pos]);
    if (byte < 0x20U || byte == 0x22U || byte == 0x5CU) {
      if (pos > run) {
        out.append(data + run, pos - run);
      }
      append_escaped_byte(out, byte);
      run = pos + 1;
    }
    ++pos;
  }
  if (run < size) {
    out.append(data + run, size - run);
  }
  out.push_back('"');
}

inline void append_int64(std::string& out, std::int64_t number) {
  char buffer[32];
  const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), number);
  if (ec == std::errc{}) {
    out.append(buffer, static_cast<std::size_t>(ptr - buffer));
  } else {
    out += "null";
  }
}

inline void append_double(std::string& out, double number) {
  if (!std::isfinite(number)) {
    out += "null";
    return;
  }
  char buffer[64];
  const auto [ptr, ec] = std::to_chars(buffer, buffer + sizeof(buffer), number);
  if (ec == std::errc{}) {
    out.append(buffer, static_cast<std::size_t>(ptr - buffer));
  } else {
    out += "null";
  }
}

class writer {
 public:
  explicit writer(std::string& out) noexcept : out_(out) {}

  void write(const engine::value& current) {
    switch (current.type()) {
      case engine::kind::null_value:
        out_ += "null";
        return;
      case engine::kind::boolean:
        out_ += current.as_bool() ? "true" : "false";
        return;
      case engine::kind::integer:
        append_int64(out_, current.as_int64());
        return;
      case engine::kind::floating:
        append_double(out_, current.as_double());
        return;
      case engine::kind::string:
        append_escaped(out_, current.as_string());
        return;
      case engine::kind::array: {
        out_.push_back('[');
        const std::size_t count = current.size();
        for (std::size_t index = 0; index < count; ++index) {
          if (index != 0U) {
            out_.push_back(',');
          }
          write(current[index]);
        }
        out_.push_back(']');
        return;
      }
      case engine::kind::object: {
        out_.push_back('{');
        const std::size_t count = current.size();
        for (std::size_t index = 0; index < count; ++index) {
          if (index != 0U) {
            out_.push_back(',');
          }
          append_escaped(out_, current.key_at(index));
          out_.push_back(':');
          write(current[index]);
        }
        out_.push_back('}');
        return;
      }
      default:
        out_ += "null";
        return;
    }
  }

 private:
  std::string& out_;
};

}  // namespace reflect::json::detail

export namespace reflect::json {

std::string stringify(const engine::document& doc) {
  std::string out;
  out.reserve(doc.node_count() * std::size_t{8} + std::size_t{16});
  detail::writer serializer{out};
  serializer.write(doc.root());
  return out;
}

std::string stringify(const engine::value& root) {
  std::string out;
  out.reserve(std::size_t{32});
  detail::writer serializer{out};
  serializer.write(root);
  return out;
}

}  // namespace reflect::json
