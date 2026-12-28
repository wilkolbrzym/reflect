module;

#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <new>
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
  config,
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
    case category::config:
      return "config";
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
  parser_pos_out_of_bounds,
  parser_source_base_overflow,
  parser_pending_index_invalid,
  parser_depth_exceeded,
  ondemand_token_pointer_invalid,
  ondemand_token_index_invalid,
  ondemand_decoded_invalid_utf8,
  ondemand_depth_walk_invalid,
  patch_path_decode_invalid,
  patch_frame_next_out_of_range,
  patch_index_overflow,
  patch_copy_node_invalid,
  stream_segment_bounds_invalid,
  stream_rebase_overflow,
  stream_document_index_invalid,
  builder_mark_nonmonotonic,
  builder_node_index_overflow,
  builder_pool_class_invalid,
  builder_size_truncated,
  simd_block_bounds_invalid,
  simd_mask_count_mismatch,
  arena_epoch_mismatch,
  escape_decode_invalid,
  shadow_null_access = 2000,
  shadow_misaligned_access,
  shadow_out_of_bounds,
  shadow_unmapped_access,
  shadow_provenance_mismatch,
  shadow_overlapping_allocation,
  shadow_invalid_region,
  shadow_invalid_provenance_kind,
  shadow_use_after_free = 3000,
  shadow_double_free,
  shadow_invalid_free,
  shadow_mismatched_free,
  shadow_use_after_scope,
  shadow_use_after_return,
  shadow_quarantine_access,
  shadow_stale_generation,
  config_unknown_option = 6000,
  config_duplicate_conflicting_option,
  config_invalid_value,
  config_missing_value,
  config_seed_rejected,
  config_artifact_dir_required,
  config_mode_mismatch,
  config_abi_mismatch,
  runtime_internal_failure,
  runtime_allocation_table_overflow,
  runtime_quarantine_overflow,
  runtime_provenance_overflow,
  runtime_shadow_window_overflow,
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
    case code::parser_pos_out_of_bounds:
      return "parser_pos_out_of_bounds";
    case code::parser_source_base_overflow:
      return "parser_source_base_overflow";
    case code::parser_pending_index_invalid:
      return "parser_pending_index_invalid";
    case code::parser_depth_exceeded:
      return "parser_depth_exceeded";
    case code::ondemand_token_pointer_invalid:
      return "ondemand_token_pointer_invalid";
    case code::ondemand_token_index_invalid:
      return "ondemand_token_index_invalid";
    case code::ondemand_decoded_invalid_utf8:
      return "ondemand_decoded_invalid_utf8";
    case code::ondemand_depth_walk_invalid:
      return "ondemand_depth_walk_invalid";
    case code::patch_path_decode_invalid:
      return "patch_path_decode_invalid";
    case code::patch_frame_next_out_of_range:
      return "patch_frame_next_out_of_range";
    case code::patch_index_overflow:
      return "patch_index_overflow";
    case code::patch_copy_node_invalid:
      return "patch_copy_node_invalid";
    case code::stream_segment_bounds_invalid:
      return "stream_segment_bounds_invalid";
    case code::stream_rebase_overflow:
      return "stream_rebase_overflow";
    case code::stream_document_index_invalid:
      return "stream_document_index_invalid";
    case code::builder_mark_nonmonotonic:
      return "builder_mark_nonmonotonic";
    case code::builder_node_index_overflow:
      return "builder_node_index_overflow";
    case code::builder_pool_class_invalid:
      return "builder_pool_class_invalid";
    case code::builder_size_truncated:
      return "builder_size_truncated";
    case code::simd_block_bounds_invalid:
      return "simd_block_bounds_invalid";
    case code::simd_mask_count_mismatch:
      return "simd_mask_count_mismatch";
    case code::arena_epoch_mismatch:
      return "arena_epoch_mismatch";
    case code::escape_decode_invalid:
      return "escape_decode_invalid";
    case code::shadow_null_access:
      return "shadow_null_access";
    case code::shadow_misaligned_access:
      return "shadow_misaligned_access";
    case code::shadow_out_of_bounds:
      return "shadow_out_of_bounds";
    case code::shadow_unmapped_access:
      return "shadow_unmapped_access";
    case code::shadow_provenance_mismatch:
      return "shadow_provenance_mismatch";
    case code::shadow_overlapping_allocation:
      return "shadow_overlapping_allocation";
    case code::shadow_invalid_region:
      return "shadow_invalid_region";
    case code::shadow_invalid_provenance_kind:
      return "shadow_invalid_provenance_kind";
    case code::shadow_use_after_free:
      return "shadow_use_after_free";
    case code::shadow_double_free:
      return "shadow_double_free";
    case code::shadow_invalid_free:
      return "shadow_invalid_free";
    case code::shadow_mismatched_free:
      return "shadow_mismatched_free";
    case code::shadow_use_after_scope:
      return "shadow_use_after_scope";
    case code::shadow_use_after_return:
      return "shadow_use_after_return";
    case code::shadow_quarantine_access:
      return "shadow_quarantine_access";
    case code::shadow_stale_generation:
      return "shadow_stale_generation";
    case code::config_unknown_option:
      return "config_unknown_option";
    case code::config_duplicate_conflicting_option:
      return "config_duplicate_conflicting_option";
    case code::config_invalid_value:
      return "config_invalid_value";
    case code::config_missing_value:
      return "config_missing_value";
    case code::config_seed_rejected:
      return "config_seed_rejected";
    case code::config_artifact_dir_required:
      return "config_artifact_dir_required";
    case code::config_mode_mismatch:
      return "config_mode_mismatch";
    case code::config_abi_mismatch:
      return "config_abi_mismatch";
    case code::runtime_internal_failure:
      return "runtime_internal_failure";
    case code::runtime_allocation_table_overflow:
      return "runtime_allocation_table_overflow";
    case code::runtime_quarantine_overflow:
      return "runtime_quarantine_overflow";
    case code::runtime_provenance_overflow:
      return "runtime_provenance_overflow";
    case code::runtime_shadow_window_overflow:
      return "runtime_shadow_window_overflow";
  }
  return "unknown";
}

// Numeric code ranges are frozen and never reused:
// 1000-1999 reflect witnesses, 2000-2999 address, 3000-3999 temporal,
// 4000-4999 arithmetic, 5000-5999 type, 6000-6999 config/runtime.
inline constexpr category category_of(code value) noexcept {
  const unsigned int numeric = static_cast<unsigned int>(value);
  if (numeric < 2000U) {
    return category::reflect;
  }
  if (numeric < 3000U) {
    return category::address;
  }
  if (numeric < 4000U) {
    return category::temporal;
  }
  if (numeric < 5000U) {
    return category::arithmetic;
  }
  if (numeric < 6000U) {
    return category::type;
  }
  return category::config;
}

struct provenance_entry {
  std::string_view kind{};
  std::uint32_t site_id = 0;
  std::string_view detail{};
};

// Fields use no_value when they do not apply. index is the position of the
// offending table entry, offset/length describe a byte range or offending
// scalar, and limit is the actual bound that was exceeded. path and
// provenance are optional witness context. detail and provenance text are
// copied into report storage when added, so callers may use temporary values.
struct diagnostic {
  code code_id = code::text_offset_out_of_range;
  std::size_t index = no_value;
  std::size_t offset = no_value;
  std::size_t length = no_value;
  std::size_t limit = no_value;
  std::string_view detail{};
  std::string_view path{};
  std::span<const provenance_entry> provenance{};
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

struct parser_witness {
  std::size_t input_size = 0;
  std::size_t position = 0;
  std::uint64_t source_base = 0;
  std::size_t pending_count = 0;
  // Optional source bytes used only by runtime replay artifacts.
  std::string_view input{};
  std::size_t depth = 0;
  std::size_t max_depth = 0;
  bool require_empty_pending = true;
};

// Exact parser boundary witness. Position must not pass the input, the
// builder source base plus input size must fit uint32 offsets, depth must not
// exceed the configured maximum, and no temporary pending member indexes may
// remain at a completed value boundary.
[[nodiscard]] inline validation_result check_parser(
    const parser_witness& witness) noexcept {
  if (witness.position > witness.input_size) {
    return std::unexpected(diagnostic{
        code::parser_pos_out_of_bounds, no_value, witness.position, no_value,
        witness.input_size, "parser position exceeds input size"});
  }
  constexpr std::uint64_t max_source =
      static_cast<std::uint64_t>(std::numeric_limits<std::uint32_t>::max());
  if (witness.source_base > max_source ||
      static_cast<std::uint64_t>(witness.input_size) >
          max_source - witness.source_base) {
    return std::unexpected(diagnostic{
        code::parser_source_base_overflow, no_value,
        static_cast<std::size_t>(witness.source_base), witness.input_size,
        static_cast<std::size_t>(max_source),
        "parser source base plus input size exceeds uint32 offsets"});
  }
  if (witness.depth > witness.max_depth) {
    return std::unexpected(diagnostic{
        code::parser_depth_exceeded, no_value, witness.depth, no_value,
        witness.max_depth, "parser depth exceeds configured maximum"});
  }
  if (witness.require_empty_pending && witness.pending_count != 0U) {
    return std::unexpected(diagnostic{
        code::parser_pending_index_invalid, witness.pending_count, no_value,
        no_value, 0, "parser retains pending member indexes"});
  }
  return {};
}

// On-demand token pointer witness: the token pointer must refer to an element
// of the document token array.
[[nodiscard]] inline validation_result check_ondemand_token_pointer(
    std::size_t token_count, std::size_t token_offset) noexcept {
  if (token_offset >= token_count) {
    return std::unexpected(diagnostic{
        code::ondemand_token_pointer_invalid, no_value, token_offset,
        no_value, token_count,
        "on-demand token pointer lies outside the token array"});
  }
  return {};
}

// On-demand token index witness: an index used by the document token array
// must be in range.
[[nodiscard]] inline validation_result check_ondemand_token_index(
    std::size_t token_count, std::size_t token_index) noexcept {
  if (token_index >= token_count) {
    return std::unexpected(diagnostic{
        code::ondemand_token_index_invalid, no_value, token_index, no_value,
        token_count, "on-demand token index exceeds the token array"});
  }
  return {};
}

// On-demand depth walk witness: a depth computed for a token in document
// order cannot exceed the number of preceding tokens in the same document.
[[nodiscard]] inline validation_result check_ondemand_depth_walk(
    std::size_t token_count, std::size_t self_index,
    std::size_t depth) noexcept {
  if (token_count == 0U || self_index >= token_count) {
    return std::unexpected(diagnostic{
        code::ondemand_depth_walk_invalid, no_value, self_index, depth,
        token_count,
        "on-demand depth walk token index exceeds the token array"});
  }
  if (depth > self_index) {
    return std::unexpected(diagnostic{
        code::ondemand_depth_walk_invalid, no_value, self_index, depth,
        token_count, "on-demand depth exceeds preceding token count"});
  }
  return {};
}

// SIMD block witness: the classified block must lie inside the input, the
// valid mask must cover exactly block_length bits, and every observed mask bit
// must be inside the valid region.
struct simd_block_witness {
  std::size_t input_size = 0;
  std::size_t block_offset = 0;
  std::size_t block_length = 0;
  std::uint64_t valid_mask = 0;
  std::uint64_t observed_mask = 0;
};

[[nodiscard]] inline validation_result check_simd_block(
    const simd_block_witness& witness) noexcept {
  if (witness.block_offset > witness.input_size ||
      witness.block_length > witness.input_size - witness.block_offset) {
    return std::unexpected(diagnostic{
        code::simd_block_bounds_invalid, no_value, witness.block_offset,
        witness.block_length, witness.input_size,
        "SIMD block exceeds input size"});
  }
  if (witness.block_length > 64U) {
    return std::unexpected(diagnostic{
        code::simd_block_bounds_invalid, no_value, witness.block_offset,
        witness.block_length, std::size_t{64},
        "SIMD block exceeds 64-byte classifier width"});
  }
  if (static_cast<std::size_t>(std::popcount(witness.valid_mask)) !=
      witness.block_length) {
    return std::unexpected(diagnostic{
        code::simd_mask_count_mismatch, no_value,
        static_cast<std::size_t>(std::popcount(witness.valid_mask)),
        witness.block_length, std::size_t{64},
        "SIMD valid mask popcount differs from block length"});
  }
  if ((witness.observed_mask & ~witness.valid_mask) != 0U) {
    return std::unexpected(diagnostic{
        code::simd_mask_count_mismatch, no_value, witness.block_offset,
        static_cast<std::size_t>(
            std::popcount(witness.observed_mask & ~witness.valid_mask)),
        witness.block_length,
        "SIMD observed mask sets bits outside the valid region"});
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

namespace detail {

template <class Node, class Member>
[[nodiscard]] inline validation_result check_dom_impl(
    std::span<const Node> nodes, std::span<const std::uint32_t> elements,
    std::span<const Member> members, std::size_t text_size,
    std::uint32_t root_index) noexcept {
  const std::size_t node_total = nodes.size();
  const std::size_t root = static_cast<std::size_t>(root_index);
  const auto node_kind_of = [](const auto& node) noexcept {
    return static_cast<node_kind>(
        static_cast<std::uint8_t>(node.type));
  };
  if (node_total == 0) {
    if (root != 0) {
      return std::unexpected(diagnostic{code::dom_root_out_of_range,
                                        no_value, root, no_value, node_total,
                                        "root index exceeds node table"});
    }
  } else {
    if (root >= node_total) {
      return std::unexpected(diagnostic{code::dom_root_out_of_range,
                                        no_value, root, no_value, node_total,
                                        "root index exceeds node table"});
    }
    if (node_kind_of(nodes[0]) != node_kind::null_value) {
      return std::unexpected(diagnostic{code::dom_node_zero_not_null, 0,
                                        no_value, no_value, node_total,
                                        "node zero must be null"});
    }
  }
  constexpr std::uint8_t max_kind =
      static_cast<std::uint8_t>(node_kind::object);
  for (std::size_t index = 0; index < node_total; ++index) {
    const Node& node = nodes[index];
    const node_kind kind = node_kind_of(node);
    const std::uint8_t raw_kind = static_cast<std::uint8_t>(kind);
    if (raw_kind > max_kind) {
      return std::unexpected(diagnostic{code::dom_node_kind_invalid, index,
                                        raw_kind, no_value,
                                        static_cast<std::size_t>(max_kind),
                                        "node kind is outside the kind enum"});
    }
    if (node.flag && kind != node_kind::boolean &&
        kind != node_kind::floating) {
      return std::unexpected(diagnostic{code::dom_flag_invalid, index,
                                        no_value, no_value, no_value,
                                        "flag is only defined for boolean and "
                                        "raw floating nodes"});
    }
    const std::size_t start = static_cast<std::size_t>(node.offset);
    const std::size_t extent = static_cast<std::size_t>(node.length);
    switch (kind) {
      case node_kind::string:
      case node_kind::array:
      case node_kind::object:
      case node_kind::floating: {
        if (kind == node_kind::floating && !node.flag) {
          break;
        }
        std::size_t total = text_size;
        const char* detail = "node text range exceeds text arena";
        if (kind == node_kind::array) {
          total = elements.size();
          detail = "array slice exceeds element table";
        } else if (kind == node_kind::object) {
          total = members.size();
          detail = "object slice exceeds member table";
        } else if (kind == node_kind::floating) {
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
  for (std::size_t index = 0; index < elements.size(); ++index) {
    const std::size_t child = static_cast<std::size_t>(elements[index]);
    if (child >= node_total) {
      return std::unexpected(diagnostic{
          code::dom_child_index_out_of_range, index, child, no_value,
          node_total, "element child index exceeds node table"});
    }
  }
  for (std::size_t index = 0; index < members.size(); ++index) {
    const Member& member = members[index];
    const std::size_t key_offset =
        static_cast<std::size_t>(member.key_offset);
    const std::size_t key_length =
        static_cast<std::size_t>(member.key_length);
    if (key_offset > text_size) {
      return std::unexpected(diagnostic{
          code::dom_key_offset_out_of_range, index, key_offset, key_length,
          text_size, "member key offset exceeds text arena"});
    }
    if (key_length > text_size - key_offset) {
      return std::unexpected(diagnostic{
          code::dom_key_range_out_of_bounds, index, key_offset, key_length,
          text_size, "member key range exceeds text arena"});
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

}  // namespace detail

// Validate a flat document witness in fixed order: degenerate empty
// document, root index, node zero, then nodes, elements, and members in
// ascending table order.
[[nodiscard]] inline validation_result check_dom(
    const dom_witness& witness) noexcept {
  return detail::check_dom_impl(
      witness.nodes, witness.elements, witness.members, witness.text_size,
      witness.root_index);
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

class frame_stack {
 public:
  [[nodiscard]] bool empty() const noexcept {
    return inline_size_ == 0U && heap_.empty();
  }

  [[nodiscard]] std::size_t size() const noexcept {
    return inline_size_ + heap_.size();
  }

  [[nodiscard]] frame& back() noexcept {
    return heap_.empty() ? inline_[inline_size_ - 1U] : heap_.back();
  }

  void pop_back() noexcept {
    if (!heap_.empty()) {
      heap_.pop_back();
    } else {
      --inline_size_;
    }
  }

  void push_back(const frame& item) {
    if (inline_size_ < inline_capacity) {
      inline_[inline_size_] = item;
      ++inline_size_;
      return;
    }
    heap_.push_back(item);
  }

 private:
  static constexpr std::size_t inline_capacity = 512U;
  std::array<frame, inline_capacity> inline_{};
  std::size_t inline_size_ = 0U;
  std::vector<frame> heap_;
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

  tape_detail::frame_stack stack;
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
      try {
        stack.push_back(tape_detail::frame{
            index, static_cast<std::size_t>(token.subtree_end), 0,
            token.kind == tape_kind::object});
      } catch (const std::bad_alloc&) {
        return std::unexpected(diagnostic{
            code::runtime_internal_failure, index, no_value, no_value,
            max_depth, "tape frame stack allocation failed"});
      }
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

// Stream framing segment witness: begin and end must lie in input order
// within the stream input.
[[nodiscard]] inline validation_result check_stream_segment(
    std::size_t input_size, std::size_t begin, std::size_t end) noexcept {
  if (begin > end) {
    return std::unexpected(diagnostic{
        code::stream_segment_bounds_invalid, no_value, begin, no_value, end,
        "stream segment end precedes begin"});
  }
  if (end > input_size) {
    return std::unexpected(diagnostic{
        code::stream_segment_bounds_invalid, no_value, end, no_value,
        input_size, "stream segment exceeds input size"});
  }
  return {};
}

// Stream error rebase witness: base plus relative length must stay inside the
// full stream input without overflowing size_t.
[[nodiscard]] inline validation_result check_stream_rebase(
    std::size_t source_size, std::size_t base,
    std::size_t length) noexcept {
  if (base > source_size) {
    return std::unexpected(diagnostic{
        code::stream_rebase_overflow, no_value, base, length, source_size,
        "stream rebase base exceeds source size"});
  }
  if (length > source_size - base) {
    return std::unexpected(diagnostic{
        code::stream_rebase_overflow, no_value, base, length, source_size,
        "stream rebase range exceeds source size"});
  }
  return {};
}

// Patch pointer token witness: a decoded token must be valid UTF-8.
[[nodiscard]] inline validation_result check_patch_path_token(
    std::string_view token) noexcept {
  const validation_result utf8 = check_utf8(token);
  if (utf8) {
    return {};
  }
  const diagnostic& problem = utf8.error();
  return std::unexpected(diagnostic{
      code::patch_path_decode_invalid, problem.index, problem.offset,
      problem.length, token.size(),
      "decoded patch path token is not valid UTF-8"});
}

// Patch traversal frame witness: the next child index must not pass the
// source container size.
[[nodiscard]] inline validation_result check_patch_frame_next(
    std::size_t source_size, std::size_t next) noexcept {
  if (next > source_size) {
    return std::unexpected(diagnostic{
        code::patch_frame_next_out_of_range, no_value, next, no_value,
        source_size, "patch frame next index exceeds source size"});
  }
  return {};
}

// Patch copy conversion witness: copied node kinds must stay in the engine
// kind range.
[[nodiscard]] inline validation_result check_patch_node(
    std::uint8_t kind_value) noexcept {
  constexpr std::uint8_t max_kind = 6U;
  if (kind_value > max_kind) {
    return std::unexpected(diagnostic{
        code::patch_copy_node_invalid, no_value, kind_value, no_value,
        max_kind, "copied node kind is outside the engine kind range"});
  }
  return {};
}

[[nodiscard]] inline validation_result check_builder_mark(
    std::size_t mark, std::size_t current_size) noexcept {
  if (mark > current_size) {
    return std::unexpected(diagnostic{
        code::builder_mark_nonmonotonic, no_value, mark, current_size,
        current_size, "builder mark exceeds the current table size"});
  }
  return {};
}

// Cross-call builder mark history witness: the mark must fit the current
// table, the previously closed range end must still fit the current table,
// and the new mark must not precede that previously closed range (marks are
// consumed monotonically in LIFO order over the append-only table).
[[nodiscard]] inline validation_result check_builder_mark_history(
    std::size_t mark, std::size_t current_size,
    std::size_t previous_end) noexcept {
  if (mark > current_size) {
    return std::unexpected(diagnostic{
        code::builder_mark_nonmonotonic, no_value, mark, current_size,
        current_size, "builder mark exceeds the current table size"});
  }
  if (previous_end > current_size) {
    return std::unexpected(diagnostic{
        code::builder_mark_nonmonotonic, no_value, previous_end, mark,
        current_size,
        "builder mark history exceeds the current table size"});
  }
  if (mark < previous_end) {
    return std::unexpected(diagnostic{
        code::builder_mark_nonmonotonic, no_value, mark, previous_end,
        current_size, "builder mark precedes previously closed range"});
  }
  return {};
}

// Builder push witness: the returned node index must lie below the post-push
// node table size and fit in the uint32 offset representation.
[[nodiscard]] inline validation_result check_builder_node_index(
    std::size_t node_count, std::size_t index) noexcept {
  constexpr std::size_t max_index =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  if (node_count == 0U) {
    return std::unexpected(diagnostic{
        code::builder_node_index_overflow, no_value, index, no_value, 0,
        "builder node table is empty after push"});
  }
  if (index >= node_count) {
    return std::unexpected(diagnostic{
        code::builder_node_index_overflow, index, index, no_value, node_count,
        "builder node index exceeds the node table"});
  }
  if (index > max_index) {
    return std::unexpected(diagnostic{
        code::builder_node_index_overflow, index, index, no_value, max_index,
        "builder node index exceeds uint32 range"});
  }
  return {};
}

// Builder size witness: an append starting at current_size with add_size bytes
// or entries must have both the start offset and end offset fit in uint32.
[[nodiscard]] inline validation_result check_builder_size(
    std::size_t current_size, std::size_t add_size) noexcept {
  constexpr std::size_t max_size =
      static_cast<std::size_t>(std::numeric_limits<std::uint32_t>::max());
  if (add_size > max_size) {
    return std::unexpected(diagnostic{
        code::builder_size_truncated, no_value, current_size, add_size,
        max_size, "builder append size exceeds uint32 range"});
  }
  if (current_size > max_size - add_size) {
    return std::unexpected(diagnostic{
        code::builder_size_truncated, no_value, current_size, add_size,
        max_size, "builder append end offset exceeds uint32 range"});
  }
  return {};
}

// Builder pool class witness: the selected class index must be in
// [0, class_count], where class_count is the large-request sentinel. A pooled
// class must be the smallest power-of-two class covering requested_bytes, and
// the sentinel requires a request above the largest pooled class.
[[nodiscard]] inline validation_result check_builder_pool_class(
    std::size_t requested_bytes, std::size_t size_class,
    std::size_t min_bytes, std::size_t class_count) noexcept {
  constexpr unsigned int bits =
      static_cast<unsigned int>(std::numeric_limits<std::size_t>::digits);
  if (min_bytes == 0U || class_count == 0U || size_class > class_count ||
      requested_bytes == 0U || class_count > bits) {
    return std::unexpected(diagnostic{
        code::builder_pool_class_invalid, no_value, size_class,
        requested_bytes, class_count, "builder pool size class is out of range"});
  }
  const auto class_bytes = [&](std::size_t index) -> std::size_t {
    const unsigned int shift = static_cast<unsigned int>(index);
    if (shift >= bits || min_bytes > (std::numeric_limits<std::size_t>::max()
                                      >> shift)) {
      return 0;
    }
    return min_bytes << shift;
  };
  if (size_class < class_count) {
    const std::size_t capacity = class_bytes(size_class);
    if (capacity == 0U || requested_bytes > capacity ||
        (size_class > 0U && requested_bytes <= class_bytes(size_class - 1U))) {
      return std::unexpected(diagnostic{
          code::builder_pool_class_invalid, no_value, size_class,
          requested_bytes, capacity,
          "builder pool class does not cover the requested size"});
    }
    return {};
  }
  const std::size_t largest = class_bytes(class_count - 1U);
  if (largest == 0U || requested_bytes <= largest) {
    return std::unexpected(diagnostic{
        code::builder_pool_class_invalid, no_value, size_class,
        requested_bytes, largest,
        "builder pool large sentinel requires a request above pooled classes"});
  }
  return {};
}

// Escape decode witness: a successful decode must produce valid UTF-8. The
// exact failure classification is preserved in index/offset/length/limit while
// the code maps to escape_decode_invalid; overlong encodings, surrogates, and
// values above U+10FFFF are rejected by the underlying UTF-8 validator.
[[nodiscard]] inline validation_result check_escape_decode(
    std::string_view decoded) noexcept {
  const validation_result utf8 = check_utf8(decoded);
  if (utf8) {
    return {};
  }
  const diagnostic& problem = utf8.error();
  return std::unexpected(diagnostic{
      code::escape_decode_invalid, problem.index, problem.offset,
      problem.length, problem.limit,
      "decoded string output is not valid UTF-8"});
}

struct site_location {
  std::string_view file{};
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string_view function{};
};

struct owned_provenance {
  std::string kind;
  std::uint32_t site_id = 0;
  std::string detail;
};

// error holds only the scalar diagnostic fields. The detail, path, and
// provenance views are cleared when the diagnostic is copied into the report;
// the owning copies are detail, path, and provenance below.
struct report_entry {
  std::uint64_t sequence = 0;
  std::uint32_t thread_id = 0;
  std::uint32_t site_id = 0;
  diagnostic error;
  std::string file;
  std::string function;
  std::string path;
  std::string detail;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::vector<owned_provenance> provenance;
};

class report_builder {
 public:
  explicit report_builder(std::size_t limit = 256) : limit_(limit) {}

  void add(std::uint32_t site_id, const diagnostic& error,
           const site_location& location = {}, std::uint32_t thread_id = 0) {
    std::uint64_t sequence = 0;
    for (const report_entry& existing : entries_) {
      if (existing.site_id == site_id && existing.thread_id == thread_id &&
          existing.error.code_id == error.code_id &&
          existing.error.index == error.index &&
          existing.error.offset == error.offset &&
          existing.error.length == error.length &&
          existing.error.limit == error.limit &&
          existing.path == error.path && existing.detail == error.detail &&
          provenance_matches(existing.provenance, error.provenance)) {
        ++dropped_;
        return;
      }
      if (existing.thread_id == thread_id &&
          existing.sequence >= sequence) {
        sequence = existing.sequence + 1U;
      }
    }
    if (entries_.size() >= limit_) {
      ++dropped_;
      return;
    }
    report_entry entry{};
    entry.sequence = sequence;
    entry.thread_id = thread_id;
    entry.site_id = site_id;
    entry.error = diagnostic{error.code_id, error.index, error.offset,
                             error.length, error.limit};
    entry.file = std::string{location.file};
    entry.function = std::string{location.function};
    entry.line = location.line;
    entry.column = location.column;
    entry.path = std::string{error.path};
    entry.detail = std::string{error.detail};
    entry.provenance.reserve(error.provenance.size());
    for (const provenance_entry& item : error.provenance) {
      entry.provenance.push_back(owned_provenance{
          std::string{item.kind}, item.site_id, std::string{item.detail}});
    }
    entries_.push_back(std::move(entry));
  }

  const std::vector<report_entry>& entries() const noexcept {
    return entries_;
  }

  std::size_t dropped_count() const noexcept { return dropped_; }

  std::size_t limit() const noexcept { return limit_; }

 private:
  static bool provenance_matches(
      const std::vector<owned_provenance>& existing,
      std::span<const provenance_entry> incoming) noexcept {
    if (existing.size() != incoming.size()) {
      return false;
    }
    for (std::size_t index = 0; index < existing.size(); ++index) {
      if (existing[index].kind != incoming[index].kind ||
          existing[index].site_id != incoming[index].site_id ||
          existing[index].detail != incoming[index].detail) {
        return false;
      }
    }
    return true;
  }

  std::vector<report_entry> entries_;
  std::size_t limit_ = 256;
  std::size_t dropped_ = 0;
};

namespace report_detail {

struct string_sink {
  std::string& out;

  void push_back(char character) { out.push_back(character); }

  void append(std::string_view text) { out += text; }
};

struct fixed_buffer_sink {
  char* data = nullptr;
  std::size_t capacity = 0;
  std::size_t size = 0;
  bool overflow = false;

  void push_back(char character) noexcept {
    if (data != nullptr && size < capacity) {
      data[size] = character;
    } else {
      overflow = true;
    }
    ++size;
  }

  void append_bytes(const char* bytes, std::size_t count) noexcept {
    if (count == 0U) {
      return;
    }
    std::size_t stored = 0;
    if (data != nullptr && size < capacity) {
      stored = capacity - size;
      if (stored > count) {
        stored = count;
      }
      for (std::size_t index = 0; index < stored; ++index) {
        data[size + index] = bytes[index];
      }
    }
    if (stored < count) {
      overflow = true;
    }
    size += count;
  }

  void append(std::string_view text) noexcept {
    append_bytes(text.data(), text.size());
  }
};

template <typename Sink>
inline void append_unsigned(Sink& out, std::uint64_t value) {
  char digits[20];
  std::size_t count = 0;
  do {
    digits[count] = static_cast<char>('0' + (value % 10U));
    ++count;
    value /= 10U;
  } while (value != 0U);
  while (count != 0U) {
    --count;
    out.push_back(digits[count]);
  }
}

template <typename Sink>
inline void append_optional_size(Sink& out, std::size_t value) {
  if (value == no_value) {
    out.append("null");
    return;
  }
  append_unsigned(out, static_cast<std::uint64_t>(value));
}

template <typename Sink>
inline void append_optional_u32(Sink& out, std::uint32_t value) {
  if (value == 0U) {
    out.append("null");
    return;
  }
  append_unsigned(out, static_cast<std::uint64_t>(value));
}

// Returns the length of the valid UTF-8 sequence starting at index, or zero
// when the leading byte or any continuation is invalid, overlong, a surrogate,
// or above U+10FFFF.
inline std::size_t utf8_sequence_length(std::string_view text,
                                        std::size_t index) noexcept {
  const unsigned char lead = static_cast<unsigned char>(text[index]);
  std::size_t length = 0;
  std::uint32_t codepoint = 0;
  std::uint32_t minimum = 0;
  if ((lead & 0xE0U) == 0xC0U) {
    length = 2;
    minimum = 0x80U;
    codepoint = static_cast<std::uint32_t>(lead & 0x1FU);
  } else if ((lead & 0xF0U) == 0xE0U) {
    length = 3;
    minimum = 0x800U;
    codepoint = static_cast<std::uint32_t>(lead & 0x0FU);
  } else if ((lead & 0xF8U) == 0xF0U) {
    length = 4;
    minimum = 0x10000U;
    codepoint = static_cast<std::uint32_t>(lead & 0x07U);
  } else {
    return 0;
  }
  if (text.size() - index < length) {
    return 0;
  }
  for (std::size_t offset = 1; offset < length; ++offset) {
    const unsigned char byte =
        static_cast<unsigned char>(text[index + offset]);
    if ((byte & 0xC0U) != 0x80U) {
      return 0;
    }
    codepoint = (codepoint << 6U) |
                (static_cast<std::uint32_t>(byte) & 0x3FU);
  }
  if (codepoint < minimum || codepoint > 0x10FFFFU ||
      (codepoint >= 0xD800U && codepoint <= 0xDFFFU)) {
    return 0;
  }
  return length;
}

// JSON string escaping. ASCII control bytes below 0x20 and 0x7F, as well as
// bytes that are not part of a valid UTF-8 sequence, use short escapes or
// lowercase \u00xx escapes. Valid UTF-8 sequences are emitted unchanged.
template <typename Sink>
inline void append_escaped(Sink& out, std::string_view text) {
  constexpr char hex[] = "0123456789abcdef";
  out.push_back('"');
  std::size_t index = 0;
  while (index < text.size()) {
    const unsigned char byte = static_cast<unsigned char>(text[index]);
    if (byte == '"') {
      out.append("\\\"");
      ++index;
    } else if (byte == '\\') {
      out.append("\\\\");
      ++index;
    } else if (byte == '\n') {
      out.append("\\n");
      ++index;
    } else if (byte == '\r') {
      out.append("\\r");
      ++index;
    } else if (byte == '\t') {
      out.append("\\t");
      ++index;
    } else if (byte < 0x20U || byte == 0x7FU) {
      out.append("\\u00");
      out.push_back(hex[(byte >> 4U) & 0x0FU]);
      out.push_back(hex[byte & 0x0FU]);
      ++index;
    } else if (byte < 0x80U) {
      out.push_back(static_cast<char>(byte));
      ++index;
    } else {
      const std::size_t length = utf8_sequence_length(text, index);
      if (length != 0U) {
        out.append(text.substr(index, length));
        index += length;
      } else {
        out.append("\\u00");
        out.push_back(hex[(byte >> 4U) & 0x0FU]);
        out.push_back(hex[byte & 0x0FU]);
        ++index;
      }
    }
  }
  out.push_back('"');
}

template <typename Sink>
inline void append_optional_string(Sink& out, std::string_view text) {
  if (text.empty()) {
    out.append("null");
    return;
  }
  append_escaped(out, text);
}

template <typename Sink>
inline void append_provenance(Sink& out,
                              const std::vector<owned_provenance>& items) {
  if (items.empty()) {
    out.append("null");
    return;
  }
  out.push_back('[');
  bool first = true;
  for (const owned_provenance& item : items) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    out.append("{\"kind\":");
    append_escaped(out, item.kind);
    out.append(",\"site_id\":");
    append_unsigned(out, static_cast<std::uint64_t>(item.site_id));
    out.append(",\"detail\":");
    append_escaped(out, item.detail);
    out.push_back('}');
  }
  out.push_back(']');
}

template <typename Sink>
inline void append_report_entry(Sink& out, const report_entry& entry) {
  const diagnostic& error = entry.error;
  out.append("{\"sequence\":");
  append_unsigned(out, entry.sequence);
  out.append(",\"thread_id\":");
  append_unsigned(out, static_cast<std::uint64_t>(entry.thread_id));
  out.append(",\"site_id\":");
  append_unsigned(out, static_cast<std::uint64_t>(entry.site_id));
  out.append(",\"category\":");
  append_escaped(out, category_name(category_of(error.code_id)));
  out.append(",\"code\":");
  append_unsigned(out, static_cast<std::uint64_t>(error.code_id));
  out.append(",\"name\":");
  append_escaped(out, code_name(error.code_id));
  out.append(",\"index\":");
  append_optional_size(out, error.index);
  out.append(",\"offset\":");
  append_optional_size(out, error.offset);
  out.append(",\"length\":");
  append_optional_size(out, error.length);
  out.append(",\"limit\":");
  append_optional_size(out, error.limit);
  out.append(",\"file\":");
  append_optional_string(out, entry.file);
  out.append(",\"line\":");
  append_optional_u32(out, entry.line);
  out.append(",\"column\":");
  append_optional_u32(out, entry.column);
  out.append(",\"function\":");
  append_optional_string(out, entry.function);
  out.append(",\"path\":");
  append_optional_string(out, entry.path);
  out.append(",\"detail\":");
  append_escaped(out, entry.detail);
  out.append(",\"provenance\":");
  append_provenance(out, entry.provenance);
  out.push_back('}');
}

template <typename Sink>
inline void append_report(Sink& out, const report_builder& report,
                          std::string_view mode, std::size_t input_size) {
  out.append("{\"schema\":\"reflectsan.report.v1\",\"mode\":");
  append_escaped(out, mode);
  out.append(",\"input_size\":");
  append_optional_size(out, input_size);
  out.append(",\"error_count\":");
  append_unsigned(out, static_cast<std::uint64_t>(report.entries().size()));
  out.append(",\"dropped_count\":");
  append_unsigned(out, static_cast<std::uint64_t>(report.dropped_count()));
  out.append(",\"errors\":[");
  bool first = true;
  for (const report_entry& entry : report.entries()) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    append_report_entry(out, entry);
  }
  out.append("]}\n");
}

}  // namespace report_detail

// JSON string literal using the same escaping as report output.
inline void append_json_string(std::string& out, std::string_view text) {
  report_detail::string_sink sink{out};
  report_detail::append_escaped(sink, text);
}

// Single report entry in the fixed reflectsan.report.v1 field order.
inline void append_report_entry_json(std::string& out,
                                     const report_entry& entry) {
  report_detail::string_sink sink{out};
  report_detail::append_report_entry(sink, entry);
}

// Complete reflectsan.report.v1 writer. Top-level and entry field order are
// fixed, unavailable optional fields render as null, and the report ends with
// a newline. mode is echoed verbatim from normalized runtime options.
inline std::string render_report_json(const report_builder& report,
                                      std::string_view mode = "full",
                                      std::size_t input_size = no_value) {
  std::string out;
  report_detail::string_sink sink{out};
  report_detail::append_report(sink, report, mode, input_size);
  return out;
}

struct fixed_report_result {
  std::size_t size = 0;
  bool complete = false;
};

// Allocation-free report renderer into a caller-owned fixed buffer. Returns
// the exact byte length of the complete report and whether it fit. When the
// buffer is too small, every byte that fit is written and the remaining bytes
// are not touched.
inline fixed_report_result render_report_json_fixed(
    const report_builder& report, char* buffer, std::size_t capacity,
    std::string_view mode = "full",
    std::size_t input_size = no_value) noexcept {
  report_detail::fixed_buffer_sink sink{
      buffer, buffer == nullptr ? 0U : capacity, 0, false};
  report_detail::append_report(sink, report, mode, input_size);
  return fixed_report_result{sink.size, !sink.overflow};
}

// Callback used by the allocation-free streaming report writer. The callback
// returns true when all bytes were accepted.
using report_write_function = bool (*)(void* context, const char* data,
                                       std::size_t size) noexcept;

namespace report_detail {

template <std::size_t ChunkSize>
struct stream_sink {
  report_write_function write = nullptr;
  void* context = nullptr;
  char buffer[ChunkSize]{};
  std::size_t used = 0;
  bool ok = true;

  void flush() noexcept {
    if (used == 0U) {
      return;
    }
    if (ok) {
      if (write == nullptr) {
        ok = false;
      } else {
        ok = write(context, buffer, used);
      }
    }
    used = 0;
  }

  void push_back(char character) noexcept {
    if (used == ChunkSize) {
      flush();
    }
    buffer[used] = character;
    ++used;
  }

  void append_bytes(const char* bytes, std::size_t count) noexcept {
    while (count != 0U) {
      if (used == ChunkSize) {
        flush();
      }
      const std::size_t space = ChunkSize - used;
      const std::size_t take = count < space ? count : space;
      for (std::size_t index = 0; index < take; ++index) {
        buffer[used + index] = bytes[index];
      }
      used += take;
      bytes += take;
      count -= take;
    }
  }

  void append(std::string_view text) noexcept {
    append_bytes(text.data(), text.size());
  }

  bool finish() noexcept {
    flush();
    return ok;
  }
};

}  // namespace report_detail

// Allocation-free streaming report renderer. Bytes are emitted in chunks
// through the callback with identical output to render_report_json. Returns
// false if the callback rejects a chunk.
inline bool write_report_json(report_write_function write, void* context,
                              const report_builder& report,
                              std::string_view mode = "full",
                              std::size_t input_size = no_value) noexcept {
  if (write == nullptr) {
    return false;
  }
  report_detail::stream_sink<4096> sink{};
  sink.write = write;
  sink.context = context;
  report_detail::append_report(sink, report, mode, input_size);
  return sink.finish();
}

// Streaming SHA-256 used by deterministic replay artifact naming. The state
// is value-initialized from the standard initial hash and update order is part
// of the canonical artifact contract.
class sha256_hasher {
 public:
  void update(std::string_view data) noexcept {
    for (const char character : data) {
      buffer_[buffered_] = static_cast<std::uint8_t>(
          static_cast<unsigned char>(character));
      ++buffered_;
      if (buffered_ == buffer_.size()) {
        compress(buffer_.data());
        buffered_ = 0;
        total_bytes_ += 64U;
      }
    }
  }

  [[nodiscard]] std::array<std::uint8_t, 32> finish() noexcept {
    const std::uint64_t total_bits = (total_bytes_ + buffered_) * 8U;
    buffer_[buffered_] = 0x80U;
    ++buffered_;
    if (buffered_ > 56U) {
      while (buffered_ < 64U) {
        buffer_[buffered_] = 0U;
        ++buffered_;
      }
      compress(buffer_.data());
      buffered_ = 0;
    }
    while (buffered_ < 56U) {
      buffer_[buffered_] = 0U;
      ++buffered_;
    }
    for (unsigned int shift = 56U;; shift -= 8U) {
      buffer_[buffered_] =
          static_cast<std::uint8_t>((total_bits >> shift) & 0xFFU);
      ++buffered_;
      if (shift == 0U) {
        break;
      }
    }
    compress(buffer_.data());
    std::array<std::uint8_t, 32> digest{};
    for (std::size_t index = 0; index < 8U; ++index) {
      const std::uint32_t word = state_[index];
      digest[index * 4U] = static_cast<std::uint8_t>(word >> 24U);
      digest[index * 4U + 1U] = static_cast<std::uint8_t>(word >> 16U);
      digest[index * 4U + 2U] = static_cast<std::uint8_t>(word >> 8U);
      digest[index * 4U + 3U] = static_cast<std::uint8_t>(word);
    }
    return digest;
  }

 private:
  static constexpr std::uint32_t rotate_right(std::uint32_t value,
                                              unsigned int amount) noexcept {
    return (value >> amount) | (value << (32U - amount));
  }

  static constexpr std::array<std::uint32_t, 64> round_constants() noexcept {
    return {
        0x428A2F98U, 0x71374491U, 0xB5C0FBCFU, 0xE9B5DBA5U, 0x3956C25BU,
        0x59F111F1U, 0x923F82A4U, 0xAB1C5ED5U, 0xD807AA98U, 0x12835B01U,
        0x243185BEU, 0x550C7DC3U, 0x72BE5D74U, 0x80DEB1FEU, 0x9BDC06A7U,
        0xC19BF174U, 0xE49B69C1U, 0xEFBE4786U, 0x0FC19DC6U, 0x240CA1CCU,
        0x2DE92C6FU, 0x4A7484AAU, 0x5CB0A9DCU, 0x76F988DAU, 0x983E5152U,
        0xA831C66DU, 0xB00327C8U, 0xBF597FC7U, 0xC6E00BF3U, 0xD5A79147U,
        0x06CA6351U, 0x14292967U, 0x27B70A85U, 0x2E1B2138U, 0x4D2C6DFCU,
        0x53380D13U, 0x650A7354U, 0x766A0ABBU, 0x81C2C92EU, 0x92722C85U,
        0xA2BFE8A1U, 0xA81A664BU, 0xC24B8B70U, 0xC76C51A3U, 0xD192E819U,
        0xD6990624U, 0xF40E3585U, 0x106AA070U, 0x19A4C116U, 0x1E376C08U,
        0x2748774CU, 0x34B0BCB5U, 0x391C0CB3U, 0x4ED8AA4AU, 0x5B9CCA4FU,
        0x682E6FF3U, 0x748F82EEU, 0x78A5636FU, 0x84C87814U, 0x8CC70208U,
        0x90BEFFFAU, 0xA4506CEBU, 0xBEF9A3F7U, 0xC67178F2U};
  }

  void compress(const std::uint8_t* block) noexcept {
    constexpr std::array<std::uint32_t, 64> constants = round_constants();
    std::array<std::uint32_t, 64> words{};
    for (std::size_t index = 0; index < 16U; ++index) {
      const std::size_t offset = index * 4U;
      words[index] =
          (static_cast<std::uint32_t>(block[offset]) << 24U) |
          (static_cast<std::uint32_t>(block[offset + 1U]) << 16U) |
          (static_cast<std::uint32_t>(block[offset + 2U]) << 8U) |
          static_cast<std::uint32_t>(block[offset + 3U]);
    }
    for (std::size_t index = 16U; index < 64U; ++index) {
      const std::uint32_t previous = words[index - 15U];
      const std::uint32_t older = words[index - 2U];
      const std::uint32_t sigma0 = rotate_right(previous, 7U) ^
                                   rotate_right(previous, 18U) ^
                                   (previous >> 3U);
      const std::uint32_t sigma1 = rotate_right(older, 17U) ^
                                   rotate_right(older, 19U) ^ (older >> 10U);
      words[index] = words[index - 16U] + sigma0 + words[index - 7U] +
                     sigma1;
    }
    std::uint32_t a = state_[0];
    std::uint32_t b = state_[1];
    std::uint32_t c = state_[2];
    std::uint32_t d = state_[3];
    std::uint32_t e = state_[4];
    std::uint32_t f = state_[5];
    std::uint32_t g = state_[6];
    std::uint32_t h = state_[7];
    for (std::size_t index = 0; index < 64U; ++index) {
      const std::uint32_t sum1 =
          rotate_right(e, 6U) ^ rotate_right(e, 11U) ^
          rotate_right(e, 25U);
      const std::uint32_t choice = (e & f) ^ (~e & g);
      const std::uint32_t temp1 =
          h + sum1 + choice + constants[index] + words[index];
      const std::uint32_t sum0 =
          rotate_right(a, 2U) ^ rotate_right(a, 13U) ^
          rotate_right(a, 22U);
      const std::uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
      const std::uint32_t temp2 = sum0 + majority;
      h = g;
      g = f;
      f = e;
      e = d + temp1;
      d = c;
      c = b;
      b = a;
      a = temp1 + temp2;
    }
    state_[0] += a;
    state_[1] += b;
    state_[2] += c;
    state_[3] += d;
    state_[4] += e;
    state_[5] += f;
    state_[6] += g;
    state_[7] += h;
  }

  std::array<std::uint32_t, 8> state_{
      0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U, 0xA54FF53AU,
      0x510E527FU, 0x9B05688CU, 0x1F83D9ABU, 0x5BE0CD19U};
  std::array<std::uint8_t, 64> buffer_{};
  std::size_t buffered_ = 0;
  std::uint64_t total_bytes_ = 0;
};

inline std::string sha256_hex(std::string_view data) {
  sha256_hasher hasher;
  hasher.update(data);
  const std::array<std::uint8_t, 32> digest = hasher.finish();
  constexpr char hex[] = "0123456789abcdef";
  std::string out;
  out.reserve(64);
  for (const std::uint8_t byte : digest) {
    out.push_back(hex[(byte >> 4U) & 0x0FU]);
    out.push_back(hex[byte & 0x0FU]);
  }
  return out;
}

}  // namespace reflect::sanitize::core
