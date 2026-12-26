module;

#include <cstdint>
#include <expected>
#include <span>
#include <vector>

export module reflect.sanitize;

import reflect.engine;
import reflect.sanitize.core;

export namespace reflect::sanitize {

using core::append_report_entry_json;
using core::category;
using core::category_name;
using core::category_of;
using core::check_builder_mark;
using core::check_builder_mark_history;
using core::check_builder_node_index;
using core::check_builder_pool_class;
using core::check_builder_size;
using core::check_escape_decode;
using core::check_ondemand_depth_walk;
using core::check_ondemand_token_index;
using core::check_ondemand_token_pointer;
using core::check_parser;
using core::check_patch_frame_next;
using core::check_patch_node;
using core::check_patch_path_token;
using core::check_simd_block;
using core::check_stream_rebase;
using core::check_stream_segment;
using core::check_tape;
using core::check_text_range;
using core::check_utf8;
using core::code;
using core::code_name;
using core::diagnostic;
using core::no_value;
using core::parser_witness;
using core::simd_block_witness;
using core::provenance_entry;
using core::site_location;
using core::fixed_report_result;
using core::render_report_json;
using core::render_report_json_fixed;
using core::report_builder;
using core::report_entry;
using core::report_write_function;
using core::sha256_hasher;
using core::sha256_hex;
using core::write_report_json;
using core::tape_kind;
using core::tape_token;
using core::validation_result;

struct node_witness {
  engine::kind type = engine::kind::null_value;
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

// Engine-kind convenience wrapper over the std-only core validator. The
// numeric enum values match core::node_kind.
[[nodiscard]] inline validation_result check_dom(
    const dom_witness& witness) noexcept {
  std::vector<core::node_witness> nodes;
  nodes.reserve(witness.nodes.size());
  for (const node_witness& node : witness.nodes) {
    nodes.push_back(core::node_witness{
        static_cast<core::node_kind>(
            static_cast<std::uint8_t>(node.type)),
        node.flag, node.offset, node.length});
  }
  std::vector<core::member_witness> members;
  members.reserve(witness.members.size());
  for (const member_witness& member : witness.members) {
    members.push_back(core::member_witness{
        member.key_offset, member.key_length, member.value_index});
  }
  const core::dom_witness converted{
      std::span<const core::node_witness>{nodes},
      witness.elements,
      std::span<const core::member_witness>{members},
      witness.text_size,
      witness.root_index,
  };
  return core::check_dom(converted);
}

}  // namespace reflect::sanitize
