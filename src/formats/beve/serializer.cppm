module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

export module reflect.beve.serializer;

import reflect.engine;

export namespace reflect::beve::serializer {

// Deterministic canonical BEVE encoding of an engine document:
//   null          0x00
//   boolean       0x08 (false) / 0x18 (true)
//   integer       0x69 (i64) followed by 8 little-endian two's-complement bytes
//   floating      0x61 (f64) followed by 8 little-endian IEEE-754 bytes
//   string        0x02, compressed byte length, UTF-8 bytes
//   object        0x03, compressed member count, then key length, key bytes,
//                 and value for each member in document order
//   array         0x05, compressed element count, then each element in order
//
// Object members and array elements keep document order. Compressed integers
// use the shortest supported width (1, 2, 4, or 8 little-endian bytes), and
// integers always use the fixed i64 tag so the output depends only on the
// engine document value, never on the original C++ type. Arrays always use
// the generic array tag; typed array encodings are accepted by the parser but
// are not emitted by the canonical document serializer.
std::string stringify(const engine::document& document);

std::string stringify(const engine::value& root);

inline void append_compressed(std::string& out, std::uint64_t value) {
  if (value < 64U) {
    out.push_back(static_cast<char>(value << 2U));
    return;
  }
  if (value < 16384U) {
    const auto encoded = static_cast<std::uint16_t>((value << 2U) | 1U);
    out.push_back(static_cast<char>(encoded & 0xFFU));
    out.push_back(static_cast<char>((encoded >> 8U) & 0xFFU));
    return;
  }
  if (value < 1073741824U) {
    const auto encoded = static_cast<std::uint32_t>((value << 2U) | 2U);
    for (unsigned int shift = 0; shift < 32U; shift += 8U) {
      out.push_back(static_cast<char>((encoded >> shift) & 0xFFU));
    }
    return;
  }
  const std::uint64_t encoded = (value << 2U) | 3U;
  for (unsigned int shift = 0; shift < 64U; shift += 8U) {
    out.push_back(static_cast<char>((encoded >> shift) & 0xFFU));
  }
}

inline void append_u64_le(std::string& out, std::uint64_t value) {
  for (unsigned int shift = 0; shift < 64U; shift += 8U) {
    out.push_back(static_cast<char>((value >> shift) & 0xFFU));
  }
}

inline void append_string(std::string& out, std::string_view text) {
  out.push_back(static_cast<char>(0x02U));
  append_compressed(out, static_cast<std::uint64_t>(text.size()));
  out.append(text.data(), text.size());
}

inline void append_key(std::string& out, std::string_view key) {
  append_compressed(out, static_cast<std::uint64_t>(key.size()));
  out.append(key.data(), key.size());
}

namespace detail {

inline void append_value(std::string& out, const engine::value& value) {
  const engine::kind type = value.type();
  switch (type) {
    case engine::kind::null_value:
      out.push_back(static_cast<char>(0x00U));
      return;
    case engine::kind::boolean:
      out.push_back(static_cast<char>(value.as_bool() ? 0x18U : 0x08U));
      return;
    case engine::kind::integer:
      out.push_back(static_cast<char>(0x69U));
      append_u64_le(out, static_cast<std::uint64_t>(value.as_int64()));
      return;
    case engine::kind::floating:
      out.push_back(static_cast<char>(0x61U));
      append_u64_le(out, std::bit_cast<std::uint64_t>(value.as_double()));
      return;
    case engine::kind::string:
      append_string(out, value.as_string());
      return;
    case engine::kind::array: {
      const std::size_t count = value.size();
      out.push_back(static_cast<char>(0x05U));
      append_compressed(out, static_cast<std::uint64_t>(count));
      for (std::size_t index = 0; index < count; ++index) {
        append_value(out, value[index]);
      }
      return;
    }
    case engine::kind::object: {
      const std::size_t count = value.size();
      out.push_back(static_cast<char>(0x03U));
      append_compressed(out, static_cast<std::uint64_t>(count));
      for (std::size_t index = 0; index < count; ++index) {
        append_key(out, value.key_at(index));
        append_value(out, value[index]);
      }
      return;
    }
  }
  out.push_back(static_cast<char>(0x00U));
}

}  // namespace detail

inline std::string stringify(const engine::value& root) {
  std::string out;
  detail::append_value(out, root);
  return out;
}

inline std::string stringify(const engine::document& document) {
  return stringify(document.root());
}

}  // namespace reflect::beve::serializer
