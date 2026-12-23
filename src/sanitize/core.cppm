module;

#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <vector>

export module reflect.sanitize.core;


export namespace reflect::sanitize::core {

// Numeric values match reflect::node_kind and reflect::json::scanner::token_kind.
enum class node_kind : std::uint8_t {
  null_value,
  boolean,
  integer,
  floating,
  string,
  array,
  object,
};

// Sentinel used in diagnostic fields when a dimension is not applicable.
inline constexpr std::size_t no_value = std::numeric_limits<std::size_t>::max();

enum class category : std::uint8_t {
  address,
  temporal,
  arithmetic,
  type,
  reflect,
};

inline constexpr std::string_view category_name(category value) noexcept {
  switch (value) {
    case category::address:
      return "address";
    case category::temporal:
      return "temporal";
    case category::arithmetic:
      return "arithmetic";
    case category::type:
      return "type";
    case category::reflect:
      return "reflect";
  }
  return "unknown";
}

// Stable numeric codes. Values are never reused once assigned.
enum class code : std::uint16_t {
  text_offset_out_of_range = 1000,
  text_range_out_of_bounds,
  dom_root_out_of_range,
  dom_node_zero_not_null,
  dom_node_kind_invalid,
  dom_flag_invalid,
  dom_node_range_out_of_bounds,
  dom_child_index_out_of_range,
  dom_key_offset_out_of_range,
  dom_key_range_out_of_bounds,
  tape_empty,
  tape_kind_invalid,
  tape_range_invalid,
  tape_offset_out_of_range,
  tape_delimiter_mismatch,
  tape_literal_invalid,
  tape_subtree_range_invalid,
  tape_child_count_mismatch,
  tape_object_member_invalid,
  tape_depth_limit,
  tape_trailing_tokens,
  utf8_truncated,
  utf8_invalid_lead,
  utf8_invalid_continuation,
  utf8_overlong,
  utf8_surrogate,
  utf8_codepoint_out_of_range,
};

inline constexpr std::string_view code_name(code value) noexcept {
  switch (value) {
    case code::text_offset_out_of_range:
      return "text_offset_out_of_range";
    case code::text_range_out_of_bounds:
      return "text_range_out_of_bounds";
    case code::dom_root_out_of_range:
      return "dom_root_out_of_range";
    case code::dom_node_zero_not_null:
      return "dom_node_zero_not_null";
    case code::dom_node_kind_invalid:
      return "dom_node_kind_invalid";
    case code::dom_flag_invalid:
      return "dom_flag_invalid";
    case code::dom_node_range_out_of_bounds:
      return "dom_node_range_out_of_bounds";
    case code::dom_child_index_out_of_range:
      return "dom_child_index_out_of_range";
    case code::dom_key_offset_out_of_range:
      return "dom_key_offset_out_of_range";
    case code::dom_key_range_out_of_bounds:
      return "dom_key_range_out_of_bounds";
    case code::tape_empty:
      return "tape_empty";
    case code::tape_kind_invalid:
      return "tape_kind_invalid";
    case code::tape_range_invalid:
      return "tape_range_invalid";
    case code::tape_offset_out_of_range:
      return "tape_offset_out_of_range";
    case code::tape_delimiter_mismatch:
      return "tape_delimiter_mismatch";
    case code::tape_literal_invalid:
      return "tape_literal_invalid";
    case code::tape_subtree_range_invalid:
      return "tape_subtree_range_invalid";
    case code::tape_child_count_mismatch:
      return "tape_child_count_mismatch";
    case code::tape_object_member_invalid:
      return "tape_object_member_invalid";
    case code::tape_depth_limit:
      return "tape_depth_limit";
    case code::tape_trailing_tokens:
      return "tape_trailing_tokens";
    case code::utf8_truncated:
      return "utf8_truncated";
    case code::utf8_invalid_lead:
      return "utf8_invalid_lead";
    case code::utf8_invalid_continuation:
      return "utf8_invalid_continuation";
    case code::utf8_overlong:
      return "utf8_overlong";
    case code::utf8_surrogate:
      return "utf8_surrogate";
    case code::utf8_codepoint_out_of_range:
      return "utf8_codepoint_out_of_range";
  }
  return "unknown";
}

inline constexpr category category_of(code) noexcept {
  return category::reflect;
}

// Fields use no_value when they do not apply. index is the position of the
// offending table entry, offset/length describe a byte range or offending
// scalar, and limit is the actual bound that was exceeded.
struct diagnostic {
  code code_id = code::text_offset_out_of_range;
  std::size_t index = no_value;
  std::size_t offset = no_value;
  std::size_t length = no_value;
  std::size_t limit = no_value;
  std::string_view detail{};
};

using validation_result = std::expected<void, diagnostic>;

[[nodiscard]] inline validation_result check_text_range(
    std::size_t arena_size, std::uint32_t offset,
    std::uint32_t length) noexcept {
  const std::size_t start = static_cast<std::size_t>(offset);
  const std::size_t extent = static_cast<std::size_t>(length);
  if (start > arena_size) {
    return std::unexpected(diagnostic{code::text_offset_out_of_range, no_value,
                                      start, extent, arena_size,
                                      "text offset exceeds arena size"});
  }
  if (extent > arena_size - start) {
    return std::unexpected(diagnostic{code::text_range_out_of_bounds, no_value,
                                      start, extent, arena_size,
                                      "text range exceeds arena size"});
  }
  return {};
}

struct node_witness {
  node_kind type = node_kind::null_value;
  bool flag = false;
  std::uint32_t offset = 0;
  std::uint32_t length = 0;
};

struct member_witness {
  std::uint32_t key_offset = 0;
  std::uint32_t key_length = 0;
  std::uint32_t value_index = 0;
};

struct dom_witness {
  std::span<const node_witness> nodes;
  std::span<const std::uint32_t> elements;
  std::span<const member_witness> members;
  std::size_t text_size = 0;
  std::uint32_t root_index = 0;
};

// Validate a flat document witness in fixed order: degenerate empty
// document, root index, node zero, then nodes, elements, and members in
// ascending table order.
[[nodiscard]] inline validation_result check_dom(
    const dom_witness& witness) noexcept {
  if (witness.nodes.empty()) {
    return {};
  }
  const std::size_t node_total = witness.nodes.size();
  const std::size_t root = static_cast<std::size_t>(witness.root_index);
  if (root >= node_total) {
    return std::unexpected(diagnostic{code::dom_root_out_of_range, no_value,
                                      root, no_value, node_total,
                                      "root index exceeds node table"});
  }
  if (witness.nodes[0].type != node_kind::null_value) {
    return std::unexpected(diagnostic{code::dom_node_zero_not_null, 0,
                                      no_value, no_value, node_total,
                                      "node zero must be null"});
  }
  constexpr std::uint8_t max_kind =
      static_cast<std::uint8_t>(node_kind::object);
  for (std::size_t index = 0; index < node_total; ++index) {
    const node_witness& node = witness.nodes[index];
    const std::uint8_t raw_kind = static_cast<std::uint8_t>(node.type);
    if (raw_kind > max_kind) {
      return std::unexpected(diagnostic{code::dom_node_kind_invalid, index,
                                        raw_kind, no_value,
                                        static_cast<std::size_t>(max_kind),
                                        "node kind is outside the kind enum"});
    }
    if (node.flag && node.type != node_kind::boolean &&
        node.type != node_kind::floating) {
      return std::unexpected(diagnostic{code::dom_flag_invalid, index,
                                        no_value, no_value, no_value,
                                        "flag is only defined for boolean and "
                                        "raw floating nodes"});
    }
    const std::size_t start = static_cast<std::size_t>(node.offset);
    const std::size_t extent = static_cast<std::size_t>(node.length);
    switch (node.type) {
      case node_kind::string:
      case node_kind::array:
      case node_kind::object:
      case node_kind::floating: {
        if (node.type == node_kind::floating && !node.flag) {
          break;
        }
        std::size_t total = witness.text_size;
        const char* detail = "node text range exceeds text arena";
        if (node.type == node_kind::array) {
          total = witness.elements.size();
          detail = "array slice exceeds element table";
        } else if (node.type == node_kind::object) {
          total = witness.members.size();
          detail = "object slice exceeds member table";
        } else if (node.type == node_kind::floating) {
          detail = "raw floating token range exceeds text arena";
        }
        if (start > total || extent > total - start) {
          return std::unexpected(diagnostic{
              code::dom_node_range_out_of_bounds, index, start, extent, total,
              detail});
        }
        break;
      }
      case node_kind::null_value:
      case node_kind::boolean:
      case node_kind::integer:
        break;
    }
  }
  for (std::size_t index = 0; index < witness.elements.size(); ++index) {
    const std::size_t child =
        static_cast<std::size_t>(witness.elements[index]);
    if (child >= node_total) {
      return std::unexpected(diagnostic{
          code::dom_child_index_out_of_range, index, child, no_value,
          node_total, "element child index exceeds node table"});
    }
  }
  for (std::size_t index = 0; index < witness.members.size(); ++index) {
    const member_witness& member = witness.members[index];
    const std::size_t key_offset =
        static_cast<std::size_t>(member.key_offset);
    const std::size_t key_length =
        static_cast<std::size_t>(member.key_length);
    if (key_offset > witness.text_size) {
      return std::unexpected(diagnostic{
          code::dom_key_offset_out_of_range, index, key_offset, key_length,
          witness.text_size, "member key offset exceeds text arena"});
    }
    if (key_length > witness.text_size - key_offset) {
      return std::unexpected(diagnostic{
          code::dom_key_range_out_of_bounds, index, key_offset, key_length,
          witness.text_size, "member key range exceeds text arena"});
    }
    const std::size_t value_index =
        static_cast<std::size_t>(member.value_index);
    if (value_index >= node_total) {
      return std::unexpected(diagnostic{
          code::dom_child_index_out_of_range, index, value_index, no_value,
          node_total, "member value index exceeds node table"});
    }
  }
  return {};
}

enum class tape_kind : std::uint8_t {
  null_value,
  false_value,
  true_value,
  number,
  string,
  string_escaped,
  array,
  object,
};

struct tape_token {
  std::uint32_t begin = 0;
  std::uint32_t end = 0;
  std::uint32_t subtree_end = 0;
  std::uint32_t count = 0;
  tape_kind kind = tape_kind::null_value;
};

namespace tape_detail {

struct frame {
  std::size_t token_index = 0;
  std::size_t expected_end = 0;
  std::size_t children = 0;
  bool object = false;
};

}  // namespace tape_detail

// Validate preorder tape metadata against the source input. The token layout
// matches scanner::token: scalar and string ranges cover the full lexeme,
// containers cover both delimiters, subtree_end is one past the subtree, and
// count is the direct element or member count.
[[nodiscard]] inline validation_result check_tape(
    std::span<const tape_token> tokens, std::string_view input,
    std::size_t max_depth = 512) noexcept {
  if (tokens.empty()) {
    return std::unexpected(diagnostic{code::tape_empty, no_value, no_value,
                                      no_value, no_value, "tape is empty"});
  }
  const std::size_t token_total = tokens.size();
  const std::size_t input_size = input.size();
  const auto is_container = [](tape_kind kind) noexcept {
    return kind == tape_kind::array || kind == tape_kind::object;
  };
  const auto is_string = [](tape_kind kind) noexcept {
    return kind == tape_kind::string || kind == tape_kind::string_escaped;
  };
  const auto bytes_equal = [&](std::size_t start,
                               std::string_view literal) noexcept {
    if (literal.size() > input_size - start) {
      return false;
    }
    for (std::size_t index = 0; index < literal.size(); ++index) {
      if (input[start + index] != literal[index]) {
        return false;
      }
    }
    return true;
  };

  std::vector<tape_detail::frame> stack;
  const auto close_finished = [&](std::size_t position)
      -> validation_result {
    while (!stack.empty() && stack.back().expected_end == position) {
      const tape_detail::frame finished = stack.back();
      stack.pop_back();
      const tape_token& owner = tokens[finished.token_index];
      if (finished.object) {
        if ((finished.children % 2U) != 0U) {
          return std::unexpected(diagnostic{
              code::tape_object_member_invalid, finished.token_index,
              finished.children, no_value,
              static_cast<std::size_t>(owner.count),
              "object contains a key without a value"});
        }
        const std::size_t members = finished.children / 2U;
        if (members != static_cast<std::size_t>(owner.count)) {
          return std::unexpected(diagnostic{
              code::tape_child_count_mismatch, finished.token_index, members,
              no_value, static_cast<std::size_t>(owner.count),
              "object member count does not match token count"});
        }
      } else if (finished.children !=
                 static_cast<std::size_t>(owner.count)) {
        return std::unexpected(diagnostic{
            code::tape_child_count_mismatch, finished.token_index,
            finished.children, no_value,
            static_cast<std::size_t>(owner.count),
            "array element count does not match token count"});
      }
    }
    return {};
  };

  for (std::size_t index = 0; index < token_total; ++index) {
    validation_result closed = close_finished(index);
    if (!closed) {
      return closed;
    }
    const tape_token& token = tokens[index];
    const std::uint8_t raw_kind = static_cast<std::uint8_t>(token.kind);
    constexpr std::uint8_t max_kind =
        static_cast<std::uint8_t>(tape_kind::object);
    if (raw_kind > max_kind) {
      return std::unexpected(diagnostic{code::tape_kind_invalid, index,
                                        raw_kind, no_value,
                                        static_cast<std::size_t>(max_kind),
                                        "token kind is outside the kind enum"});
    }
    if (index != 0 && stack.empty()) {
      return std::unexpected(diagnostic{
          code::tape_trailing_tokens, index,
          static_cast<std::size_t>(token.begin), no_value, token_total,
          "token appears after the root subtree"});
    }
    const std::size_t begin = static_cast<std::size_t>(token.begin);
    const std::size_t end = static_cast<std::size_t>(token.end);
    if (begin > end) {
      return std::unexpected(diagnostic{
          code::tape_range_invalid, index, begin, no_value, end,
          "token end precedes begin"});
    }
    if (end > input_size) {
      return std::unexpected(diagnostic{
          code::tape_offset_out_of_range, index, end, no_value, input_size,
          "token end exceeds input size"});
    }
    if (end == begin) {
      return std::unexpected(diagnostic{code::tape_range_invalid, index, begin,
                                        no_value, end,
                                        "token range is empty"});
    }
    const std::size_t extent = end - begin;
    if (is_container(token.kind)) {
      if (extent < 2U) {
        return std::unexpected(diagnostic{
            code::tape_range_invalid, index, begin, extent, 2,
            "container range is shorter than both delimiters"});
      }
      const char open = token.kind == tape_kind::array ? '[' : '{';
      const char close = token.kind == tape_kind::array ? ']' : '}';
      if (input[begin] != open || input[end - 1U] != close) {
        return std::unexpected(diagnostic{
            code::tape_delimiter_mismatch, index, begin, extent, end,
            "container token does not match its delimiters"});
      }
      const std::size_t subtree =
          static_cast<std::size_t>(token.subtree_end);
      if (subtree <= index || subtree > token_total) {
        return std::unexpected(diagnostic{
            code::tape_subtree_range_invalid, index, subtree, no_value,
            token_total, "container subtree_end is outside the tape"});
      }
      if (stack.size() >= max_depth) {
        return std::unexpected(diagnostic{
            code::tape_depth_limit, index, stack.size(), no_value, max_depth,
            "container nesting exceeds the depth limit"});
      }
      if (!stack.empty() && subtree > stack.back().expected_end) {
        return std::unexpected(diagnostic{
            code::tape_subtree_range_invalid, index, subtree, no_value,
            stack.back().expected_end,
            "container subtree exceeds its parent subtree"});
      }
    } else if (is_string(token.kind)) {
      if (extent < 2U) {
        return std::unexpected(diagnostic{
            code::tape_range_invalid, index, begin, extent, 2,
            "string lexeme is shorter than two quotes"});
      }
      if (input[begin] != '"' || input[end - 1U] != '"') {
        return std::unexpected(diagnostic{
            code::tape_literal_invalid, index, begin, extent, end,
            "string token is not enclosed by quotes"});
      }
    } else {
      bool valid_literal = true;
      std::string_view detail = "scalar token shape is invalid";
      switch (token.kind) {
        case tape_kind::null_value:
          valid_literal = extent == 4U && bytes_equal(begin, "null");
          detail = "null token must be the exact literal null";
          break;
        case tape_kind::true_value:
          valid_literal = extent == 4U && bytes_equal(begin, "true");
          detail = "true token must be the exact literal true";
          break;
        case tape_kind::false_value:
          valid_literal = extent == 5U && bytes_equal(begin, "false");
          detail = "false token must be the exact literal false";
          break;
        case tape_kind::number: {
          const char first = input[begin];
          valid_literal =
              first == '-' || (first >= '0' && first <= '9');
          detail = "number token must start with a sign or digit";
          break;
        }
        case tape_kind::string:
        case tape_kind::string_escaped:
        case tape_kind::array:
        case tape_kind::object:
          break;
      }
      if (!valid_literal) {
        return std::unexpected(diagnostic{code::tape_literal_invalid, index,
                                          begin, extent, end, detail});
      }
    }
    if (!stack.empty()) {
      tape_detail::frame& parent = stack.back();
      if (parent.object && (parent.children % 2U) == 0U &&
          !is_string(token.kind)) {
        return std::unexpected(diagnostic{
            code::tape_object_member_invalid, index, begin, extent, end,
            "object member key must be a string token"});
      }
      ++parent.children;
    }
    if (is_container(token.kind)) {
      stack.push_back(tape_detail::frame{
          index, static_cast<std::size_t>(token.subtree_end), 0,
          token.kind == tape_kind::object});
    }
  }
  validation_result trailing = close_finished(token_total);
  if (!trailing) {
    return trailing;
  }
  if (!stack.empty()) {
    return std::unexpected(diagnostic{
        code::tape_subtree_range_invalid, stack.back().token_index,
        stack.back().expected_end, no_value, token_total,
        "container subtree extends past the tape"});
  }
  return {};
}

// RFC 3629 UTF-8 validation. offset is the sequence start, index is the
// offending byte, and limit is the input size.
[[nodiscard]] inline validation_result check_utf8(
    std::string_view text) noexcept {
  const std::size_t size = text.size();
  const auto byte_at = [&](std::size_t position) noexcept {
    return static_cast<unsigned char>(text[position]);
  };
  const auto is_continuation = [](unsigned char byte) noexcept {
    return byte >= 0x80U && byte <= 0xBFU;
  };
  std::size_t position = 0;
  while (position < size) {
    const unsigned char lead = byte_at(position);
    if (lead < 0x80U) {
      ++position;
      continue;
    }
    if (lead >= 0x80U && lead <= 0xBFU) {
      return std::unexpected(diagnostic{code::utf8_invalid_lead, position,
                                        position, no_value, size,
                                        "unexpected continuation byte"});
    }
    if (lead == 0xC0U || lead == 0xC1U) {
      return std::unexpected(diagnostic{code::utf8_overlong, position,
                                        position, no_value, size,
                                        "overlong two-byte lead"});
    }
    if (lead >= 0xF5U) {
      return std::unexpected(diagnostic{
          code::utf8_codepoint_out_of_range, position, position, no_value,
          size, "lead byte encodes a code point above U+10FFFF"});
    }
    if (lead >= 0xC2U && lead <= 0xDFU) {
      if (size - position < 2U) {
        return std::unexpected(diagnostic{code::utf8_truncated, position,
                                          position, no_value, size,
                                          "truncated two-byte sequence"});
      }
      if (!is_continuation(byte_at(position + 1U))) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 1U, position,
            no_value, size, "invalid two-byte continuation"});
      }
      position += 2U;
      continue;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
      if (size - position < 3U) {
        return std::unexpected(diagnostic{code::utf8_truncated, position,
                                          position, no_value, size,
                                          "truncated three-byte sequence"});
      }
      const unsigned char second = byte_at(position + 1U);
      if (!is_continuation(second)) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 1U, position,
            no_value, size, "invalid three-byte continuation"});
      }
      if (lead == 0xE0U && second < 0xA0U) {
        return std::unexpected(diagnostic{code::utf8_overlong, position,
                                          position, no_value, size,
                                          "overlong three-byte sequence"});
      }
      if (lead == 0xEDU && second > 0x9FU) {
        return std::unexpected(diagnostic{code::utf8_surrogate, position,
                                          position, no_value, size,
                                          "surrogate code point"});
      }
      if (!is_continuation(byte_at(position + 2U))) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 2U, position,
            no_value, size, "invalid three-byte continuation"});
      }
      position += 3U;
      continue;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
      if (size - position < 4U) {
        return std::unexpected(diagnostic{code::utf8_truncated, position,
                                          position, no_value, size,
                                          "truncated four-byte sequence"});
      }
      const unsigned char second = byte_at(position + 1U);
      if (!is_continuation(second)) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 1U, position,
            no_value, size, "invalid four-byte continuation"});
      }
      if (lead == 0xF0U && second < 0x90U) {
        return std::unexpected(diagnostic{code::utf8_overlong, position,
                                          position, no_value, size,
                                          "overlong four-byte sequence"});
      }
      if (lead == 0xF4U && second > 0x8FU) {
        return std::unexpected(diagnostic{
            code::utf8_codepoint_out_of_range, position, position, no_value,
            size, "four-byte sequence exceeds U+10FFFF"});
      }
      if (!is_continuation(byte_at(position + 2U))) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 2U, position,
            no_value, size, "invalid four-byte continuation"});
      }
      if (!is_continuation(byte_at(position + 3U))) {
        return std::unexpected(diagnostic{
            code::utf8_invalid_continuation, position + 3U, position,
            no_value, size, "invalid four-byte continuation"});
      }
      position += 4U;
      continue;
    }
    return std::unexpected(diagnostic{code::utf8_invalid_lead, position,
                                      position, no_value, size,
                                      "invalid UTF-8 lead byte"});
  }
  return {};
}

struct report_entry {
  std::uint64_t sequence = 0;
  std::uint32_t site_id = 0;
  diagnostic error;
};

class report_builder {
 public:
  explicit report_builder(std::size_t limit = 256) : limit_(limit) {}

  void add(std::uint32_t site_id, const diagnostic& error) {
    const std::uint64_t sequence = next_sequence_;
    ++next_sequence_;
    for (const report_entry& existing : entries_) {
      if (existing.site_id == site_id &&
          existing.error.code_id == error.code_id &&
          existing.error.index == error.index &&
          existing.error.offset == error.offset &&
          existing.error.length == error.length &&
          existing.error.limit == error.limit &&
          existing.error.detail == error.detail) {
        ++dropped_;
        return;
      }
    }
    if (entries_.size() >= limit_) {
      ++dropped_;
      return;
    }
    entries_.push_back(report_entry{sequence, site_id, error});
  }

  const std::vector<report_entry>& entries() const noexcept {
    return entries_;
  }

  std::size_t dropped_count() const noexcept { return dropped_; }

  std::size_t limit() const noexcept { return limit_; }

 private:
  std::vector<report_entry> entries_;
  std::size_t limit_ = 256;
  std::uint64_t next_sequence_ = 0;
  std::size_t dropped_ = 0;
};

namespace report_detail {

inline void append_optional_size(std::string& out, std::size_t value) {
  if (value == no_value) {
    out += "null";
    return;
  }
  out += std::to_string(value);
}

inline void append_escaped(std::string& out, std::string_view text) {
  constexpr char hex[] = "0123456789abcdef";
  out.push_back('"');
  for (const char character : text) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte == '"') {
      out += "\\\"";
    } else if (byte == '\\') {
      out += "\\\\";
    } else if (byte == '\n') {
      out += "\\n";
    } else if (byte == '\r') {
      out += "\\r";
    } else if (byte == '\t') {
      out += "\\t";
    } else if (byte < 0x20U || byte >= 0x7FU) {
      out += "\\u00";
      out.push_back(hex[(byte >> 4U) & 0x0FU]);
      out.push_back(hex[byte & 0x0FU]);
    } else {
      out.push_back(character);
    }
  }
  out.push_back('"');
}

inline std::string render_report_json_impl(const report_builder& report,
                                           bool include_mode,
                                           std::string_view mode,
                                           std::size_t input_size) {
  std::string out;
  out += "{\"schema\":\"reflectsan.report.v1\",";
  if (include_mode) {
    out += "\"mode\":";
    append_escaped(out, mode);
    out.push_back(',');
  }
  out += "\"input_size\":";
  append_optional_size(out, input_size);
  out += ",\"error_count\":";
  out += std::to_string(report.entries().size());
  out += ",\"dropped_count\":";
  out += std::to_string(report.dropped_count());
  out += ",\"errors\":[";
  bool first = true;
  for (const report_entry& entry : report.entries()) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    const diagnostic& error = entry.error;
    out += "{\"sequence\":";
    out += std::to_string(entry.sequence);
    out += ",\"site_id\":";
    out += std::to_string(entry.site_id);
    out += ",\"category\":";
    append_escaped(out, category_name(category_of(error.code_id)));
    out += ",\"code\":";
    out += std::to_string(static_cast<unsigned int>(error.code_id));
    out += ",\"name\":";
    append_escaped(out, code_name(error.code_id));
    out += ",\"index\":";
    append_optional_size(out, error.index);
    out += ",\"offset\":";
    append_optional_size(out, error.offset);
    out += ",\"length\":";
    append_optional_size(out, error.length);
    out += ",\"limit\":";
    append_optional_size(out, error.limit);
    out += ",\"detail\":";
    append_escaped(out, error.detail);
    out.push_back('}');
  }
  out += "]}\n";
  return out;
}

}  // namespace report_detail

inline std::string render_report_json(const report_builder& report,
                                      std::size_t input_size = no_value) {
  return report_detail::render_report_json_impl(report, false, {}, input_size);
}

// Runtime report form includes the selected mode after schema in fixed field
// order. The mode string is echoed verbatim from normalized runtime options.
inline std::string render_report_json_with_mode(
    const report_builder& report, std::string_view mode,
    std::size_t input_size = no_value) {
  return report_detail::render_report_json_impl(report, true, mode, input_size);
}

}  // namespace reflect::sanitize::core
