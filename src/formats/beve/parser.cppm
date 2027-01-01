module;

#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

export module reflect.beve.parser;

import reflect.engine;
import reflect.engine.format;

export namespace reflect::beve::parser {

// Parse one BEVE value into the format-neutral engine document model.
//
// The wire format is the Glaze BEVE value encoding:
//   null           0x00
//   bool           0x08 (false) / 0x18 (true)
//   number         tag::number (0x01) | type << 3 | width_code << 5
//                  type 0 float (f32/f64), 1 signed, 2 unsigned
//   string         0x02, compressed length, UTF-8 bytes
//   object         0x03, compressed member count, (key length, key, value)*
//   typed array    0x04 | element type, compressed count, packed elements
//   generic array  0x05, compressed count, value*
//
// Compressed integers use the low two bits of the first little-endian word
// as the width selector: 0 = 1 byte, 1 = 2 bytes, 2 = 4 bytes, 3 = 8 bytes.
// The represented value is the word shifted right by two bits.
//
// Supported typed arrays are numeric vectors (f32/f64, i8..i64, u8..u64),
// packed boolean vectors, and string vectors. Aligned typed arrays, 128-bit
// and half-precision numbers, non-string-keyed objects, and extension tags
// are rejected with error_code::syntax.
engine::result<engine::document> parse(
    std::string_view input, engine::format::parse_options options);

inline engine::result<engine::document> parse(std::string_view input) {
  return parse(input, engine::format::parse_options{});
}

namespace detail {

inline constexpr std::uint8_t tag_null = 0x00U;
inline constexpr std::uint8_t tag_bool_false = 0x08U;
inline constexpr std::uint8_t tag_bool_true = 0x18U;
inline constexpr std::uint8_t tag_number = 0x01U;
inline constexpr std::uint8_t tag_string = 0x02U;
inline constexpr std::uint8_t tag_object = 0x03U;
inline constexpr std::uint8_t tag_typed_array = 0x04U;
inline constexpr std::uint8_t tag_generic_array = 0x05U;
inline constexpr std::uint8_t tag_aligned_typed_array = 0x5CU;

inline constexpr std::uint64_t compressed_int_safety_limit =
    std::uint64_t{1} << 48U;
inline constexpr std::uint64_t document_length_limit =
    static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());

inline bool valid_utf8(std::string_view text) noexcept {
  std::size_t index = 0;
  while (index < text.size()) {
    const unsigned int first =
        static_cast<unsigned int>(static_cast<unsigned char>(text[index]));
    if (first < 0x80U) {
      ++index;
      continue;
    }
    std::size_t continuation_count = 0;
    std::uint32_t code_point = 0;
    std::uint32_t minimum = 0;
    if ((first & 0xE0U) == 0xC0U) {
      continuation_count = 1;
      code_point = first & 0x1FU;
      minimum = 0x80U;
    } else if ((first & 0xF0U) == 0xE0U) {
      continuation_count = 2;
      code_point = first & 0x0FU;
      minimum = 0x800U;
    } else if ((first & 0xF8U) == 0xF0U) {
      continuation_count = 3;
      code_point = first & 0x07U;
      minimum = 0x10000U;
    } else {
      return false;
    }
    if (text.size() - index <= continuation_count) {
      return false;
    }
    for (std::size_t offset = 1; offset <= continuation_count; ++offset) {
      const unsigned int next = static_cast<unsigned int>(
          static_cast<unsigned char>(text[index + offset]));
      if ((next & 0xC0U) != 0x80U) {
        return false;
      }
      code_point = (code_point << 6U) | (next & 0x3FU);
    }
    if (code_point < minimum || code_point > 0x10FFFFU) {
      return false;
    }
    if (code_point >= 0xD800U && code_point <= 0xDFFFU) {
      return false;
    }
    index += continuation_count + 1U;
  }
  return true;
}

class parser {
 public:
  parser(std::string_view input, engine::format::parse_options options)
      : input_(input),
        options_(options),
        max_depth_(engine::format::effective_max_depth(options)) {}

  engine::result<engine::document> run() {
    try {
      if (max_depth_ == 0) {
        return fail(0, engine::error_code::max_depth,
                    "maximum nesting depth exceeded");
      }
      engine::result<std::uint32_t> root = parse_value(0);
      if (!root) {
        return std::unexpected<engine::error>{std::move(root.error())};
      }
      if (position_ != input_.size() && !options_.allow_trailing) {
        return fail(position_, engine::error_code::trailing_data,
                    "unexpected trailing BEVE data");
      }
      return builder_.finish(*root);
    } catch (const std::length_error&) {
      return fail(position_, engine::error_code::out_of_range,
                  "BEVE document exceeds engine storage limits");
    }
  }

 private:
  using parse_result = engine::result<std::uint32_t>;

  std::unexpected<engine::error> fail(std::size_t offset,
                                      engine::error_code code,
                                      std::string message) const {
    engine::error problem{offset, std::move(message), code};
    engine::locate_error(input_, problem);
    return std::unexpected<engine::error>{std::move(problem)};
  }

  std::uint8_t peek(std::size_t offset) const noexcept {
    return static_cast<std::uint8_t>(input_[offset]);
  }

  std::uint64_t read_little_endian(std::size_t offset,
                                   std::size_t width) const noexcept {
    std::uint64_t value = 0;
    for (std::size_t byte_index = 0; byte_index < width; ++byte_index) {
      value |= static_cast<std::uint64_t>(peek(offset + byte_index))
               << (byte_index * 8U);
    }
    return value;
  }

  engine::result<std::uint64_t> read_compressed() {
    if (position_ >= input_.size()) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "unexpected end of BEVE compressed integer");
    }
    const std::size_t start = position_;
    const std::uint8_t header = peek(position_);
    const std::size_t width =
        std::size_t{1} << static_cast<unsigned int>(header & 0x03U);
    if (input_.size() - position_ < width) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE compressed integer");
    }
    const std::uint64_t word = read_little_endian(position_, width);
    position_ += width;
    const std::uint64_t value = word >> 2U;
    if (width == 8U && value > compressed_int_safety_limit) {
      return fail(start, engine::error_code::out_of_range,
                  "BEVE compressed integer exceeds the 2^48 safety limit");
    }
    return value;
  }

  static std::int64_t signed_from_bits(std::uint64_t raw,
                                       std::size_t width) noexcept {
    switch (width) {
      case 1:
        return static_cast<std::int64_t>(
            static_cast<std::int8_t>(static_cast<std::uint8_t>(raw)));
      case 2:
        return static_cast<std::int64_t>(
            static_cast<std::int16_t>(static_cast<std::uint16_t>(raw)));
      case 4:
        return static_cast<std::int64_t>(
            static_cast<std::int32_t>(static_cast<std::uint32_t>(raw)));
      default:
        return std::bit_cast<std::int64_t>(raw);
    }
  }

  engine::result<std::uint32_t> make_unsigned_node(std::uint64_t value) {
    if (value <=
        static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max())) {
      return builder_.make_int64(static_cast<std::int64_t>(value));
    }
    // The engine document model stores integers in int64 and represents
    // unsigned values above int64 as floating point, matching JSON parsing.
    return builder_.make_double(static_cast<double>(value));
  }

  parse_result parse_value(std::size_t depth) {
    if (position_ >= input_.size()) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "unexpected end of BEVE input");
    }
    const std::size_t start = position_;
    const std::uint8_t tag = peek(position_);
    ++position_;
    switch (static_cast<unsigned int>(tag & 0x07U)) {
      case 0x00U:
        if (tag == tag_null) {
          return builder_.make_null();
        }
        if (tag == tag_bool_false) {
          return builder_.make_bool(false);
        }
        if (tag == tag_bool_true) {
          return builder_.make_bool(true);
        }
        return fail(start, engine::error_code::syntax,
                    "invalid BEVE null or boolean tag");
      case 0x01U:
        return parse_number(tag, start);
      case 0x02U:
        if (tag != tag_string) {
          return fail(start, engine::error_code::syntax,
                      "invalid BEVE string tag");
        }
        return parse_string_data(start);
      case 0x03U:
        return parse_object(tag, start, depth);
      case 0x04U:
        if (tag == tag_aligned_typed_array) {
          return fail(start, engine::error_code::syntax,
                      "aligned BEVE typed arrays are not supported");
        }
        return parse_typed_array(tag, start, depth);
      case 0x05U:
        return parse_generic_array(tag, start, depth);
      case 0x06U:
        return fail(start, engine::error_code::syntax,
                    "unsupported BEVE extension tag");
      default:
        return fail(start, engine::error_code::syntax,
                    "invalid BEVE value tag");
    }
  }

  parse_result parse_number(std::uint8_t tag, std::size_t start) {
    const unsigned int number_type = (tag >> 3U) & 0x03U;
    const unsigned int width_code = tag >> 5U;
    if (number_type == 3U) {
      return fail(start, engine::error_code::syntax,
                  "invalid BEVE number type");
    }
    if (width_code > 3U) {
      return fail(start, engine::error_code::syntax,
                  "unsupported BEVE number width");
    }
    if (number_type == 0U && width_code != 2U && width_code != 3U) {
      return fail(start, engine::error_code::syntax,
                  "unsupported BEVE floating-point width");
    }
    const std::size_t width = std::size_t{1} << width_code;
    if (input_.size() - position_ < width) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE number");
    }
    const std::uint64_t raw = read_little_endian(position_, width);
    position_ += width;
    if (number_type == 0U) {
      if (width_code == 2U) {
        const auto bits = static_cast<std::uint32_t>(raw);
        const float narrowed = std::bit_cast<float>(bits);
        return builder_.make_double(static_cast<double>(narrowed));
      }
      return builder_.make_double(std::bit_cast<double>(raw));
    }
    if (number_type == 1U) {
      return builder_.make_int64(signed_from_bits(raw, width));
    }
    return make_unsigned_node(raw);
  }

  parse_result parse_string_data(std::size_t start) {
    (void)start;
    engine::result<std::uint64_t> length = read_compressed();
    if (!length) {
      return std::unexpected<engine::error>{std::move(length.error())};
    }
    if (*length > document_length_limit) {
      return fail(position_, engine::error_code::out_of_range,
                  "BEVE string exceeds the document length limit");
    }
    if (*length > input_.size() - position_) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE string");
    }
    const std::size_t data_start = position_;
    const std::size_t count = static_cast<std::size_t>(*length);
    if (options_.validate_utf8 &&
        !valid_utf8(input_.substr(data_start, count))) {
      return fail(data_start, engine::error_code::invalid_utf8,
                  "invalid UTF-8 in BEVE string");
    }
    position_ += count;
    return builder_.make_string(input_.substr(data_start, count));
  }

  struct member_ref {
    std::string_view key;
    std::uint32_t value;
  };

  parse_result parse_object(std::uint8_t tag, std::size_t start,
                            std::size_t depth) {
    if (tag != tag_object) {
      return fail(start, engine::error_code::syntax,
                  "unsupported BEVE object key type");
    }
    if (depth >= max_depth_) {
      return fail(start, engine::error_code::max_depth,
                  "maximum nesting depth exceeded");
    }
    engine::result<std::uint64_t> count = read_compressed();
    if (!count) {
      return std::unexpected<engine::error>{std::move(count.error())};
    }
    // Every member needs at least one byte for the key length and one byte
    // for the value tag. Reject impossible counts before iterating.
    if (*count > (input_.size() - position_) / 2U) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE object");
    }
    std::vector<member_ref> members;
    std::unordered_map<std::string_view, std::size_t> seen;
    for (std::uint64_t index = 0; index < *count; ++index) {
      const std::size_t key_header = position_;
      engine::result<std::uint64_t> key_length = read_compressed();
      if (!key_length) {
        return std::unexpected<engine::error>{std::move(key_length.error())};
      }
      if (*key_length > document_length_limit) {
        return fail(position_, engine::error_code::out_of_range,
                    "BEVE object key exceeds the document length limit");
      }
      if (*key_length > input_.size() - position_) {
        return fail(input_.size(), engine::error_code::unexpected_eof,
                    "truncated BEVE object key");
      }
      const std::size_t key_size = static_cast<std::size_t>(*key_length);
      const std::size_t key_start = position_;
      const std::string_view key = input_.substr(key_start, key_size);
      if (options_.validate_utf8 && !valid_utf8(key)) {
        return fail(key_start, engine::error_code::invalid_utf8,
                    "invalid UTF-8 in BEVE object key");
      }
      position_ += key_size;
      parse_result value = parse_value(depth + 1U);
      if (!value) {
        return std::unexpected<engine::error>{std::move(value.error())};
      }
      const auto existing = seen.find(key);
      if (existing != seen.end()) {
        if (options_.duplicates ==
            engine::format::duplicate_keys::reject) {
          return fail(key_header, engine::error_code::duplicate_key,
                      "duplicate object key");
        }
        if (options_.duplicates ==
            engine::format::duplicate_keys::last_wins) {
          members[existing->second].value = *value;
        }
        continue;
      }
      seen.emplace(key, members.size());
      members.push_back(member_ref{key, *value});
    }
    std::vector<engine::builder::object_entry> entries;
    entries.reserve(members.size());
    for (const member_ref& member : members) {
      entries.push_back(engine::builder::object_entry{member.key, member.value});
    }
    return builder_.make_object(std::move(entries));
  }

  parse_result parse_generic_array(std::uint8_t tag, std::size_t start,
                                   std::size_t depth) {
    if (tag != tag_generic_array) {
      return fail(start, engine::error_code::syntax,
                  "invalid BEVE generic array tag");
    }
    if (depth >= max_depth_) {
      return fail(start, engine::error_code::max_depth,
                  "maximum nesting depth exceeded");
    }
    engine::result<std::uint64_t> count = read_compressed();
    if (!count) {
      return std::unexpected<engine::error>{std::move(count.error())};
    }
    if (*count > input_.size() - position_) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE generic array");
    }
    std::vector<std::uint32_t> elements;
    for (std::uint64_t index = 0; index < *count; ++index) {
      parse_result element = parse_value(depth + 1U);
      if (!element) {
        return std::unexpected<engine::error>{std::move(element.error())};
      }
      elements.push_back(*element);
    }
    return builder_.make_array(std::move(elements));
  }

  parse_result parse_typed_array(std::uint8_t tag, std::size_t start,
                                 std::size_t depth) {
    if (depth >= max_depth_) {
      return fail(start, engine::error_code::max_depth,
                  "maximum nesting depth exceeded");
    }
    const unsigned int element_type = (tag >> 3U) & 0x03U;
    const unsigned int mode = tag >> 5U;
    if (element_type == 3U) {
      if (mode == 0U) {
        return parse_bool_array(start);
      }
      if (mode == 1U) {
        return parse_string_array(start);
      }
      return fail(start, engine::error_code::syntax,
                  "unsupported BEVE typed array element type");
    }
    if (element_type == 0U && mode != 2U && mode != 3U) {
      return fail(start, engine::error_code::syntax,
                  "unsupported BEVE typed array element type");
    }
    const std::size_t width = std::size_t{1} << mode;
    engine::result<std::uint64_t> count = read_compressed();
    if (!count) {
      return std::unexpected<engine::error>{std::move(count.error())};
    }
    if (*count > (input_.size() - position_) / width) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE typed array");
    }
    std::vector<std::uint32_t> elements;
    for (std::uint64_t index = 0; index < *count; ++index) {
      const std::uint64_t raw = read_little_endian(position_, width);
      position_ += width;
      if (element_type == 0U) {
        if (mode == 2U) {
          const float narrowed =
              std::bit_cast<float>(static_cast<std::uint32_t>(raw));
          elements.push_back(
              builder_.make_double(static_cast<double>(narrowed)));
        } else {
          elements.push_back(
              builder_.make_double(std::bit_cast<double>(raw)));
        }
      } else if (element_type == 1U) {
        elements.push_back(builder_.make_int64(signed_from_bits(raw, width)));
      } else {
        engine::result<std::uint32_t> node = make_unsigned_node(raw);
        if (!node) {
          return std::unexpected<engine::error>{std::move(node.error())};
        }
        elements.push_back(*node);
      }
    }
    return builder_.make_array(std::move(elements));
  }

  parse_result parse_bool_array(std::size_t start) {
    (void)start;
    engine::result<std::uint64_t> count = read_compressed();
    if (!count) {
      return std::unexpected<engine::error>{std::move(count.error())};
    }
    if (*count > compressed_int_safety_limit) {
      return fail(position_, engine::error_code::out_of_range,
                  "BEVE boolean array exceeds the 2^48 safety limit");
    }
    const std::uint64_t byte_count = (*count + 7U) / 8U;
    if (byte_count > input_.size() - position_) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE boolean array");
    }
    const std::size_t data_start = position_;
    if (*count % 8U != 0U) {
      const auto last =
          peek(data_start + static_cast<std::size_t>(byte_count) - 1U);
      const unsigned int used_bits = static_cast<unsigned int>(*count % 8U);
      const auto padding_mask =
          static_cast<std::uint8_t>(0xFFU << used_bits);
      if (static_cast<unsigned int>(last & padding_mask) != 0U) {
        return fail(data_start + static_cast<std::size_t>(byte_count) - 1U,
                    engine::error_code::syntax,
                    "invalid BEVE boolean array padding");
      }
    }
    std::vector<std::uint32_t> elements;
    for (std::uint64_t index = 0; index < *count; ++index) {
      const std::size_t byte_offset =
          data_start + static_cast<std::size_t>(index / 8U);
      const auto bit = static_cast<unsigned int>(index % 8U);
      const bool value =
          (((static_cast<unsigned int>(peek(byte_offset)) >> bit) & 0x01U) !=
           0U);
      elements.push_back(builder_.make_bool(value));
    }
    position_ = data_start + static_cast<std::size_t>(byte_count);
    return builder_.make_array(std::move(elements));
  }

  parse_result parse_string_array(std::size_t start) {
    (void)start;
    engine::result<std::uint64_t> count = read_compressed();
    if (!count) {
      return std::unexpected<engine::error>{std::move(count.error())};
    }
    if (*count > input_.size() - position_) {
      return fail(input_.size(), engine::error_code::unexpected_eof,
                  "truncated BEVE string array");
    }
    std::vector<std::uint32_t> elements;
    for (std::uint64_t index = 0; index < *count; ++index) {
      engine::result<std::uint64_t> length = read_compressed();
      if (!length) {
        return std::unexpected<engine::error>{std::move(length.error())};
      }
      if (*length > document_length_limit) {
        return fail(position_, engine::error_code::out_of_range,
                    "BEVE string exceeds the document length limit");
      }
      if (*length > input_.size() - position_) {
        return fail(input_.size(), engine::error_code::unexpected_eof,
                    "truncated BEVE string array element");
      }
      const std::size_t data_start = position_;
      const std::size_t size = static_cast<std::size_t>(*length);
      if (options_.validate_utf8 &&
          !valid_utf8(input_.substr(data_start, size))) {
        return fail(data_start, engine::error_code::invalid_utf8,
                    "invalid UTF-8 in BEVE string array element");
      }
      position_ += size;
      elements.push_back(builder_.make_string(input_.substr(data_start, size)));
    }
    return builder_.make_array(std::move(elements));
  }

  std::string_view input_;
  engine::format::parse_options options_;
  std::size_t max_depth_ = 0;
  std::size_t position_ = 0;
  engine::builder builder_;
};

}  // namespace detail

inline engine::result<engine::document> parse(
    std::string_view input, engine::format::parse_options options) {
  detail::parser state{input, options};
  return state.run();
}

}  // namespace reflect::beve::parser
