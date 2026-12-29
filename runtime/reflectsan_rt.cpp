#include "reflectsan_rt.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <exception>
#include <filesystem>
#include <fstream>
#include <limits>
#include <new>
#include <string>
#include <string_view>

namespace {

#if defined(REFLECTSAN_DEFAULT_MODE)
constexpr const char* compiled_default_mode = REFLECTSAN_DEFAULT_MODE;
#else
constexpr const char* compiled_default_mode = "full";
#endif

#if defined(REFLECTSAN_QUARANTINE_BYTES)
constexpr std::size_t compiled_quarantine_bytes =
    static_cast<std::size_t>(REFLECTSAN_QUARANTINE_BYTES);
#else
constexpr std::size_t compiled_quarantine_bytes = 1048576U;
#endif

#if defined(REFLECTSAN_REPORT_LIMIT)
constexpr std::size_t compiled_report_limit =
    static_cast<std::size_t>(REFLECTSAN_REPORT_LIMIT);
#else
constexpr std::size_t compiled_report_limit = 256U;
#endif

#if defined(REFLECTSAN_ENABLED) && REFLECTSAN_ENABLED
constexpr bool enforce_compiled_mode = true;
#else
constexpr bool enforce_compiled_mode = false;
#endif

constexpr std::uint64_t fnv_offset_basis = 14695981039346656037ULL;
constexpr std::uint64_t fnv_prime = 1099511628211ULL;

std::uint64_t hash_bytes(std::uint64_t hash, const char* data,
                         std::size_t size) noexcept {
  for (std::size_t index = 0; index < size; ++index) {
    hash ^= static_cast<std::uint64_t>(
        static_cast<unsigned char>(data[index]));
    hash *= fnv_prime;
  }
  return hash;
}

std::uint64_t hash_c_string(std::uint64_t hash,
                            const char* text) noexcept {
  if (text == nullptr) {
    return hash;
  }
  return hash_bytes(hash, text, std::strlen(text));
}

std::uint64_t hash_u32(std::uint64_t hash, std::uint32_t value) noexcept {
  for (unsigned int shift = 0; shift < 32U; shift += 8U) {
    hash ^= static_cast<std::uint64_t>((value >> shift) & 0xFFU);
    hash *= fnv_prime;
  }
  return hash;
}

std::uint64_t compute_site_key(const char* path, std::uint32_t line,
                               std::uint32_t column, const char* function,
                               const char* check_class,
                               std::uint32_t ordinal) noexcept {
  std::uint64_t hash = fnv_offset_basis;
  hash = hash_c_string(hash, path);
  hash = hash_u32(hash, 0U);
  hash = hash_u32(hash, line);
  hash = hash_u32(hash, column);
  hash = hash_c_string(hash, function);
  hash = hash_u32(hash, 0U);
  hash = hash_c_string(hash, check_class);
  hash = hash_u32(hash, ordinal);
  return hash;
}

std::uint32_t fold_site_key(std::uint64_t key) noexcept {
  return static_cast<std::uint32_t>(key ^ (key >> 32U));
}

void copy_truncated(char* destination, std::size_t capacity,
                    std::string_view text) noexcept {
  if (capacity == 0U) {
    return;
  }
  std::size_t count = text.size();
  if (count >= capacity) {
    count = capacity - 1U;
  }
  if (count != 0U) {
    std::memcpy(destination, text.data(), count);
  }
  destination[count] = '\0';
}

void set_option_error(reflectsan_rt_option_error* error, int code,
                      std::string_view key,
                      std::string_view detail) noexcept {
  if (error == nullptr) {
    return;
  }
  error->code = code;
  copy_truncated(error->key, sizeof(error->key), key);
  copy_truncated(error->detail, sizeof(error->detail), detail);
}

bool is_separator(char character) noexcept {
  return character == ',' || character == ' ' || character == '\t' ||
         character == '\n' || character == '\r';
}

struct option_layer {
  bool has_mode = false;
  int mode = 0;
  bool has_quarantine_bytes = false;
  std::size_t quarantine_bytes = 0;
  bool has_report_limit = false;
  std::size_t report_limit = 0;
  bool has_continue_mode = false;
  bool continue_mode = false;
  bool has_exit_on_error = false;
  bool exit_on_error = false;
  bool has_symbolize = false;
  bool symbolize = false;
  bool has_flush_each_report = false;
  bool flush_each_report = false;
  bool has_unsigned_overflow = false;
  bool unsigned_overflow = false;
  bool has_artifact_dir = false;
  char artifact_dir[REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY] = {};
};

template <typename T>
bool assign_option(bool& has_value, T& field, const T& value,
                   std::string_view key,
                   reflectsan_rt_option_error* error) {
  if (has_value) {
    if (field == value) {
      return true;
    }
    set_option_error(error, REFLECTSAN_RT_CONFIG_DUPLICATE_CONFLICTING_KEY,
                     key,
                     "option is specified with conflicting values");
    return false;
  }
  has_value = true;
  field = value;
  return true;
}

bool parse_bool(std::string_view text, bool& result) noexcept {
  if (text == "true" || text == "1") {
    result = true;
    return true;
  }
  if (text == "false" || text == "0") {
    result = false;
    return true;
  }
  return false;
}

bool parse_size(std::string_view key, std::string_view text,
                std::size_t& result,
                reflectsan_rt_option_error* error) noexcept {
  if (text.empty()) {
    set_option_error(error, REFLECTSAN_RT_CONFIG_MISSING_VALUE, key,
                     "size option requires a decimal value");
    return false;
  }
  const std::size_t maximum = std::numeric_limits<std::size_t>::max();
  std::size_t parsed = 0;
  for (const char character : text) {
    if (character < '0' || character > '9') {
      set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                       "size option accepts decimal digits only");
      return false;
    }
    const std::size_t digit =
        static_cast<std::size_t>(character - '0');
    if (parsed > (maximum - digit) / 10U) {
      set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                       "size option overflows size_t");
      return false;
    }
    parsed = parsed * 10U + digit;
  }
  result = parsed;
  return true;
}

bool parse_mode_view(std::string_view text, int& result) noexcept {
  if (text == "fast") {
    result = REFLECTSAN_RT_MODE_FAST;
    return true;
  }
  if (text == "full") {
    result = REFLECTSAN_RT_MODE_FULL;
    return true;
  }
  if (text == "fuzz") {
    result = REFLECTSAN_RT_MODE_FUZZ;
    return true;
  }
  if (text == "ci") {
    result = REFLECTSAN_RT_MODE_CI;
    return true;
  }
  return false;
}

int compiled_default_mode_value() noexcept {
  int parsed = REFLECTSAN_RT_MODE_FULL;
  if (parse_mode_view(compiled_default_mode, parsed)) {
    return parsed;
  }
  return REFLECTSAN_RT_MODE_FULL;
}

bool valid_mode(int value) noexcept {
  return value >= static_cast<int>(REFLECTSAN_RT_MODE_FAST) &&
         value <= static_cast<int>(REFLECTSAN_RT_MODE_CI);
}

int mode_compatible(int compiled, int selected) noexcept {
  return compiled != static_cast<int>(REFLECTSAN_RT_MODE_FAST) ||
         selected == static_cast<int>(REFLECTSAN_RT_MODE_FAST);
}

const reflectsan_rt_site_descriptor site_descriptors[] = {
    {41027660U, 9438876691717924891ULL, "src/formats/json/parser.cppm", 910U, 1U,
     "reflect::json::parser::detail::parser::parse_value",
     "parser", "checked", "",
     "reflect_witness"},
    {287333593U, 13013019871866770553ULL, "src/engine/engine.cppm", 1406U, 1U,
     "reflect::engine::builder::text_view",
     "text", "checked", "",
     "reflect_witness"},
    {331751415U, 11809911824904823756ULL, "src/formats/json/ondemand.cppm", 3887U, 1U,
     "reflect::json::ondemand::document::decode_token",
     "utf8", "checked", "",
     "reflect_witness"},
    {377088613U, 11331181081412606797ULL, "src/formats/json/ondemand.cppm", 3265U, 1U,
     "reflect::json::ondemand::value::current_depth",
     "ondemand-token-pointer", "checked", "",
     "reflect_witness"},
    {576601195U, 4695494666130785262ULL, "src/formats/json/patch.cppm", 248U, 1U,
     "reflect::json::patch::detail::from_value",
     "patch-node", "checked", "",
     "reflect_witness"},
    {657032442U, 13377319689282932123ULL, "src/formats/json/scanner.cppm",
     2221U, 1U, "reflect::json::scanner::decode_string",
     "escape-decode", "checked", "",
     "reflect_witness"},
    {867383526U, 4689013882858078638ULL, "src/engine/engine.cppm", 407U, 1U,
     "reflect::engine::detail::pooled_allocator::allocate",
     "builder-pool", "checked", "",
     "reflect_witness"},
    {877930345U, 4938493500667538117ULL, "src/engine/engine.cppm", 1606U, 1U,
     "reflect::engine::builder::finish",
     "dom", "checked", "",
     "reflect_witness"},
    {943039626U, 7705524419675431208ULL, "src/formats/json/patch.cppm", 361U, 1U,
     "reflect::json::patch::detail::to_document",
     "patch-frame", "checked", "",
     "reflect_witness"},
    {1327556312U, 15628171070996122641ULL, "src/engine/engine.cppm", 1482U, 1U,
     "reflect::engine::builder::make_object_since",
     "builder-mark", "checked", "",
     "reflect_witness"},
    {1479279060U, 8915078687944390913ULL, "src/engine/engine.cppm", 1440U, 1U,
     "reflect::engine::builder::make_array_since",
     "builder-mark", "checked", "",
     "reflect_witness"},
    {1590641905U, 5867987532139987811ULL, "src/formats/json/parser.cppm", 175U, 1U,
     "reflect::json::parser::detail::parser::run",
     "parser", "checked", "",
     "reflect_witness"},
    {1708103509U, 12788755724343008967ULL, "src/formats/json/stream.cppm", 485U, 1U,
     "reflect::json::stream::document_stream::parse_value_at",
     "stream", "checked", "",
     "reflect_witness"},
    {1864707169U, 302845464461885497ULL, "src/formats/json/ondemand.cppm", 3265U, 1U,
     "reflect::json::ondemand::value::current_depth",
     "ondemand-depth", "checked", "",
     "reflect_witness"},
    {2072645318U, 7948426946910909172ULL, "src/engine/engine.cppm", 1126U, 1U,
     "reflect::engine::builder::sanitize_size",
     "builder-size", "checked", "",
     "reflect_witness"},
    {2345990252U, 15829241278022302591ULL, "src/formats/json/stream.cppm", 189U, 1U,
     "reflect::json::stream::detail::rebase_error",
     "stream", "checked", "",
     "reflect_witness"},
    {2639727613U, 3651255072555063001ULL, "src/formats/json/ondemand.cppm", 5244U, 1U,
     "reflect::json::ondemand::read_token",
     "ondemand-token-index", "checked", "",
     "reflect_witness"},
    {2940960980U, 13495269582080005371ULL, "src/formats/json/scanner.cppm", 1769U, 1U,
     "reflect::json::scanner::detail::stage1_indexer::process_block",
     "simd-block", "checked", "",
     "reflect_witness"},
    {3196460231U, 3879262821121520700ULL, "src/formats/json/parser.cppm", 37U, 1U,
     "reflect::json::parser::detail::sanitize_decoded_string",
     "escape-decode", "checked", "",
     "reflect_witness"},
    {3470794833U, 14405285865297935229ULL, "src/formats/json/patch.cppm", 273U, 1U,
     "reflect::json::patch::detail::from_value",
     "patch-frame", "checked", "",
     "reflect_witness"},
    {3531196900U, 13130295975715399547ULL, "src/formats/json/stream.cppm", 268U, 1U,
     "reflect::json::stream::stream_document::rebase",
     "stream", "checked", "",
     "reflect_witness"},
    {3688898520U, 16506647256275057633ULL, "src/formats/json/scanner.cppm", 2123U, 1U,
     "reflect::json::scanner::structural_index::build",
     "tape", "checked", "",
     "reflect_witness"},
    {3842010866U, 16267301750233464371ULL, "src/engine/engine.cppm", 1442U, 1U,
     "reflect::engine::builder::push",
     "builder-push", "checked", "",
     "reflect_witness"},
    {4040170074U, 3598414128854612175ULL, "src/formats/json/patch.cppm", 605U, 1U,
     "reflect::json::patch::detail::parse_pointer",
     "patch", "checked", "",
     "reflect_witness"},
    {4221163947U, 8249359183982511571ULL, "src/formats/json/serializer.cppm", 1730U, 1U,
     "reflect::json::stringify",
     "dom", "checked", "",
     "reflect_witness"},
};

constexpr std::size_t site_descriptor_count =
    sizeof(site_descriptors) / sizeof(site_descriptors[0]);

static_assert(site_descriptor_count == REFLECTSAN_RT_SITE_MANIFEST_COUNT,
              "site manifest count drifted");

constexpr std::size_t shadow_no_value = REFLECTSAN_RT_NO_VALUE;
constexpr std::size_t shadow_allocation_capacity =
    REFLECTSAN_RT_SHADOW_ALLOCATION_CAPACITY;
constexpr std::size_t shadow_quarantine_capacity =
    REFLECTSAN_RT_SHADOW_QUARANTINE_CAPACITY;
constexpr std::size_t shadow_provenance_capacity =
    REFLECTSAN_RT_SHADOW_PROVENANCE_CAPACITY;
constexpr std::size_t shadow_window_bytes =
    REFLECTSAN_RT_SHADOW_WINDOW_BYTES;
constexpr std::size_t shadow_align_granule =
    REFLECTSAN_RT_SHADOW_ALIGN_GRANULE;
constexpr std::size_t shadow_cell_count =
    shadow_window_bytes / shadow_align_granule;
constexpr std::uint32_t shadow_max_provenance_depth =
    REFLECTSAN_RT_SHADOW_MAX_PROVENANCE_DEPTH;
constexpr std::uint8_t shadow_redzone =
    static_cast<std::uint8_t>(REFLECTSAN_RT_SHADOW_REDZONE);
constexpr std::uint8_t shadow_scope_left =
    static_cast<std::uint8_t>(REFLECTSAN_RT_SHADOW_SCOPE_LEFT);
constexpr std::uint8_t shadow_frame_returned =
    static_cast<std::uint8_t>(REFLECTSAN_RT_SHADOW_FRAME_RETURNED);
constexpr std::uint8_t shadow_quarantined =
    static_cast<std::uint8_t>(REFLECTSAN_RT_SHADOW_QUARANTINED);

void clear_shadow_diagnostic(reflectsan_rt_diagnostic* error) noexcept {
  if (error == nullptr) {
    return;
  }
  error->code = 0U;
  error->index = shadow_no_value;
  error->offset = shadow_no_value;
  error->length = shadow_no_value;
  error->limit = shadow_no_value;
  error->detail[0] = '\0';
}

void set_shadow_diagnostic(reflectsan_rt_diagnostic* error, uint16_t code,
                           std::size_t index, std::size_t offset,
                           std::size_t length, std::size_t limit,
                           std::string_view detail) noexcept {
  if (error == nullptr) {
    return;
  }
  error->code = code;
  error->index = index;
  error->offset = offset;
  error->length = length;
  error->limit = limit;
  copy_truncated(error->detail, sizeof(error->detail), detail);
}

bool shadow_ranges_overlap(
    const reflectsan_rt_allocation_record& left,
    const reflectsan_rt_allocation_record& right) noexcept {
  if (left.size == 0U || right.size == 0U) {
    return left.base <= right.base + right.size &&
           right.base <= left.base + left.size;
  }
  return left.base < right.base + right.size &&
         right.base < left.base + left.size;
}

bool shadow_reusable_state(std::uint8_t state) noexcept {
  return state ==
             static_cast<std::uint8_t>(REFLECTSAN_RT_ALLOCATION_FREED) ||
         state ==
             static_cast<std::uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED);
}

bool shadow_is_power_of_two(std::size_t value) noexcept {
  return value != 0U && (value & (value - 1U)) == 0U;
}

void shadow_mark_live(reflectsan_rt_shadow_state* state,
                      const reflectsan_rt_allocation_record& record) noexcept {
  if (record.size == 0U || record.base < state->window_base) {
    return;
  }
  const std::size_t offset =
      static_cast<std::size_t>(record.base - state->window_base);
  if (offset >= shadow_window_bytes ||
      record.size > shadow_window_bytes - offset) {
    return;
  }
  const std::size_t end_offset = offset + record.size;
  const std::size_t first = offset / shadow_align_granule;
  const std::size_t last = (end_offset - 1U) / shadow_align_granule;
  for (std::size_t index = first;
       index <= last && index < shadow_cell_count; ++index) {
    const std::size_t granule_start = index * shadow_align_granule;
    const std::size_t granule_end = granule_start + shadow_align_granule;
    const std::size_t begin =
        granule_start > offset ? granule_start : offset;
    const std::size_t finish =
        end_offset < granule_end ? end_offset : granule_end;
    if (finish > begin) {
      state->shadow[index] =
          finish - begin >= shadow_align_granule
              ? 0U
              : static_cast<std::uint8_t>(finish - begin);
    }
  }
}

void shadow_poison(reflectsan_rt_shadow_state* state,
                   const reflectsan_rt_allocation_record& record,
                   std::uint8_t value) noexcept {
  if (record.size == 0U || record.base < state->window_base) {
    return;
  }
  const std::size_t offset =
      static_cast<std::size_t>(record.base - state->window_base);
  if (offset >= shadow_window_bytes ||
      record.size > shadow_window_bytes - offset) {
    return;
  }
  const std::size_t end_offset = offset + record.size;
  const std::size_t first = offset / shadow_align_granule;
  const std::size_t last = (end_offset - 1U) / shadow_align_granule;
  for (std::size_t index = first;
       index <= last && index < shadow_cell_count; ++index) {
    state->shadow[index] = value;
  }
}

bool shadow_provenance_derived_from(
    const reflectsan_rt_shadow_state* state, std::int32_t node,
    std::int32_t ancestor) noexcept {
  if (node < 0 || ancestor < 0) {
    return true;
  }
  if (node == ancestor) {
    return true;
  }
  std::int32_t current = node;
  for (std::uint32_t step = 0; step < shadow_max_provenance_depth; ++step) {
    if (current < 0 ||
        static_cast<std::size_t>(current) >= state->provenance_count) {
      return false;
    }
    current = state->provenance[static_cast<std::size_t>(current)].parent;
    if (current == ancestor) {
      return true;
    }
    if (current < 0) {
      return false;
    }
  }
  return false;
}

void shadow_evict_oldest(reflectsan_rt_shadow_state* state) noexcept {
  const reflectsan_rt_quarantine_entry entry =
      state->quarantine[state->quarantine_head];
  state->quarantine_head =
      (state->quarantine_head + 1U) % shadow_quarantine_capacity;
  --state->quarantine_count;
  state->quarantine_used_bytes -= entry.size;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    reflectsan_rt_allocation_record& record = state->records[index];
    if (record.id == entry.id) {
      record.state =
          static_cast<std::uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED);
      ++record.generation;
      shadow_poison(state, record, shadow_redzone);
      break;
    }
  }
}


constexpr std::size_t report_entry_capacity =
    REFLECTSAN_RT_REPORT_ENTRY_CAPACITY;
constexpr std::size_t report_provenance_depth =
    REFLECTSAN_RT_REPORT_PROVENANCE_DEPTH;

struct code_name_entry {
  uint16_t code;
  const char* name;
};

const code_name_entry code_names[] = {
    {1000U, "text_offset_out_of_range"},
    {1001U, "text_range_out_of_bounds"},
    {1002U, "dom_root_out_of_range"},
    {1003U, "dom_node_zero_not_null"},
    {1004U, "dom_node_kind_invalid"},
    {1005U, "dom_flag_invalid"},
    {1006U, "dom_node_range_out_of_bounds"},
    {1007U, "dom_child_index_out_of_range"},
    {1008U, "dom_key_offset_out_of_range"},
    {1009U, "dom_key_range_out_of_bounds"},
    {1010U, "tape_empty"},
    {1011U, "tape_kind_invalid"},
    {1012U, "tape_range_invalid"},
    {1013U, "tape_offset_out_of_range"},
    {1014U, "tape_delimiter_mismatch"},
    {1015U, "tape_literal_invalid"},
    {1016U, "tape_subtree_range_invalid"},
    {1017U, "tape_child_count_mismatch"},
    {1018U, "tape_object_member_invalid"},
    {1019U, "tape_depth_limit"},
    {1020U, "tape_trailing_tokens"},
    {1021U, "utf8_truncated"},
    {1022U, "utf8_invalid_lead"},
    {1023U, "utf8_invalid_continuation"},
    {1024U, "utf8_overlong"},
    {1025U, "utf8_surrogate"},
    {1026U, "utf8_codepoint_out_of_range"},
    {1027U, "parser_pos_out_of_bounds"},
    {1028U, "parser_source_base_overflow"},
    {1029U, "parser_pending_index_invalid"},
    {1030U, "parser_depth_exceeded"},
    {1031U, "ondemand_token_pointer_invalid"},
    {1032U, "ondemand_token_index_invalid"},
    {1033U, "ondemand_decoded_invalid_utf8"},
    {1034U, "ondemand_depth_walk_invalid"},
    {1035U, "patch_path_decode_invalid"},
    {1036U, "patch_frame_next_out_of_range"},
    {1037U, "patch_index_overflow"},
    {1038U, "patch_copy_node_invalid"},
    {1039U, "stream_segment_bounds_invalid"},
    {1040U, "stream_rebase_overflow"},
    {1041U, "stream_document_index_invalid"},
    {1042U, "builder_mark_nonmonotonic"},
    {1043U, "builder_node_index_overflow"},
    {1044U, "builder_pool_class_invalid"},
    {1045U, "builder_size_truncated"},
    {1046U, "simd_block_bounds_invalid"},
    {1047U, "simd_mask_count_mismatch"},
    {1048U, "arena_epoch_mismatch"},
    {1049U, "escape_decode_invalid"},
    {2000U, "shadow_null_access"},
    {2001U, "shadow_misaligned_access"},
    {2002U, "shadow_out_of_bounds"},
    {2003U, "shadow_unmapped_access"},
    {2004U, "shadow_provenance_mismatch"},
    {2005U, "shadow_overlapping_allocation"},
    {2006U, "shadow_invalid_region"},
    {2007U, "shadow_invalid_provenance_kind"},
    {3000U, "shadow_use_after_free"},
    {3001U, "shadow_double_free"},
    {3002U, "shadow_invalid_free"},
    {3003U, "shadow_mismatched_free"},
    {3004U, "shadow_use_after_scope"},
    {3005U, "shadow_use_after_return"},
    {3006U, "shadow_quarantine_access"},
    {3007U, "shadow_stale_generation"},
    {6000U, "config_unknown_option"},
    {6001U, "config_duplicate_conflicting_option"},
    {6002U, "config_invalid_value"},
    {6003U, "config_missing_value"},
    {6004U, "config_seed_rejected"},
    {6005U, "config_artifact_dir_required"},
    {6006U, "config_mode_mismatch"},
    {6007U, "config_abi_mismatch"},
    {6008U, "runtime_internal_failure"},
    {6009U, "runtime_allocation_table_overflow"},
    {6010U, "runtime_quarantine_overflow"},
    {6011U, "runtime_provenance_overflow"},
    {6012U, "runtime_shadow_window_overflow"},
};

constexpr std::size_t code_name_count =
    sizeof(code_names) / sizeof(code_names[0]);

const char* report_code_name(uint16_t code) noexcept {
  for (std::size_t index = 0; index < code_name_count; ++index) {
    if (code_names[index].code == code) {
      return code_names[index].name;
    }
  }
  return "unknown";
}

reflectsan_rt_category report_category_of(uint16_t code) noexcept {
  if (code < 2000U) {
    return REFLECTSAN_RT_CATEGORY_REFLECT;
  }
  if (code < 3000U) {
    return REFLECTSAN_RT_CATEGORY_ADDRESS;
  }
  if (code < 4000U) {
    return REFLECTSAN_RT_CATEGORY_TEMPORAL;
  }
  if (code < 5000U) {
    return REFLECTSAN_RT_CATEGORY_ARITHMETIC;
  }
  if (code < 6000U) {
    return REFLECTSAN_RT_CATEGORY_TYPE;
  }
  return REFLECTSAN_RT_CATEGORY_CONFIG;
}

const char* report_category_name(int value) noexcept {
  switch (value) {
    case REFLECTSAN_RT_CATEGORY_ADDRESS:
      return "address";
    case REFLECTSAN_RT_CATEGORY_TEMPORAL:
      return "temporal";
    case REFLECTSAN_RT_CATEGORY_ARITHMETIC:
      return "arithmetic";
    case REFLECTSAN_RT_CATEGORY_TYPE:
      return "type";
    case REFLECTSAN_RT_CATEGORY_REFLECT:
      return "reflect";
    case REFLECTSAN_RT_CATEGORY_CONFIG:
      return "config";
  }
  return "unknown";
}

bool report_truncated_equals(const char* stored, std::size_t capacity,
                             const char* incoming) noexcept {
  if (incoming == nullptr) {
    incoming = "";
  }
  const std::size_t stored_length = std::strlen(stored);
  std::size_t incoming_length = std::strlen(incoming);
  const std::size_t maximum = capacity - 1U;
  if (incoming_length > maximum) {
    incoming_length = maximum;
  }
  return stored_length == incoming_length &&
         std::memcmp(stored, incoming, incoming_length) == 0;
}

std::size_t report_effective_provenance_count(
    const reflectsan_rt_report_error* error) noexcept {
  if (error->provenance == nullptr) {
    return 0U;
  }
  return error->provenance_count > report_provenance_depth
             ? report_provenance_depth
             : error->provenance_count;
}

bool report_provenance_matches(const reflectsan_rt_report_entry& existing,
                               const reflectsan_rt_report_error* error) {
  const std::size_t count = report_effective_provenance_count(error);
  if (existing.provenance_count != count) {
    return false;
  }
  for (std::size_t index = 0; index < count; ++index) {
    const reflectsan_rt_provenance_entry& incoming =
        error->provenance[index];
    const reflectsan_rt_report_provenance& stored =
        existing.provenance[index];
    if (stored.site_id != incoming.site_id ||
        !report_truncated_equals(
            stored.kind, REFLECTSAN_RT_REPORT_PROVENANCE_KIND_CAPACITY,
            incoming.kind) ||
        !report_truncated_equals(
            stored.detail,
            REFLECTSAN_RT_REPORT_PROVENANCE_DETAIL_CAPACITY,
            incoming.detail)) {
      return false;
    }
  }
  return true;
}

bool report_entry_matches(const reflectsan_rt_report_entry& existing,
                          uint32_t site_id, uint32_t thread_id,
                          const reflectsan_rt_report_error* error) {
  return existing.site_id == site_id &&
         existing.thread_id == thread_id &&
         existing.code == error->code && existing.index == error->index &&
         existing.offset == error->offset &&
         existing.length == error->length && existing.limit == error->limit &&
         report_truncated_equals(existing.path,
                                 REFLECTSAN_RT_REPORT_PATH_CAPACITY,
                                 error->path) &&
         report_truncated_equals(existing.detail,
                                 REFLECTSAN_RT_REPORT_DETAIL_CAPACITY,
                                 error->detail) &&
         report_provenance_matches(existing, error);
}

}  // namespace



namespace {

struct report_fixed_sink {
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

template <std::size_t ChunkSize>
struct report_stream_sink {
  reflectsan_rt_report_write_function write = nullptr;
  void* context = nullptr;
  char buffer[ChunkSize]{};
  std::size_t used = 0;
  bool ok = true;

  void flush() noexcept {
    if (used == 0U) {
      return;
    }
    if (ok && write != nullptr) {
      ok = write(context, buffer, used) != 0;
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

template <typename Sink>
void report_append_unsigned(Sink& out, std::uint64_t value) noexcept {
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
void report_append_optional_size(Sink& out, std::size_t value) noexcept {
  if (value == REFLECTSAN_RT_NO_VALUE) {
    out.append("null");
    return;
  }
  report_append_unsigned(out, static_cast<std::uint64_t>(value));
}

template <typename Sink>
void report_append_optional_u32(Sink& out, std::uint32_t value) noexcept {
  if (value == 0U) {
    out.append("null");
    return;
  }
  report_append_unsigned(out, static_cast<std::uint64_t>(value));
}

std::size_t report_utf8_sequence_length(std::string_view text,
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
    codepoint =
        (codepoint << 6U) | (static_cast<std::uint32_t>(byte) & 0x3FU);
  }
  if (codepoint < minimum || codepoint > 0x10FFFFU ||
      (codepoint >= 0xD800U && codepoint <= 0xDFFFU)) {
    return 0;
  }
  return length;
}

template <typename Sink>
void report_append_escaped(Sink& out, std::string_view text) noexcept {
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
      const std::size_t length = report_utf8_sequence_length(text, index);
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
void report_append_optional_string(Sink& out, std::string_view text) noexcept {
  if (text.empty()) {
    out.append("null");
    return;
  }
  report_append_escaped(out, text);
}

template <typename Sink>
void report_append_provenance(
    Sink& out, const reflectsan_rt_report_entry& entry) noexcept {
  if (entry.provenance_count == 0U) {
    out.append("null");
    return;
  }
  out.push_back('[');
  bool first = true;
  for (std::size_t index = 0; index < entry.provenance_count; ++index) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    const reflectsan_rt_report_provenance& item = entry.provenance[index];
    out.append("{\"kind\":");
    report_append_escaped(out, item.kind);
    out.append(",\"site_id\":");
    report_append_unsigned(out, static_cast<std::uint64_t>(item.site_id));
    out.append(",\"detail\":");
    report_append_escaped(out, item.detail);
    out.push_back('}');
  }
  out.push_back(']');
}

template <typename Sink>
void report_append_entry(Sink& out,
                         const reflectsan_rt_report_entry& entry) noexcept {
  out.append("{\"sequence\":");
  report_append_unsigned(out, entry.sequence);
  out.append(",\"thread_id\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(entry.thread_id));
  out.append(",\"site_id\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(entry.site_id));
  out.append(",\"category\":");
  report_append_escaped(
      out, report_category_name(report_category_of(entry.code)));
  out.append(",\"code\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(entry.code));
  out.append(",\"name\":");
  report_append_escaped(out, report_code_name(entry.code));
  out.append(",\"index\":");
  report_append_optional_size(out, entry.index);
  out.append(",\"offset\":");
  report_append_optional_size(out, entry.offset);
  out.append(",\"length\":");
  report_append_optional_size(out, entry.length);
  out.append(",\"limit\":");
  report_append_optional_size(out, entry.limit);
  out.append(",\"file\":");
  report_append_optional_string(out, entry.file);
  out.append(",\"line\":");
  report_append_optional_u32(out, entry.line);
  out.append(",\"column\":");
  report_append_optional_u32(out, entry.column);
  out.append(",\"function\":");
  report_append_optional_string(out, entry.function);
  out.append(",\"path\":");
  report_append_optional_string(out, entry.path);
  out.append(",\"detail\":");
  report_append_escaped(out, entry.detail);
  out.append(",\"provenance\":");
  report_append_provenance(out, entry);
  out.push_back('}');
}

template <typename Sink>
void report_append_json(Sink& out, const reflectsan_rt_report_state& state,
                        std::string_view mode,
                        std::size_t input_size) noexcept {
  out.append("{\"schema\":\"reflectsan.report.v1\",\"mode\":");
  report_append_escaped(out, mode);
  out.append(",\"input_size\":");
  report_append_optional_size(out, input_size);
  out.append(",\"error_count\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(state.entry_count));
  out.append(",\"dropped_count\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(state.dropped_count));
  out.append(",\"errors\":[");
  bool first = true;
  for (std::size_t index = 0; index < state.entry_count; ++index) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    report_append_entry(out, state.entries[index]);
  }
  out.append("]}\n");
}


const char* replay_mode_name(int value) noexcept {
  switch (value) {
    case REFLECTSAN_RT_MODE_FAST:
      return "fast";
    case REFLECTSAN_RT_MODE_FULL:
      return "full";
    case REFLECTSAN_RT_MODE_FUZZ:
      return "fuzz";
    case REFLECTSAN_RT_MODE_CI:
      return "ci";
  }
  return "unknown";
}

template <typename Sink>
void replay_append_canonical_options(
    Sink& out, const reflectsan_rt_options& options) noexcept {
  out.append(options.continue_mode != 0U ? "continue_mode=true;"
                                         : "continue_mode=false;");
  out.append(options.exit_on_error != 0U ? "exit_on_error=true;"
                                         : "exit_on_error=false;");
  out.append(options.flush_each_report != 0U
                 ? "flush_each_report=true;"
                 : "flush_each_report=false;");
  out.append("mode=");
  out.append(replay_mode_name(options.mode));
  out.push_back(';');
  out.append("quarantine_bytes=");
  report_append_unsigned(out,
                         static_cast<std::uint64_t>(options.quarantine_bytes));
  out.push_back(';');
  out.append("report_limit=");
  report_append_unsigned(out,
                         static_cast<std::uint64_t>(options.report_limit));
  out.push_back(';');
  out.append(options.symbolize != 0U ? "symbolize=true;"
                                     : "symbolize=false;");
  out.append(options.unsigned_overflow != 0U
                 ? "unsigned_overflow=true;"
                 : "unsigned_overflow=false;");
}

template <typename Sink>
void replay_append_command_text(
    Sink& out, const reflectsan_rt_options& options) noexcept {
  out.append("reflectsan replay --mode ");
  out.append(replay_mode_name(options.mode));
  out.append(" --options \"");
  replay_append_canonical_options(out, options);
  out.append("\" --input input.bin --report report.json");
}

template <typename Sink>
void replay_append_meta_json(Sink& out,
                             const reflectsan_rt_options& options,
                             const reflectsan_rt_report_state& report,
                             std::size_t input_size,
                             std::string_view sha256) noexcept {
  char command_buffer[REFLECTSAN_RT_REPLAY_COMMAND_CAPACITY];
  report_fixed_sink command_sink{};
  command_sink.data = command_buffer;
  command_sink.capacity = sizeof(command_buffer);
  replay_append_command_text(command_sink, options);
  const std::size_t command_size =
      command_sink.size < sizeof(command_buffer) ? command_sink.size
                                                 : sizeof(command_buffer);
  out.append("{\"schema\":");
  report_append_escaped(out, "reflectsan.replay.v1");
  out.append(",\"tool_version\":");
  report_append_escaped(out, "0.1.0");
  out.append(",\"abi_version\":");
  report_append_unsigned(out, REFLECTSAN_RT_ABI_VERSION);
  out.append(",\"mode\":");
  report_append_escaped(out, replay_mode_name(options.mode));
  out.append(",\"canonical_options\":\"");
  replay_append_canonical_options(out, options);
  out.push_back('"');
  out.append(",\"input_size\":");
  report_append_unsigned(out, static_cast<std::uint64_t>(input_size));
  out.append(",\"sha256\":");
  report_append_escaped(out, sha256);
  out.append(",\"first_error\":");
  if (report.entry_count == 0U) {
    out.append("null");
  } else {
    report_append_entry(out, report.entries[0]);
  }
  out.append(",\"replay_command\":");
  report_append_escaped(
      out, std::string_view{command_buffer, command_size});
  out.append("}\n");
}

class replay_sha256_hasher {
 public:
  void update(const void* data, std::size_t size) noexcept {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    for (std::size_t index = 0; index < size; ++index) {
      buffer_[buffered_] = bytes[index];
      ++buffered_;
      if (buffered_ == sizeof(buffer_)) {
        compress(buffer_);
        buffered_ = 0U;
        total_bytes_ += 64U;
      }
    }
  }

  void finish(std::uint8_t digest[32]) noexcept {
    const std::uint64_t total_bits = (total_bytes_ + buffered_) * 8U;
    buffer_[buffered_] = 0x80U;
    ++buffered_;
    if (buffered_ > 56U) {
      while (buffered_ < sizeof(buffer_)) {
        buffer_[buffered_] = 0U;
        ++buffered_;
      }
      compress(buffer_);
      buffered_ = 0U;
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
    compress(buffer_);
    for (std::size_t index = 0; index < 8U; ++index) {
      const std::uint32_t word = state_[index];
      digest[index * 4U] = static_cast<std::uint8_t>(word >> 24U);
      digest[index * 4U + 1U] = static_cast<std::uint8_t>(word >> 16U);
      digest[index * 4U + 2U] = static_cast<std::uint8_t>(word >> 8U);
      digest[index * 4U + 3U] = static_cast<std::uint8_t>(word);
    }
  }

 private:
  static constexpr std::uint32_t rotate_right(std::uint32_t value,
                                              unsigned int amount) noexcept {
    return (value >> amount) | (value << (32U - amount));
  }

  static constexpr std::uint32_t round_constants[64] = {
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

  void compress(const std::uint8_t* block) noexcept {
    std::uint32_t words[64];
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
      const std::uint32_t sum1 = rotate_right(e, 6U) ^
                                 rotate_right(e, 11U) ^
                                 rotate_right(e, 25U);
      const std::uint32_t choice = (e & f) ^ (~e & g);
      const std::uint32_t temp1 =
          h + sum1 + choice + round_constants[index] + words[index];
      const std::uint32_t sum0 = rotate_right(a, 2U) ^
                                 rotate_right(a, 13U) ^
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

  std::uint32_t state_[8] = {0x6A09E667U, 0xBB67AE85U, 0x3C6EF372U,
                             0xA54FF53AU, 0x510E527FU, 0x9B05688CU,
                             0x1F83D9ABU, 0x5BE0CD19U};
  std::uint8_t buffer_[64]{};
  std::size_t buffered_ = 0U;
  std::uint64_t total_bytes_ = 0U;
};

std::size_t format_decimal(std::uint64_t value,
                           char out[20]) noexcept {
  char digits[20];
  std::size_t count = 0U;
  do {
    digits[count] = static_cast<char>('0' + (value % 10U));
    ++count;
    value /= 10U;
  } while (value != 0U);
  for (std::size_t index = 0; index < count; ++index) {
    out[index] = digits[count - 1U - index];
  }
  return count;
}

void replay_sha256_update_decimal(replay_sha256_hasher& hasher,
                                  std::uint64_t value) noexcept {
  char digits[20];
  const std::size_t count = format_decimal(value, digits);
  hasher.update(digits, count);
}

void replay_sha256_update_field(replay_sha256_hasher& hasher,
                                const char* data,
                                std::size_t size) noexcept {
  replay_sha256_update_decimal(hasher,
                               static_cast<std::uint64_t>(size));
  hasher.update(":", 1U);
  if (size != 0U) {
    hasher.update(data, size);
  }
  hasher.update(";", 1U);
}

void replay_sha256_update_decimal_field(replay_sha256_hasher& hasher,
                                        std::uint64_t value) noexcept {
  char digits[20];
  const std::size_t count = format_decimal(value, digits);
  replay_sha256_update_field(hasher, digits, count);
}

void replay_compute_sha256(
    const reflectsan_rt_options& options, const void* input,
    std::size_t input_size,
    char out[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY]) {
  replay_sha256_hasher hasher;
  replay_sha256_update_field(hasher, "reflectsan.replay.v1", 20U);
  replay_sha256_update_field(hasher, "0.1.0", 5U);
  replay_sha256_update_decimal_field(hasher, REFLECTSAN_RT_ABI_VERSION);
  const char* mode = replay_mode_name(options.mode);
  replay_sha256_update_field(hasher, mode, std::strlen(mode));
  char canonical[REFLECTSAN_RT_REPLAY_CANONICAL_OPTIONS_CAPACITY];
  report_fixed_sink canonical_sink{};
  canonical_sink.data = canonical;
  canonical_sink.capacity = sizeof(canonical);
  replay_append_canonical_options(canonical_sink, options);
  const std::size_t canonical_size =
      canonical_sink.size < sizeof(canonical) ? canonical_sink.size
                                              : sizeof(canonical);
  replay_sha256_update_field(hasher, canonical, canonical_size);
  replay_sha256_update_decimal(hasher,
                               static_cast<std::uint64_t>(input_size));
  hasher.update(":", 1U);
  if (input_size != 0U) {
    hasher.update(input, input_size);
  }
  hasher.update(";", 1U);
  std::uint8_t digest[32];
  hasher.finish(digest);
  constexpr char hex[] = "0123456789abcdef";
  for (std::size_t index = 0; index < 32U; ++index) {
    out[index * 2U] = hex[(digest[index] >> 4U) & 0x0FU];
    out[index * 2U + 1U] = hex[digest[index] & 0x0FU];
  }
  out[64] = '\0';
}

void clear_replay_error(reflectsan_rt_replay_error* error) noexcept {
  if (error == nullptr) {
    return;
  }
  error->code = REFLECTSAN_RT_REPLAY_OK;
  error->detail[0] = '\0';
}

void set_replay_error(reflectsan_rt_replay_error* error, int code,
                      std::string_view detail) noexcept {
  if (error == nullptr) {
    return;
  }
  error->code = code;
  copy_truncated(error->detail, sizeof(error->detail), detail);
}

int replay_write_file_chunk(void* context, const char* data,
                            std::size_t size) noexcept {
  auto* stream = static_cast<std::ofstream*>(context);
  stream->write(data, static_cast<std::streamsize>(size));
  return stream->good() ? 1 : 0;
}

constexpr uint16_t witness_text_offset_out_of_range = 1000U;
constexpr uint16_t witness_text_range_out_of_bounds = 1001U;
constexpr uint16_t witness_utf8_truncated = 1021U;
constexpr uint16_t witness_utf8_invalid_lead = 1022U;
constexpr uint16_t witness_utf8_invalid_continuation = 1023U;
constexpr uint16_t witness_utf8_overlong = 1024U;
constexpr uint16_t witness_utf8_surrogate = 1025U;
constexpr uint16_t witness_utf8_codepoint_out_of_range = 1026U;
constexpr uint16_t witness_parser_pos_out_of_bounds = 1027U;
constexpr uint16_t witness_parser_source_base_overflow = 1028U;
constexpr uint16_t witness_parser_pending_index_invalid = 1029U;
constexpr uint16_t witness_parser_depth_exceeded = 1030U;
constexpr uint16_t witness_ondemand_token_pointer_invalid = 1031U;
constexpr uint16_t witness_ondemand_token_index_invalid = 1032U;
constexpr uint16_t witness_ondemand_depth_walk_invalid = 1034U;
constexpr uint16_t witness_patch_path_decode_invalid = 1035U;
constexpr uint16_t witness_patch_frame_next_out_of_range = 1036U;
constexpr uint16_t witness_patch_copy_node_invalid = 1038U;
constexpr uint16_t witness_stream_segment_bounds_invalid = 1039U;
constexpr uint16_t witness_stream_rebase_overflow = 1040U;
constexpr uint16_t witness_builder_mark_nonmonotonic = 1042U;
constexpr uint16_t witness_builder_node_index_overflow = 1043U;
constexpr uint16_t witness_builder_pool_class_invalid = 1044U;
constexpr uint16_t witness_builder_size_truncated = 1045U;
constexpr uint16_t witness_simd_block_bounds_invalid = 1046U;
constexpr uint16_t witness_simd_mask_count_mismatch = 1047U;
constexpr uint16_t witness_escape_decode_invalid = 1049U;

void clear_witness_diagnostic(reflectsan_rt_diagnostic* diagnostic) noexcept {
  clear_shadow_diagnostic(diagnostic);
}

void set_witness_diagnostic(reflectsan_rt_diagnostic* diagnostic,
                            uint16_t code_value, std::size_t index,
                            std::size_t offset, std::size_t length,
                            std::size_t limit,
                            std::string_view detail) noexcept {
  set_shadow_diagnostic(diagnostic, code_value, index, offset, length, limit,
                        detail);
}

std::size_t witness_popcount(uint64_t value) noexcept {
  std::size_t count = 0U;
  while (value != 0U) {
    value &= value - 1U;
    ++count;
  }
  return count;
}

struct witness_utf8_problem {
  uint16_t code = 0U;
  std::size_t index = shadow_no_value;
  std::size_t offset = shadow_no_value;
  std::size_t length = shadow_no_value;
  std::size_t limit = shadow_no_value;
  const char* detail = "";
};

bool witness_validate_utf8(std::string_view text,
                           witness_utf8_problem* problem) noexcept {
  const std::size_t size = text.size();
  const auto byte_at = [&](std::size_t position) noexcept -> unsigned char {
    return static_cast<unsigned char>(text[position]);
  };
  const auto is_continuation = [](unsigned char byte) noexcept {
    return byte >= 0x80U && byte <= 0xBFU;
  };
  const auto fail = [&](uint16_t code_value, std::size_t index,
                        std::size_t sequence_start,
                        const char* detail) noexcept {
    if (problem != nullptr) {
      problem->code = code_value;
      problem->index = index;
      problem->offset = sequence_start;
      problem->length = shadow_no_value;
      problem->limit = size;
      problem->detail = detail;
    }
    return false;
  };
  std::size_t position = 0U;
  while (position < size) {
    const unsigned char lead = byte_at(position);
    if (lead < 0x80U) {
      ++position;
      continue;
    }
    if (lead >= 0x80U && lead <= 0xBFU) {
      return fail(witness_utf8_invalid_lead, position, position,
                  "unexpected continuation byte");
    }
    if (lead == 0xC0U || lead == 0xC1U) {
      return fail(witness_utf8_overlong, position, position,
                  "overlong two-byte lead");
    }
    if (lead >= 0xF5U) {
      return fail(witness_utf8_codepoint_out_of_range, position, position,
                  "lead byte encodes a code point above U+10FFFF");
    }
    if (lead >= 0xC2U && lead <= 0xDFU) {
      if (size - position < 2U) {
        return fail(witness_utf8_truncated, position, position,
                    "truncated two-byte sequence");
      }
      if (!is_continuation(byte_at(position + 1U))) {
        return fail(witness_utf8_invalid_continuation, position + 1U,
                    position, "invalid two-byte continuation");
      }
      position += 2U;
      continue;
    }
    if (lead >= 0xE0U && lead <= 0xEFU) {
      if (size - position < 3U) {
        return fail(witness_utf8_truncated, position, position,
                    "truncated three-byte sequence");
      }
      const unsigned char second = byte_at(position + 1U);
      if (!is_continuation(second)) {
        return fail(witness_utf8_invalid_continuation, position + 1U,
                    position, "invalid three-byte continuation");
      }
      if (lead == 0xE0U && second < 0xA0U) {
        return fail(witness_utf8_overlong, position, position,
                    "overlong three-byte sequence");
      }
      if (lead == 0xEDU && second > 0x9FU) {
        return fail(witness_utf8_surrogate, position, position,
                    "surrogate code point");
      }
      if (!is_continuation(byte_at(position + 2U))) {
        return fail(witness_utf8_invalid_continuation, position + 2U,
                    position, "invalid three-byte continuation");
      }
      position += 3U;
      continue;
    }
    if (lead >= 0xF0U && lead <= 0xF4U) {
      if (size - position < 4U) {
        return fail(witness_utf8_truncated, position, position,
                    "truncated four-byte sequence");
      }
      const unsigned char second = byte_at(position + 1U);
      if (!is_continuation(second)) {
        return fail(witness_utf8_invalid_continuation, position + 1U,
                    position, "invalid four-byte continuation");
      }
      if (lead == 0xF0U && second < 0x90U) {
        return fail(witness_utf8_overlong, position, position,
                    "overlong four-byte sequence");
      }
      if (lead == 0xF4U && second > 0x8FU) {
        return fail(witness_utf8_codepoint_out_of_range, position, position,
                    "four-byte sequence exceeds U+10FFFF");
      }
      if (!is_continuation(byte_at(position + 2U))) {
        return fail(witness_utf8_invalid_continuation, position + 2U,
                    position, "invalid four-byte continuation");
      }
      if (!is_continuation(byte_at(position + 3U))) {
        return fail(witness_utf8_invalid_continuation, position + 3U,
                    position, "invalid four-byte continuation");
      }
      position += 4U;
      continue;
    }
    return fail(witness_utf8_invalid_lead, position, position,
                "invalid UTF-8 lead byte");
  }
  if (problem != nullptr) {
    problem->code = 0U;
    problem->index = shadow_no_value;
    problem->offset = shadow_no_value;
    problem->length = shadow_no_value;
    problem->limit = size;
    problem->detail = "";
  }
  return true;
}

std::string_view witness_text_view(const char* text, std::size_t length) {
  if (text == nullptr) {
    return {};
  }
  return std::string_view{text, length};
}

bool witness_validate_text_range(std::size_t arena_size, uint32_t offset,
                                 uint32_t length,
                                 reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::size_t start = static_cast<std::size_t>(offset);
  const std::size_t extent = static_cast<std::size_t>(length);
  if (start > arena_size) {
    set_witness_diagnostic(diagnostic, witness_text_offset_out_of_range,
                           shadow_no_value, start, extent, arena_size,
                           "text offset exceeds arena size");
    return false;
  }
  if (extent > arena_size - start) {
    set_witness_diagnostic(diagnostic, witness_text_range_out_of_bounds,
                           shadow_no_value, start, extent, arena_size,
                           "text range exceeds arena size");
    return false;
  }
  return true;
}

bool witness_validate_parser(const reflectsan_rt_parser_witness* witness,
                             reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (witness == nullptr) {
    return false;
  }
  if (witness->position > witness->input_size) {
    set_witness_diagnostic(diagnostic, witness_parser_pos_out_of_bounds,
                           shadow_no_value, witness->position, shadow_no_value,
                           witness->input_size,
                           "parser position exceeds input size");
    return false;
  }
  constexpr uint64_t max_source =
      static_cast<uint64_t>(std::numeric_limits<uint32_t>::max());
  if (witness->source_base > max_source ||
      static_cast<uint64_t>(witness->input_size) >
          max_source - witness->source_base) {
    set_witness_diagnostic(
        diagnostic, witness_parser_source_base_overflow, shadow_no_value,
        static_cast<std::size_t>(witness->source_base), witness->input_size,
        static_cast<std::size_t>(max_source),
        "parser source base plus input size exceeds uint32 offsets");
    return false;
  }
  if (witness->depth > witness->max_depth) {
    set_witness_diagnostic(diagnostic, witness_parser_depth_exceeded,
                           shadow_no_value, witness->depth, shadow_no_value,
                           witness->max_depth,
                           "parser depth exceeds configured maximum");
    return false;
  }
  if (witness->require_empty_pending != 0U &&
      witness->pending_count != 0U) {
    set_witness_diagnostic(diagnostic, witness_parser_pending_index_invalid,
                           witness->pending_count, shadow_no_value,
                           shadow_no_value, 0U,
                           "parser retains pending member indexes");
    return false;
  }
  return true;
}

bool witness_validate_ondemand_token_pointer(
    std::size_t token_count, std::size_t token_offset,
    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (token_offset >= token_count) {
    set_witness_diagnostic(
        diagnostic, witness_ondemand_token_pointer_invalid,
        shadow_no_value, token_offset, shadow_no_value, token_count,
        "on-demand token pointer lies outside the token array");
    return false;
  }
  return true;
}

bool witness_validate_ondemand_token_index(
    std::size_t token_count, std::size_t token_index,
    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (token_index >= token_count) {
    set_witness_diagnostic(
        diagnostic, witness_ondemand_token_index_invalid, shadow_no_value,
        token_index, shadow_no_value, token_count,
        "on-demand token index exceeds the token array");
    return false;
  }
  return true;
}

bool witness_validate_ondemand_depth_walk(
    std::size_t token_count, std::size_t self_index, std::size_t depth,
    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (token_count == 0U || self_index >= token_count) {
    set_witness_diagnostic(
        diagnostic, witness_ondemand_depth_walk_invalid, shadow_no_value,
        self_index, depth, token_count,
        "on-demand depth walk token index exceeds the token array");
    return false;
  }
  if (depth > self_index) {
    set_witness_diagnostic(
        diagnostic, witness_ondemand_depth_walk_invalid, shadow_no_value,
        self_index, depth, token_count,
        "on-demand depth exceeds preceding token count");
    return false;
  }
  return true;
}

bool witness_validate_simd_block(
    const reflectsan_rt_simd_block_witness* witness,
    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (witness == nullptr) {
    return false;
  }
  if (witness->block_offset > witness->input_size ||
      witness->block_length > witness->input_size - witness->block_offset) {
    set_witness_diagnostic(diagnostic, witness_simd_block_bounds_invalid,
                           shadow_no_value, witness->block_offset,
                           witness->block_length, witness->input_size,
                           "SIMD block exceeds input size");
    return false;
  }
  if (witness->block_length > 64U) {
    set_witness_diagnostic(diagnostic, witness_simd_block_bounds_invalid,
                           shadow_no_value, witness->block_offset,
                           witness->block_length, 64U,
                           "SIMD block exceeds 64-byte classifier width");
    return false;
  }
  const std::size_t valid_count =
      witness_popcount(witness->valid_mask);
  if (valid_count != witness->block_length) {
    set_witness_diagnostic(diagnostic, witness_simd_mask_count_mismatch,
                           shadow_no_value, valid_count,
                           witness->block_length, 64U,
                           "SIMD valid mask popcount differs from block length");
    return false;
  }
  const uint64_t outside = witness->observed_mask & ~witness->valid_mask;
  if (outside != 0U) {
    set_witness_diagnostic(diagnostic, witness_simd_mask_count_mismatch,
                           shadow_no_value, witness->block_offset,
                           witness_popcount(outside), witness->block_length,
                           "SIMD observed mask sets bits outside the valid "
                           "region");
    return false;
  }
  return true;
}

bool witness_validate_stream_segment(std::size_t input_size,
                                     std::size_t begin, std::size_t end,
                                     reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (begin > end) {
    set_witness_diagnostic(diagnostic, witness_stream_segment_bounds_invalid,
                           shadow_no_value, begin, shadow_no_value, end,
                           "stream segment end precedes begin");
    return false;
  }
  if (end > input_size) {
    set_witness_diagnostic(diagnostic, witness_stream_segment_bounds_invalid,
                           shadow_no_value, end, shadow_no_value, input_size,
                           "stream segment exceeds input size");
    return false;
  }
  return true;
}

bool witness_validate_stream_rebase(std::size_t source_size,
                                    std::size_t base, std::size_t length,
                                    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (base > source_size) {
    set_witness_diagnostic(diagnostic, witness_stream_rebase_overflow,
                           shadow_no_value, base, length, source_size,
                           "stream rebase base exceeds source size");
    return false;
  }
  if (length > source_size - base) {
    set_witness_diagnostic(diagnostic, witness_stream_rebase_overflow,
                           shadow_no_value, base, length, source_size,
                           "stream rebase range exceeds source size");
    return false;
  }
  return true;
}

bool witness_validate_patch_path_token(const char* token, std::size_t length,
                                       reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::string_view text = witness_text_view(token, length);
  witness_utf8_problem problem;
  if (witness_validate_utf8(text, &problem)) {
    return true;
  }
  set_witness_diagnostic(diagnostic, witness_patch_path_decode_invalid,
                         problem.index, problem.offset, problem.length,
                         text.size(),
                         "decoded patch path token is not valid UTF-8");
  return false;
}

bool witness_validate_patch_frame_next(std::size_t source_size,
                                       std::size_t next,
                                       reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (next > source_size) {
    set_witness_diagnostic(diagnostic, witness_patch_frame_next_out_of_range,
                           shadow_no_value, next, shadow_no_value, source_size,
                           "patch frame next index exceeds source size");
    return false;
  }
  return true;
}

bool witness_validate_patch_node(uint8_t kind_value,
                                 reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  constexpr uint8_t max_kind = 6U;
  if (kind_value > max_kind) {
    set_witness_diagnostic(diagnostic, witness_patch_copy_node_invalid,
                           shadow_no_value, kind_value, shadow_no_value,
                           max_kind,
                           "copied node kind is outside the engine kind range");
    return false;
  }
  return true;
}

bool witness_validate_builder_mark(std::size_t mark,
                                   std::size_t current_size,
                                   reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (mark > current_size) {
    set_witness_diagnostic(diagnostic, witness_builder_mark_nonmonotonic,
                           shadow_no_value, mark, current_size, current_size,
                           "builder mark exceeds the current table size");
    return false;
  }
  return true;
}

bool witness_validate_builder_mark_history(
    std::size_t mark, std::size_t current_size, std::size_t previous_end,
    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  if (mark > current_size) {
    set_witness_diagnostic(diagnostic, witness_builder_mark_nonmonotonic,
                           shadow_no_value, mark, current_size, current_size,
                           "builder mark exceeds the current table size");
    return false;
  }
  if (previous_end > current_size) {
    set_witness_diagnostic(
        diagnostic, witness_builder_mark_nonmonotonic, shadow_no_value,
        previous_end, mark, current_size,
        "builder mark history exceeds the current table size");
    return false;
  }
  if (mark < previous_end) {
    set_witness_diagnostic(
        diagnostic, witness_builder_mark_nonmonotonic, shadow_no_value, mark,
        previous_end, current_size,
        "builder mark precedes previously closed range");
    return false;
  }
  return true;
}

bool witness_validate_builder_node_index(std::size_t node_count,
                                         std::size_t index,
                                         reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::size_t max_index =
      static_cast<std::size_t>(std::numeric_limits<uint32_t>::max());
  if (node_count == 0U) {
    set_witness_diagnostic(diagnostic, witness_builder_node_index_overflow,
                           shadow_no_value, index, shadow_no_value, 0U,
                           "builder node table is empty after push");
    return false;
  }
  if (index >= node_count) {
    set_witness_diagnostic(diagnostic, witness_builder_node_index_overflow,
                           index, index, shadow_no_value, node_count,
                           "builder node index exceeds the node table");
    return false;
  }
  if (index > max_index) {
    set_witness_diagnostic(diagnostic, witness_builder_node_index_overflow,
                           index, index, shadow_no_value, max_index,
                           "builder node index exceeds uint32 range");
    return false;
  }
  return true;
}

bool witness_validate_builder_size(std::size_t current_size,
                                   std::size_t add_size,
                                   reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::size_t max_size =
      static_cast<std::size_t>(std::numeric_limits<uint32_t>::max());
  if (add_size > max_size) {
    set_witness_diagnostic(diagnostic, witness_builder_size_truncated,
                           shadow_no_value, current_size, add_size, max_size,
                           "builder append size exceeds uint32 range");
    return false;
  }
  if (current_size > max_size - add_size) {
    set_witness_diagnostic(diagnostic, witness_builder_size_truncated,
                           shadow_no_value, current_size, add_size, max_size,
                           "builder append end offset exceeds uint32 range");
    return false;
  }
  return true;
}

bool witness_validate_builder_pool_class(std::size_t requested_bytes,
                                         std::size_t size_class,
                                         std::size_t min_bytes,
                                         std::size_t class_count,
                                         reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::size_t bits = static_cast<std::size_t>(
      std::numeric_limits<std::size_t>::digits);
  if (min_bytes == 0U || class_count == 0U || size_class > class_count ||
      requested_bytes == 0U || class_count > bits) {
    set_witness_diagnostic(diagnostic, witness_builder_pool_class_invalid,
                           shadow_no_value, size_class, requested_bytes,
                           class_count,
                           "builder pool size class is out of range");
    return false;
  }
  const auto class_bytes = [&](std::size_t index) -> std::size_t {
    const std::size_t shift = index;
    if (shift >= bits ||
        min_bytes > (std::numeric_limits<std::size_t>::max() >> shift)) {
      return 0U;
    }
    return min_bytes << shift;
  };
  if (size_class < class_count) {
    const std::size_t capacity = class_bytes(size_class);
    if (capacity == 0U || requested_bytes > capacity ||
        (size_class > 0U &&
         requested_bytes <= class_bytes(size_class - 1U))) {
      set_witness_diagnostic(diagnostic, witness_builder_pool_class_invalid,
                             shadow_no_value, size_class, requested_bytes,
                             capacity,
                             "builder pool class does not cover the requested "
                             "size");
      return false;
    }
    return true;
  }
  const std::size_t largest = class_bytes(class_count - 1U);
  if (largest == 0U || requested_bytes <= largest) {
    set_witness_diagnostic(
        diagnostic, witness_builder_pool_class_invalid, shadow_no_value,
        size_class, requested_bytes, largest,
        "builder pool large sentinel requires a request above pooled classes");
    return false;
  }
  return true;
}

bool witness_validate_escape_decode(const char* decoded, std::size_t length,
                                    reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  const std::string_view text = witness_text_view(decoded, length);
  witness_utf8_problem problem;
  if (witness_validate_utf8(text, &problem)) {
    return true;
  }
  set_witness_diagnostic(diagnostic, witness_escape_decode_invalid,
                         problem.index, problem.offset, problem.length,
                         problem.limit,
                         "decoded string output is not valid UTF-8");
  return false;
}

bool witness_validate_utf8_text(const char* text, std::size_t length,
                                reflectsan_rt_diagnostic* diagnostic) {
  clear_witness_diagnostic(diagnostic);
  witness_utf8_problem problem;
  if (witness_validate_utf8(witness_text_view(text, length), &problem)) {
    return true;
  }
  set_witness_diagnostic(diagnostic, problem.code, problem.index,
                         problem.offset, problem.length, problem.limit,
                         problem.detail);
  return false;
}

int witness_hook_apply(reflectsan_rt_witness_state* state, uint32_t site_id,
                       bool valid, const reflectsan_rt_diagnostic& diagnostic) {
  if (state == nullptr) {
    return 0;
  }
  ++state->checks_checked;
  if (valid) {
    return 1;
  }
  state->violation_seen = 1U;
  ++state->violations_seen;
  reflectsan_rt_report_error error{};
  error.code = diagnostic.code;
  error.index = diagnostic.index;
  error.offset = diagnostic.offset;
  error.length = diagnostic.length;
  error.limit = diagnostic.limit;
  error.detail = diagnostic.detail;
  const reflectsan_rt_site_descriptor* site = reflectsan_rt_site_find(site_id);
  reflectsan_rt_report_location location{};
  const reflectsan_rt_report_location* location_ptr = nullptr;
  if (site != nullptr) {
    location.file = site->file;
    location.line = site->line;
    location.column = site->column;
    location.function = site->function;
    location_ptr = &location;
  }
  static_cast<void>(reflectsan_rt_report_add(
      &state->report, site_id, state->thread_id, &error, location_ptr));
  return 0;
}

}  // namespace

extern "C" {

uint32_t reflectsan_rt_abi_version(void) {
  return REFLECTSAN_RT_ABI_VERSION;
}

const char* reflectsan_rt_tool_version(void) {
  return "0.1.0";
}

const char* reflectsan_rt_report_schema(void) {
  return "reflectsan.report.v1";
}

const char* reflectsan_rt_replay_schema(void) {
  return "reflectsan.replay.v1";
}

const char* reflectsan_rt_mode_name(int value) {
  switch (value) {
    case REFLECTSAN_RT_MODE_FAST:
      return "fast";
    case REFLECTSAN_RT_MODE_FULL:
      return "full";
    case REFLECTSAN_RT_MODE_FUZZ:
      return "fuzz";
    case REFLECTSAN_RT_MODE_CI:
      return "ci";
  }
  return "unknown";
}

int reflectsan_rt_parse_mode(const char* text, reflectsan_rt_mode* out) {
  if (text == nullptr || out == nullptr) {
    return 0;
  }
  if (std::strcmp(text, "fast") == 0) {
    *out = REFLECTSAN_RT_MODE_FAST;
    return 1;
  }
  if (std::strcmp(text, "full") == 0) {
    *out = REFLECTSAN_RT_MODE_FULL;
    return 1;
  }
  if (std::strcmp(text, "fuzz") == 0) {
    *out = REFLECTSAN_RT_MODE_FUZZ;
    return 1;
  }
  if (std::strcmp(text, "ci") == 0) {
    *out = REFLECTSAN_RT_MODE_CI;
    return 1;
  }
  return 0;
}

int reflectsan_rt_mode_compatible(int compiled, int selected) {
  if (!valid_mode(compiled) || !valid_mode(selected)) {
    return 0;
  }
  return mode_compatible(compiled, selected);
}

int reflectsan_rt_compiled_default_mode(void) {
  return compiled_default_mode_value();
}

size_t reflectsan_rt_compiled_default_quarantine_bytes(void) {
  return compiled_quarantine_bytes;
}

size_t reflectsan_rt_compiled_default_report_limit(void) {
  return compiled_report_limit;
}

int reflectsan_rt_options_defaults(int mode, reflectsan_rt_options* out) {
  if (out == nullptr || !valid_mode(mode)) {
    return 0;
  }
  std::memset(out, 0, sizeof(*out));
  out->mode = mode;
  out->quarantine_bytes =
      mode == REFLECTSAN_RT_MODE_FAST ? 0U : compiled_quarantine_bytes;
  out->report_limit = compiled_report_limit;
  out->exit_on_error = 1U;
  return 1;
}

int reflectsan_rt_parse_options(const char* text, reflectsan_rt_options* out,
                                reflectsan_rt_option_error* error) {
  if (error != nullptr) {
    error->code = REFLECTSAN_RT_CONFIG_OK;
    error->key[0] = '\0';
    error->detail[0] = '\0';
  }
  if (text == nullptr || out == nullptr) {
    set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, "",
                     "text and out must not be null");
    return 0;
  }
  const std::string_view input{text};
  option_layer layer;
  std::size_t position = 0;
  while (position < input.size()) {
    while (position < input.size() &&
           is_separator(input[position])) {
      ++position;
    }
    if (position >= input.size()) {
      break;
    }
    const std::size_t start = position;
    while (position < input.size() &&
           !is_separator(input[position])) {
      ++position;
    }
    const std::string_view token =
        input.substr(start, position - start);
    const std::size_t equals = token.find('=');
    if (equals == std::string_view::npos || equals == 0U) {
      set_option_error(error, REFLECTSAN_RT_CONFIG_MISSING_VALUE, token,
                       "option must use key=value syntax");
      return 0;
    }
    const std::string_view key = token.substr(0, equals);
    const std::string_view value = token.substr(equals + 1U);
    if (value.empty()) {
      set_option_error(error, REFLECTSAN_RT_CONFIG_MISSING_VALUE, key,
                       "option value is empty");
      return 0;
    }
    if (key == "seed") {
      set_option_error(error, REFLECTSAN_RT_CONFIG_SEED_NOT_SUPPORTED, key,
                       "seed is not supported; option order is fixed");
      return 0;
    }
    if (key == "mode") {
      int parsed = REFLECTSAN_RT_MODE_FULL;
      if (!parse_mode_view(value, parsed)) {
        set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                         "mode must be fast, full, fuzz, or ci");
        return 0;
      }
      if (!assign_option(layer.has_mode, layer.mode, parsed, key,
                         error)) {
        return 0;
      }
    } else if (key == "quarantine_bytes") {
      std::size_t parsed = 0;
      if (!parse_size(key, value, parsed, error) ||
          !assign_option(layer.has_quarantine_bytes,
                         layer.quarantine_bytes, parsed, key, error)) {
        return 0;
      }
    } else if (key == "report_limit") {
      std::size_t parsed = 0;
      if (!parse_size(key, value, parsed, error)) {
        return 0;
      }
      if (parsed == 0U) {
        set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                         "report_limit must be at least 1");
        return 0;
      }
      if (!assign_option(layer.has_report_limit, layer.report_limit,
                         parsed, key, error)) {
        return 0;
      }
    } else if (key == "continue_mode" || key == "exit_on_error" ||
               key == "symbolize" || key == "flush_each_report" ||
               key == "unsigned_overflow") {
      bool parsed = false;
      if (!parse_bool(value, parsed)) {
        set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                         "boolean options accept true, false, 1, or 0");
        return 0;
      }
      bool assigned = true;
      if (key == "continue_mode") {
        assigned = assign_option(layer.has_continue_mode,
                                 layer.continue_mode, parsed, key, error);
      } else if (key == "exit_on_error") {
        assigned = assign_option(layer.has_exit_on_error,
                                 layer.exit_on_error, parsed, key, error);
      } else if (key == "symbolize") {
        assigned = assign_option(layer.has_symbolize, layer.symbolize,
                                 parsed, key, error);
      } else if (key == "flush_each_report") {
        assigned = assign_option(layer.has_flush_each_report,
                                 layer.flush_each_report, parsed, key,
                                 error);
      } else {
        assigned = assign_option(layer.has_unsigned_overflow,
                                 layer.unsigned_overflow, parsed, key,
                                 error);
      }
      if (!assigned) {
        return 0;
      }
    } else if (key == "artifact_dir") {
      bool invalid_byte = false;
      for (const char character : value) {
        const unsigned char byte =
            static_cast<unsigned char>(character);
        if (byte < 0x20U || byte == 0x7FU) {
          invalid_byte = true;
          break;
        }
      }
      if (invalid_byte) {
        set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                         "artifact_dir contains a control byte");
        return 0;
      }
      if (value.size() >= REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY) {
        set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE, key,
                         "artifact_dir exceeds the C ABI capacity");
        return 0;
      }
      char candidate[REFLECTSAN_RT_ARTIFACT_DIR_CAPACITY] = {};
      copy_truncated(candidate, sizeof(candidate), value);
      if (layer.has_artifact_dir &&
          std::string_view{layer.artifact_dir} !=
              std::string_view{candidate}) {
        set_option_error(error,
                         REFLECTSAN_RT_CONFIG_DUPLICATE_CONFLICTING_KEY, key,
                         "option is specified with conflicting values");
        return 0;
      }
      if (!layer.has_artifact_dir) {
        layer.has_artifact_dir = true;
        std::memcpy(layer.artifact_dir, candidate, sizeof(candidate));
      }
    } else {
      set_option_error(error, REFLECTSAN_RT_CONFIG_UNKNOWN_KEY, key,
                       "unknown option key");
      return 0;
    }
  }

  const int selected =
      layer.has_mode ? layer.mode : compiled_default_mode_value();
  if (enforce_compiled_mode &&
      !mode_compatible(compiled_default_mode_value(), selected)) {
    set_option_error(error, REFLECTSAN_RT_CONFIG_MODE_MISMATCH, "mode",
                     "runtime mode is incompatible with the compiled build mode");
    return 0;
  }
  reflectsan_rt_options resolved{};
  resolved.mode = selected;
  resolved.quarantine_bytes =
      layer.has_quarantine_bytes
          ? layer.quarantine_bytes
          : (selected == static_cast<int>(REFLECTSAN_RT_MODE_FAST)
                 ? 0U
                 : compiled_quarantine_bytes);
  resolved.report_limit = layer.has_report_limit
                              ? layer.report_limit
                              : compiled_report_limit;
  if (resolved.report_limit == 0U) {
    set_option_error(error, REFLECTSAN_RT_CONFIG_INVALID_VALUE,
                     "report_limit", "report_limit must be at least 1");
    return 0;
  }
  resolved.continue_mode =
      layer.has_continue_mode && layer.continue_mode ? 1U : 0U;
  resolved.exit_on_error =
      layer.has_exit_on_error ? (layer.exit_on_error ? 1U : 0U) : 1U;
  resolved.symbolize =
      layer.has_symbolize && layer.symbolize ? 1U : 0U;
  resolved.flush_each_report =
      layer.has_flush_each_report && layer.flush_each_report ? 1U : 0U;
  resolved.unsigned_overflow =
      layer.has_unsigned_overflow && layer.unsigned_overflow ? 1U : 0U;
  if (selected == static_cast<int>(REFLECTSAN_RT_MODE_FAST) &&
      resolved.unsigned_overflow != 0U) {
    set_option_error(
        error, REFLECTSAN_RT_CONFIG_MODE_MISMATCH, "unsigned_overflow",
        "unsigned_overflow is only available in full, fuzz, and ci modes");
    return 0;
  }
  if (layer.has_artifact_dir) {
    copy_truncated(resolved.artifact_dir, sizeof(resolved.artifact_dir),
                   layer.artifact_dir);
  }
  if (selected == static_cast<int>(REFLECTSAN_RT_MODE_FUZZ) &&
      resolved.artifact_dir[0] == '\0') {
    set_option_error(error, REFLECTSAN_RT_CONFIG_ARTIFACT_DIR_REQUIRED,
                     "artifact_dir", "fuzz mode requires artifact_dir");
    return 0;
  }
  *out = resolved;
  return 1;
}

uint64_t reflectsan_rt_site_key(const char* path, uint32_t line,
                                uint32_t column, const char* function,
                                const char* check_class, uint32_t ordinal) {
  return compute_site_key(path, line, column, function, check_class, ordinal);
}

uint32_t reflectsan_rt_site_id(const char* path, uint32_t line,
                               uint32_t column, const char* function,
                               const char* check_class, uint32_t ordinal) {
  return fold_site_key(
      compute_site_key(path, line, column, function, check_class, ordinal));
}

size_t reflectsan_rt_site_manifest_count(void) {
  return site_descriptor_count;
}

const reflectsan_rt_site_descriptor* reflectsan_rt_site_manifest(void) {
  return site_descriptors;
}

int reflectsan_rt_site_manifest_valid(void) {
  for (std::size_t index = 0; index < site_descriptor_count; ++index) {
    const reflectsan_rt_site_descriptor& site = site_descriptors[index];
    const std::uint64_t key =
        compute_site_key(site.file, site.line, site.column, site.function,
                         site.check_class, 0U);
    if (site.site_key != key || site.site_id != fold_site_key(key)) {
      return 0;
    }
    if (index > 0U) {
      const reflectsan_rt_site_descriptor& previous =
          site_descriptors[index - 1U];
      if (site.site_id <= previous.site_id) {
        return 0;
      }
    }
    for (std::size_t other = 0; other < index; ++other) {
      if (site_descriptors[other].site_key == site.site_key) {
        return 0;
      }
    }
  }
  return 1;
}

const reflectsan_rt_site_descriptor* reflectsan_rt_site_find(
    uint32_t site_id) {
  for (std::size_t index = 0; index < site_descriptor_count; ++index) {
    if (site_descriptors[index].site_id == site_id) {
      return &site_descriptors[index];
    }
  }
  return nullptr;
}

const char* reflectsan_rt_region_name(int value) {
  switch (value) {
    case REFLECTSAN_RT_REGION_HEAP:
      return "heap";
    case REFLECTSAN_RT_REGION_STACK:
      return "stack";
    case REFLECTSAN_RT_REGION_GLOBAL:
      return "global";
    case REFLECTSAN_RT_REGION_ARENA:
      return "arena";
    case REFLECTSAN_RT_REGION_RETURN_SLOT:
      return "return_slot";
  }
  return "unknown";
}

const char* reflectsan_rt_allocation_state_name(int value) {
  switch (value) {
    case REFLECTSAN_RT_ALLOCATION_LIVE:
      return "live";
    case REFLECTSAN_RT_ALLOCATION_FREED:
      return "freed";
    case REFLECTSAN_RT_ALLOCATION_QUARANTINED:
      return "quarantined";
    case REFLECTSAN_RT_ALLOCATION_RECYCLED:
      return "recycled";
    case REFLECTSAN_RT_ALLOCATION_SCOPE_LEFT:
      return "scope_left";
    case REFLECTSAN_RT_ALLOCATION_FRAME_RETURNED:
      return "frame_returned";
  }
  return "unknown";
}

const char* reflectsan_rt_provenance_kind_name(int value) {
  switch (value) {
    case REFLECTSAN_RT_PROVENANCE_ALLOC:
      return "alloc";
    case REFLECTSAN_RT_PROVENANCE_FREE:
      return "free";
    case REFLECTSAN_RT_PROVENANCE_SCOPE:
      return "scope";
    case REFLECTSAN_RT_PROVENANCE_ARENA:
      return "arena";
    case REFLECTSAN_RT_PROVENANCE_EPOCH:
      return "epoch";
    case REFLECTSAN_RT_PROVENANCE_COPY:
      return "copy";
  }
  return "unknown";
}

int reflectsan_rt_shadow_init(reflectsan_rt_shadow_state* state,
                              size_t quarantine_bytes,
                              uintptr_t window_base) {
  if (state == nullptr) {
    return 0;
  }
  std::memset(state, 0, sizeof(*state));
  state->window_base = window_base;
  state->quarantine_capacity_bytes = quarantine_bytes;
  state->next_id = 1U;
  std::memset(state->shadow, REFLECTSAN_RT_SHADOW_REDZONE,
              sizeof(state->shadow));
  return 1;
}

size_t reflectsan_rt_shadow_record_count(
    const reflectsan_rt_shadow_state* state) {
  return state == nullptr ? 0U : state->record_count;
}

size_t reflectsan_rt_shadow_quarantine_count(
    const reflectsan_rt_shadow_state* state) {
  return state == nullptr ? 0U : state->quarantine_count;
}

size_t reflectsan_rt_shadow_quarantine_bytes(
    const reflectsan_rt_shadow_state* state) {
  return state == nullptr ? 0U : state->quarantine_used_bytes;
}

size_t reflectsan_rt_shadow_provenance_count(
    const reflectsan_rt_shadow_state* state) {
  return state == nullptr ? 0U : state->provenance_count;
}

const reflectsan_rt_allocation_record* reflectsan_rt_shadow_record_by_id(
    const reflectsan_rt_shadow_state* state, uint64_t id) {
  if (state == nullptr) {
    return nullptr;
  }
  for (std::size_t index = 0; index < state->record_count; ++index) {
    if (state->records[index].id == id) {
      return &state->records[index];
    }
  }
  return nullptr;
}

int reflectsan_rt_shadow_value(const reflectsan_rt_shadow_state* state,
                               uintptr_t address, uint8_t* out_value) {
  if (state == nullptr || out_value == nullptr) {
    return 0;
  }
  if (address < state->window_base ||
      (address - state->window_base) >= shadow_window_bytes) {
    return 0;
  }
  const std::size_t index = static_cast<std::size_t>(
      (address - state->window_base) / shadow_align_granule);
  *out_value = state->shadow[index];
  return 1;
}

int reflectsan_rt_shadow_append_provenance(
    reflectsan_rt_shadow_state* state, int kind, uint32_t site_id,
    int32_t parent, int32_t* out_node, reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (out_node != nullptr) {
    *out_node = -1;
  }
  if (state == nullptr || out_node == nullptr) {
    return 0;
  }
  if (kind < static_cast<int>(REFLECTSAN_RT_PROVENANCE_ALLOC) ||
      kind > static_cast<int>(REFLECTSAN_RT_PROVENANCE_COPY)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_SHADOW_INVALID_PROVENANCE_KIND),
        shadow_no_value, shadow_no_value, shadow_no_value,
        static_cast<std::size_t>(REFLECTSAN_RT_PROVENANCE_COPY) + 1U,
        "provenance kind is out of range");
    return 0;
  }
  if (state->provenance_count >= shadow_provenance_capacity) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_RUNTIME_PROVENANCE_OVERFLOW),
        state->provenance_count, shadow_no_value, shadow_no_value,
        shadow_provenance_capacity,
        "provenance table capacity is exhausted");
    return 0;
  }
  std::uint32_t depth = 0U;
  if (parent != -1) {
    if (parent < 0 ||
        static_cast<std::size_t>(parent) >= state->provenance_count) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH),
          state->provenance_count, shadow_no_value, shadow_no_value,
          state->provenance_count,
          "provenance parent is outside the table");
      return 0;
    }
    depth =
        state->provenance[static_cast<std::size_t>(parent)].depth + 1U;
    if (depth >= shadow_max_provenance_depth) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH),
          state->provenance_count, static_cast<std::size_t>(parent),
          shadow_no_value, shadow_max_provenance_depth,
          "provenance chain exceeds the depth limit");
      return 0;
    }
  }
  const int32_t result = static_cast<int32_t>(state->provenance_count);
  state->provenance[state->provenance_count] =
      reflectsan_rt_provenance_node{static_cast<uint8_t>(kind), site_id,
                                    parent, depth};
  ++state->provenance_count;
  *out_node = result;
  return 1;
}

const reflectsan_rt_allocation_record* reflectsan_rt_shadow_allocate(
    reflectsan_rt_shadow_state* state, uintptr_t base, size_t size,
    int region, uint32_t allocator_tag,
    uint32_t alloc_site_id, int32_t provenance, uint32_t scope_id,
    uint32_t frame_id, uint32_t arena_id, uint64_t arena_epoch,
    reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (state == nullptr) {
    return nullptr;
  }
  if (region < static_cast<int>(REFLECTSAN_RT_REGION_HEAP) ||
      region > static_cast<int>(REFLECTSAN_RT_REGION_RETURN_SLOT)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_INVALID_REGION),
        shadow_no_value, shadow_no_value, shadow_no_value,
        static_cast<std::size_t>(REFLECTSAN_RT_REGION_RETURN_SLOT) + 1U,
        "allocation region is out of range");
    return nullptr;
  }
  if (base == 0U) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS),
        shadow_no_value, 0U, size, shadow_no_value,
        "allocation base must not be null");
    return nullptr;
  }
  if ((base % shadow_align_granule) != 0U ||
      base > std::numeric_limits<std::uintptr_t>::max() - size) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_SHADOW_MISALIGNED_ACCESS),
        shadow_no_value, base, size, shadow_no_value,
        "allocation base is not aligned or the range overflows");
    return nullptr;
  }
  if (base < state->window_base ||
      (base - state->window_base) > shadow_window_bytes ||
      size > shadow_window_bytes -
                 static_cast<std::size_t>(base - state->window_base)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_RUNTIME_SHADOW_WINDOW_OVERFLOW),
        shadow_no_value, base, size, shadow_window_bytes,
        "allocation is outside the shadow window");
    return nullptr;
  }
  if (provenance != -1 &&
      (provenance < 0 ||
       static_cast<std::size_t>(provenance) >= state->provenance_count)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH),
        shadow_no_value, base, size, state->provenance_count,
        "allocation provenance is outside the table");
    return nullptr;
  }
  reflectsan_rt_allocation_record probe{};
  probe.base = base;
  probe.size = size;
  probe.region = static_cast<uint8_t>(region);
  probe.state = static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_LIVE);
  probe.generation = 1U;
  probe.allocator_tag = allocator_tag;
  probe.alloc_site_id = alloc_site_id;
  probe.scope_id = scope_id;
  probe.frame_id = frame_id;
  probe.arena_id = arena_id;
  probe.arena_epoch = arena_epoch;
  probe.provenance = provenance;
  std::size_t reusable_slot = shadow_allocation_capacity;
  std::size_t first_reusable_slot = shadow_allocation_capacity;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    const reflectsan_rt_allocation_record& existing = state->records[index];
    if (!shadow_reusable_state(existing.state)) {
      continue;
    }
    if (first_reusable_slot == shadow_allocation_capacity) {
      first_reusable_slot = index;
    }
    if (reusable_slot == shadow_allocation_capacity &&
        shadow_ranges_overlap(probe, existing)) {
      reusable_slot = index;
    }
  }
  if (reusable_slot == shadow_allocation_capacity &&
      state->record_count >= shadow_allocation_capacity) {
    if (first_reusable_slot == shadow_allocation_capacity) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_RUNTIME_ALLOCATION_TABLE_OVERFLOW),
          state->record_count, base, size, shadow_allocation_capacity,
          "allocation table capacity is exhausted");
      return nullptr;
    }
    reusable_slot = first_reusable_slot;
  }
  for (std::size_t index = 0; index < state->record_count; ++index) {
    if (index == reusable_slot) {
      continue;
    }
    const reflectsan_rt_allocation_record& existing = state->records[index];
    if (!shadow_reusable_state(existing.state) &&
        shadow_ranges_overlap(probe, existing)) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_OVERLAPPING_ALLOCATION),
          index, base, size, existing.size,
          "allocation overlaps an occupied record");
      return nullptr;
    }
  }
  std::size_t slot = state->record_count;
  std::uint64_t generation = 1U;
  if (reusable_slot != shadow_allocation_capacity) {
    slot = reusable_slot;
    generation = state->records[slot].generation + 1U;
  } else {
    ++state->record_count;
  }
  const std::uint64_t id = state->next_id;
  ++state->next_id;
  reflectsan_rt_allocation_record record = probe;
  record.id = id;
  record.generation = generation;
  state->records[slot] = record;
  shadow_mark_live(state, state->records[slot]);
  return &state->records[slot];
}

const reflectsan_rt_allocation_record* reflectsan_rt_shadow_free(
    reflectsan_rt_shadow_state* state, uintptr_t base, uint32_t allocator_tag,
    uint32_t free_site_id, reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (state == nullptr) {
    return nullptr;
  }
  if (base == 0U) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS),
        shadow_no_value, 0U, shadow_no_value, shadow_no_value,
        "free base must not be null");
    return nullptr;
  }
  reflectsan_rt_allocation_record* found = nullptr;
  std::size_t found_index = 0;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    if (state->records[index].base == base) {
      found = &state->records[index];
      found_index = index;
      break;
    }
  }
  if (found == nullptr ||
      found->state ==
          static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_INVALID_FREE),
        shadow_no_value, base, shadow_no_value, shadow_no_value,
        "free base does not name an active allocation");
    return nullptr;
  }
  if (found->region !=
          static_cast<uint8_t>(REFLECTSAN_RT_REGION_HEAP) &&
      found->region !=
          static_cast<uint8_t>(REFLECTSAN_RT_REGION_ARENA)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_INVALID_FREE),
        found_index, base, shadow_no_value, shadow_no_value,
        "only heap and arena allocations can be freed");
    return nullptr;
  }
  if (found->allocator_tag != allocator_tag) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_MISMATCHED_FREE),
        found_index, base, shadow_no_value, found->allocator_tag,
        "free allocator tag does not match the allocation");
    return nullptr;
  }
  if (found->state !=
      static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_LIVE)) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_DOUBLE_FREE),
        found_index, base, found->size,
        static_cast<std::size_t>(found->state),
        "allocation is not live when freed");
    return nullptr;
  }
  found->free_site_id = free_site_id;
  shadow_poison(state, *found, shadow_redzone);
  if (state->quarantine_capacity_bytes == 0U) {
    found->state = static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_FREED);
    return found;
  }
  if (found->size > state->quarantine_capacity_bytes) {
    found->state =
        static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED);
    ++found->generation;
    return found;
  }
  while (state->quarantine_count == shadow_quarantine_capacity ||
         state->quarantine_used_bytes >
             state->quarantine_capacity_bytes - found->size) {
    if (state->quarantine_count == 0U) {
      break;
    }
    shadow_evict_oldest(state);
  }
  state->quarantine[state->quarantine_tail] =
      reflectsan_rt_quarantine_entry{found->id, found->base, found->size,
                                     found->generation, free_site_id};
  state->quarantine_tail =
      (state->quarantine_tail + 1U) % shadow_quarantine_capacity;
  ++state->quarantine_count;
  state->quarantine_used_bytes += found->size;
  found->state = static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_QUARANTINED);
  shadow_poison(state, *found, shadow_quarantined);
  return found;
}

int reflectsan_rt_shadow_leave_scope(reflectsan_rt_shadow_state* state,
                                     uint32_t scope_id, size_t* out_changed,
                                     reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (out_changed != nullptr) {
    *out_changed = 0U;
  }
  if (state == nullptr) {
    return 0;
  }
  std::size_t changed = 0U;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    reflectsan_rt_allocation_record& record = state->records[index];
    if (record.state ==
            static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_LIVE) &&
        record.region ==
            static_cast<uint8_t>(REFLECTSAN_RT_REGION_STACK) &&
        record.scope_id == scope_id) {
      record.state =
          static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_SCOPE_LEFT);
      shadow_poison(state, record, shadow_scope_left);
      ++changed;
    }
  }
  if (out_changed != nullptr) {
    *out_changed = changed;
  }
  return 1;
}

int reflectsan_rt_shadow_return_frame(reflectsan_rt_shadow_state* state,
                                      uint32_t frame_id,
                                      size_t* out_changed,
                                      reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (out_changed != nullptr) {
    *out_changed = 0U;
  }
  if (state == nullptr) {
    return 0;
  }
  std::size_t changed = 0U;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    reflectsan_rt_allocation_record& record = state->records[index];
    if (record.state ==
            static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_LIVE) &&
        record.frame_id == frame_id &&
        (record.region ==
             static_cast<uint8_t>(REFLECTSAN_RT_REGION_STACK) ||
         record.region ==
             static_cast<uint8_t>(REFLECTSAN_RT_REGION_RETURN_SLOT))) {
      record.state =
          static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_FRAME_RETURNED);
      shadow_poison(state, record, shadow_frame_returned);
      ++changed;
    }
  }
  if (out_changed != nullptr) {
    *out_changed = changed;
  }
  return 1;
}

const reflectsan_rt_allocation_record* reflectsan_rt_shadow_check_access(
    const reflectsan_rt_shadow_state* state,
    const reflectsan_rt_access_query* query,
    reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (state == nullptr || query == nullptr) {
    return nullptr;
  }
  if (query->address == 0U) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_NULL_ACCESS),
        shadow_no_value, 0U, query->size, shadow_no_value,
        "access address is null");
    return nullptr;
  }
  if (!shadow_is_power_of_two(query->alignment) ||
      (query->address &
       (static_cast<uintptr_t>(query->alignment) - 1U)) != 0U) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_SHADOW_MISALIGNED_ACCESS),
        shadow_no_value, query->address, query->size, query->alignment,
        "access address does not satisfy the requested alignment");
    return nullptr;
  }
  const reflectsan_rt_allocation_record* record = nullptr;
  std::size_t record_index = 0;
  for (std::size_t index = 0; index < state->record_count; ++index) {
    const reflectsan_rt_allocation_record& candidate = state->records[index];
    if (query->address >= candidate.base &&
        query->address < candidate.base + candidate.size) {
      record = &candidate;
      record_index = index;
      break;
    }
  }
  if (record == nullptr && query->size == 0U) {
    for (std::size_t index = 0; index < state->record_count; ++index) {
      const reflectsan_rt_allocation_record& candidate = state->records[index];
      if (query->address == candidate.base + candidate.size) {
        record = &candidate;
        record_index = index;
        break;
      }
    }
  }
  if (record == nullptr) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(
            REFLECTSAN_RT_CODE_SHADOW_UNMAPPED_ACCESS),
        shadow_no_value, query->address, query->size, shadow_no_value,
        "access address is not covered by a tracked record");
    return nullptr;
  }
  const std::size_t offset =
      static_cast<std::size_t>(query->address - record->base);
  if (query->size > record->size ||
      offset > record->size - query->size) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_OUT_OF_BOUNDS),
        shadow_no_value, query->address, query->size, record->size,
        "access range exceeds the allocation");
    return nullptr;
  }
  switch (record->state) {
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_LIVE):
      break;
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_FREED):
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_FREE),
          record_index, query->address, query->size, record->size,
          "access after free without quarantine");
      return nullptr;
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_QUARANTINED):
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_QUARANTINE_ACCESS),
          record_index, query->address, query->size, record->size,
          "access to a quarantined allocation");
      return nullptr;
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED):
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION),
          record_index, query->address, query->size,
          static_cast<std::size_t>(record->generation),
          "access to a recycled allocation");
      return nullptr;
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_SCOPE_LEFT):
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_SCOPE),
          record_index, query->address, query->size, record->size,
          "access after stack scope exit");
      return nullptr;
    case static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_FRAME_RETURNED):
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_USE_AFTER_RETURN),
          record_index, query->address, query->size, record->size,
          "access after stack frame return");
      return nullptr;
    default:
      break;
  }
  if (query->expected_generation != 0U &&
      query->expected_generation != record->generation) {
    set_shadow_diagnostic(
        error,
        static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION),
        record_index, query->address, query->size,
        static_cast<std::size_t>(record->generation),
        "access generation does not match the allocation");
    return nullptr;
  }
  if (query->provenance != -1 && record->provenance != -1) {
    if (query->provenance < 0 ||
        static_cast<std::size_t>(query->provenance) >=
            state->provenance_count ||
        !shadow_provenance_derived_from(state, query->provenance,
                                        record->provenance)) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH),
          record_index, query->address, query->size,
          static_cast<std::size_t>(record->provenance),
          "pointer provenance does not derive from the allocation");
      return nullptr;
    }
  }
  if (record->region == static_cast<uint8_t>(REFLECTSAN_RT_REGION_ARENA)) {
    if (query->arena_id != 0U && query->arena_id != record->arena_id) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_SHADOW_PROVENANCE_MISMATCH),
          record_index, query->address, query->size, record->arena_id,
          "access arena identity does not match the allocation");
      return nullptr;
    }
    if (query->arena_epoch != 0U &&
        query->arena_epoch != record->arena_epoch) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(REFLECTSAN_RT_CODE_ARENA_EPOCH_MISMATCH),
          record_index, query->address, query->size,
          static_cast<std::size_t>(record->arena_epoch),
          "access arena epoch does not match the allocation");
      return nullptr;
    }
  }
  return record;
}

int reflectsan_rt_shadow_check_generation(
    const reflectsan_rt_shadow_state* state, uintptr_t base,
    uint64_t expected_generation, reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (state == nullptr) {
    return 0;
  }
  for (std::size_t index = 0; index < state->record_count; ++index) {
    const reflectsan_rt_allocation_record& record = state->records[index];
    if (record.base == base) {
      if (record.state ==
              static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED) ||
          record.generation != expected_generation) {
        set_shadow_diagnostic(
            error,
            static_cast<uint16_t>(
                REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION),
            index, base, shadow_no_value,
            static_cast<std::size_t>(record.generation),
            "pointer generation is stale for this base");
        return 0;
      }
      return 1;
    }
  }
  set_shadow_diagnostic(
      error,
      static_cast<uint16_t>(REFLECTSAN_RT_CODE_SHADOW_STALE_GENERATION),
      shadow_no_value, base, shadow_no_value, shadow_no_value,
      "pointer base has no allocation record");
  return 0;
}


reflectsan_rt_category reflectsan_rt_category_of(uint16_t code) {
  return report_category_of(code);
}

const char* reflectsan_rt_category_name(int value) {
  return report_category_name(value);
}

const char* reflectsan_rt_code_name(uint16_t code) {
  return report_code_name(code);
}

int reflectsan_rt_report_init(reflectsan_rt_report_state* state,
                              size_t limit) {
  if (state == nullptr) {
    return 0;
  }
  std::memset(state, 0, sizeof(*state));
  state->limit = limit > report_entry_capacity ? report_entry_capacity
                                               : limit;
  return 1;
}

int reflectsan_rt_report_add(reflectsan_rt_report_state* state,
                             uint32_t site_id, uint32_t thread_id,
                             const reflectsan_rt_report_error* error,
                             const reflectsan_rt_report_location* location) {
  if (state == nullptr || error == nullptr) {
    return 0;
  }
  uint64_t sequence = 0;
  for (size_t index = 0; index < state->entry_count; ++index) {
    const reflectsan_rt_report_entry& existing = state->entries[index];
    if (report_entry_matches(existing, site_id, thread_id, error)) {
      ++state->dropped_count;
      return 0;
    }
    if (existing.thread_id == thread_id && existing.sequence >= sequence) {
      sequence = existing.sequence + 1U;
    }
  }
  if (state->entry_count >= state->limit ||
      state->entry_count >= report_entry_capacity) {
    ++state->dropped_count;
    return 0;
  }
  reflectsan_rt_report_entry& entry = state->entries[state->entry_count];
  std::memset(&entry, 0, sizeof(entry));
  entry.sequence = sequence;
  ++state->next_sequence;
  entry.site_id = site_id;
  entry.thread_id = thread_id;
  entry.code = error->code;
  entry.index = error->index;
  entry.offset = error->offset;
  entry.length = error->length;
  entry.limit = error->limit;
  copy_truncated(entry.path, sizeof(entry.path),
                 error->path == nullptr ? "" : error->path);
  copy_truncated(entry.detail, sizeof(entry.detail),
                 error->detail == nullptr ? "" : error->detail);
  if (location != nullptr) {
    entry.line = location->line;
    entry.column = location->column;
    copy_truncated(entry.file, sizeof(entry.file),
                   location->file == nullptr ? "" : location->file);
    copy_truncated(entry.function, sizeof(entry.function),
                   location->function == nullptr ? "" : location->function);
  }
  const size_t provenance_count =
      report_effective_provenance_count(error);
  entry.provenance_count = provenance_count;
  for (size_t index = 0; index < provenance_count; ++index) {
    const reflectsan_rt_provenance_entry& incoming =
        error->provenance[index];
    reflectsan_rt_report_provenance& stored = entry.provenance[index];
    stored.site_id = incoming.site_id;
    copy_truncated(stored.kind, sizeof(stored.kind),
                   incoming.kind == nullptr ? "" : incoming.kind);
    copy_truncated(stored.detail, sizeof(stored.detail),
                   incoming.detail == nullptr ? "" : incoming.detail);
  }
  ++state->entry_count;
  return 1;
}

size_t reflectsan_rt_report_entry_count(
    const reflectsan_rt_report_state* state) {
  return state == nullptr ? 0U : state->entry_count;
}

size_t reflectsan_rt_report_dropped_count(
    const reflectsan_rt_report_state* state) {
  return state == nullptr ? 0U : state->dropped_count;
}

size_t reflectsan_rt_report_limit(const reflectsan_rt_report_state* state) {
  return state == nullptr ? 0U : state->limit;
}

const reflectsan_rt_report_entry* reflectsan_rt_report_entry_at(
    const reflectsan_rt_report_state* state, size_t index) {
  if (state == nullptr || index >= state->entry_count) {
    return nullptr;
  }
  return &state->entries[index];
}


size_t reflectsan_rt_report_render_fixed(
    const reflectsan_rt_report_state* state, char* buffer, size_t capacity,
    const char* mode, size_t input_size, int* complete) {
  if (complete != nullptr) {
    *complete = 0;
  }
  if (state == nullptr || mode == nullptr) {
    return 0U;
  }
  report_fixed_sink sink{};
  sink.data = buffer;
  sink.capacity = buffer == nullptr ? 0U : capacity;
  report_append_json(sink, *state, std::string_view{mode}, input_size);
  if (complete != nullptr) {
    *complete = sink.overflow ? 0 : 1;
  }
  return sink.size;
}

int reflectsan_rt_report_write_json(
    const reflectsan_rt_report_state* state, const char* mode,
    size_t input_size, reflectsan_rt_report_write_function write,
    void* context) {
  if (state == nullptr || mode == nullptr || write == nullptr) {
    return 0;
  }
  report_stream_sink<4096> sink{};
  sink.write = write;
  sink.context = context;
  report_append_json(sink, *state, std::string_view{mode}, input_size);
  return sink.finish() ? 1 : 0;
}

int reflectsan_rt_witness_check_text_range(
    size_t arena_size, uint32_t offset, uint32_t length,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_text_range(arena_size, offset, length, diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_parser(
    const reflectsan_rt_parser_witness* witness,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_parser(witness, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_ondemand_token_pointer(
    size_t token_count, size_t token_offset,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_ondemand_token_pointer(token_count, token_offset,
                                                 diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_ondemand_token_index(
    size_t token_count, size_t token_index,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_ondemand_token_index(token_count, token_index,
                                               diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_ondemand_depth_walk(
    size_t token_count, size_t self_index, size_t depth,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_ondemand_depth_walk(token_count, self_index, depth,
                                              diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_simd_block(
    const reflectsan_rt_simd_block_witness* witness,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_simd_block(witness, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_stream_segment(
    size_t input_size, size_t begin, size_t end,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_stream_segment(input_size, begin, end, diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_stream_rebase(
    size_t source_size, size_t base, size_t length,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_stream_rebase(source_size, base, length, diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_patch_path_token(
    const char* token, size_t length, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_patch_path_token(token, length, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_patch_frame_next(
    size_t source_size, size_t next, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_patch_frame_next(source_size, next, diagnostic) ? 1
                                                                         : 0;
}

int reflectsan_rt_witness_check_patch_node(
    uint8_t kind_value, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_patch_node(kind_value, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_builder_mark(
    size_t mark, size_t current_size, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_builder_mark(mark, current_size, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_builder_mark_history(
    size_t mark, size_t current_size, size_t previous_end,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_builder_mark_history(mark, current_size,
                                               previous_end, diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_builder_node_index(
    size_t node_count, size_t index, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_builder_node_index(node_count, index, diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_builder_size(
    size_t current_size, size_t add_size,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_builder_size(current_size, add_size, diagnostic) ? 1
                                                                           : 0;
}

int reflectsan_rt_witness_check_builder_pool_class(
    size_t requested_bytes, size_t size_class, size_t min_bytes,
    size_t class_count, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_builder_pool_class(requested_bytes, size_class,
                                             min_bytes, class_count,
                                             diagnostic)
             ? 1
             : 0;
}

int reflectsan_rt_witness_check_escape_decode(
    const char* decoded, size_t length,
    reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_escape_decode(decoded, length, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_check_utf8(
    const char* text, size_t length, reflectsan_rt_diagnostic* diagnostic) {
  return witness_validate_utf8_text(text, length, diagnostic) ? 1 : 0;
}

int reflectsan_rt_witness_init(reflectsan_rt_witness_state* state,
                               size_t report_limit) {
  if (state == nullptr) {
    return 0;
  }
  std::memset(state, 0, sizeof(*state));
  return reflectsan_rt_report_init(&state->report, report_limit);
}

int reflectsan_rt_witness_text_range(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t arena_size, uint32_t offset, uint32_t length) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_text_range(arena_size, offset, length, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_parser(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const reflectsan_rt_parser_witness* witness) {
  if (state == nullptr || witness == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_parser(witness, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_ondemand_token_pointer(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t token_offset) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_ondemand_token_pointer(
      token_count, token_offset, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_ondemand_token_index(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t token_index) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_ondemand_token_index(
      token_count, token_index, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_ondemand_depth_walk(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t token_count, size_t self_index, size_t depth) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_ondemand_depth_walk(
      token_count, self_index, depth, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_simd_block(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const reflectsan_rt_simd_block_witness* witness) {
  if (state == nullptr || witness == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_simd_block(witness, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_stream_segment(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t input_size, size_t begin, size_t end) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_stream_segment(input_size, begin, end, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_stream_rebase(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t source_size, size_t base, size_t length) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_stream_rebase(source_size, base, length, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_patch_path_token(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* token, size_t length) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_patch_path_token(token, length, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_patch_frame_next(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t source_size, size_t next) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_patch_frame_next(source_size, next, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_patch_node(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    uint8_t kind_value) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_patch_node(kind_value, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_builder_mark(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t mark, size_t current_size) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_builder_mark(mark, current_size, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_builder_mark_history(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t mark, size_t current_size, size_t previous_end) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_builder_mark_history(
      mark, current_size, previous_end, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_builder_node_index(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t node_count, size_t index) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_builder_node_index(node_count, index, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_builder_size(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t current_size, size_t add_size) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_builder_size(current_size, add_size, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_builder_pool_class(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    size_t requested_bytes, size_t size_class, size_t min_bytes,
    size_t class_count) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_builder_pool_class(
      requested_bytes, size_class, min_bytes, class_count, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_escape_decode(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* decoded, size_t length) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid =
      witness_validate_escape_decode(decoded, length, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

int reflectsan_rt_witness_utf8(
    reflectsan_rt_witness_state* state, uint32_t site_id,
    const char* text, size_t length) {
  if (state == nullptr) {
    return 0;
  }
  reflectsan_rt_diagnostic diagnostic;
  const bool valid = witness_validate_utf8_text(text, length, &diagnostic);
  return witness_hook_apply(state, site_id, valid, diagnostic);
}

size_t reflectsan_rt_replay_canonical_options(
    const reflectsan_rt_options* options, char* buffer, size_t capacity,
    int* complete) {
  if (complete != nullptr) {
    *complete = 0;
  }
  if (options == nullptr || !valid_mode(options->mode)) {
    return 0U;
  }
  report_fixed_sink sink{};
  sink.data = buffer;
  sink.capacity = buffer == nullptr ? 0U : capacity;
  replay_append_canonical_options(sink, *options);
  if (complete != nullptr) {
    *complete = sink.overflow ? 0 : 1;
  }
  return sink.size;
}

size_t reflectsan_rt_replay_command(const reflectsan_rt_options* options,
                                    char* buffer, size_t capacity,
                                    int* complete) {
  if (complete != nullptr) {
    *complete = 0;
  }
  if (options == nullptr || !valid_mode(options->mode)) {
    return 0U;
  }
  report_fixed_sink sink{};
  sink.data = buffer;
  sink.capacity = buffer == nullptr ? 0U : capacity;
  replay_append_command_text(sink, *options);
  if (complete != nullptr) {
    *complete = sink.overflow ? 0 : 1;
  }
  return sink.size;
}

int reflectsan_rt_replay_sha256(const reflectsan_rt_options* options,
                               const void* input, size_t input_size,
                               char* out_sha256, size_t out_capacity) {
  if (options == nullptr || out_sha256 == nullptr ||
      out_capacity < REFLECTSAN_RT_REPLAY_SHA256_CAPACITY ||
      !valid_mode(options->mode) ||
      (input == nullptr && input_size != 0U)) {
    return 0;
  }
  replay_compute_sha256(*options, input, input_size, out_sha256);
  return 1;
}

size_t reflectsan_rt_replay_render_meta_fixed(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, size_t input_size,
    const char* sha256, char* buffer, size_t capacity, int* complete) {
  if (complete != nullptr) {
    *complete = 0;
  }
  if (options == nullptr || report == nullptr || sha256 == nullptr ||
      !valid_mode(options->mode)) {
    return 0U;
  }
  report_fixed_sink sink{};
  sink.data = buffer;
  sink.capacity = buffer == nullptr ? 0U : capacity;
  replay_append_meta_json(sink, *options, *report, input_size,
                          std::string_view{sha256});
  if (complete != nullptr) {
    *complete = sink.overflow ? 0 : 1;
  }
  return sink.size;
}

int reflectsan_rt_replay_write_meta_json(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, size_t input_size,
    const char* sha256, reflectsan_rt_report_write_function write,
    void* context) {
  if (options == nullptr || report == nullptr || sha256 == nullptr ||
      write == nullptr || !valid_mode(options->mode)) {
    return 0;
  }
  report_stream_sink<4096> sink{};
  sink.write = write;
  sink.context = context;
  replay_append_meta_json(sink, *options, *report, input_size,
                          std::string_view{sha256});
  return sink.finish() ? 1 : 0;
}

int reflectsan_rt_replay_write_artifact(
    const reflectsan_rt_options* options,
    const reflectsan_rt_report_state* report, const void* input,
    size_t input_size, size_t declared_input_size,
    reflectsan_rt_replay_artifact* artifact,
    reflectsan_rt_replay_error* error) {
  clear_replay_error(error);
  if (artifact != nullptr) {
    std::memset(artifact, 0, sizeof(*artifact));
  }
  if (options == nullptr || report == nullptr || artifact == nullptr ||
      (input == nullptr && input_size != 0U)) {
    set_replay_error(error, REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT,
                     "invalid argument");
    return 0;
  }
  std::filesystem::path staging_path;
  const auto cleanup_staging = [&staging_path]() noexcept {
    if (staging_path.empty()) {
      return;
    }
    try {
      std::error_code cleanup_error;
      std::filesystem::remove_all(staging_path, cleanup_error);
    } catch (...) {
    }
  };
  try {
    if (!valid_mode(options->mode)) {
      set_replay_error(error, REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT,
                       "invalid mode");
      return 0;
    }
    if (std::memchr(options->artifact_dir, '\0',
                    sizeof(options->artifact_dir)) == nullptr) {
      set_replay_error(error, REFLECTSAN_RT_REPLAY_INVALID_ARGUMENT,
                       "artifact_dir is not NUL-terminated");
      return 0;
    }
    if (options->artifact_dir[0] == '\0') {
      set_replay_error(error, REFLECTSAN_RT_REPLAY_ARTIFACT_DIR_REQUIRED,
                       "artifact_dir is required");
      return 0;
    }
    char sha256[REFLECTSAN_RT_REPLAY_SHA256_CAPACITY];
    replay_compute_sha256(*options, input, input_size, sha256);
    const std::filesystem::path root{options->artifact_dir};
    const std::filesystem::path directory = root / sha256;
    const std::string hash{sha256};
    staging_path = root / ("." + hash + ".tmp");
    const std::filesystem::path& staging = staging_path;
    const std::filesystem::path backup = root / ("." + hash + ".bak");
    const auto fail_filesystem = [&](std::string_view detail) -> int {
      cleanup_staging();
      set_replay_error(error, REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR, detail);
      return 0;
    };
    cleanup_staging();
    std::error_code filesystem_error;
    std::filesystem::create_directories(staging, filesystem_error);
    if (filesystem_error) {
      return fail_filesystem("failed to create artifact directory");
    }
    const std::size_t declared_size =
        declared_input_size == REFLECTSAN_RT_NO_VALUE ? input_size
                                                      : declared_input_size;
    const std::filesystem::path input_path = staging / "input.bin";
    {
      std::ofstream stream{input_path, std::ios::binary | std::ios::trunc};
      if (!stream) {
        return fail_filesystem("failed to write input.bin");
      }
      if (input_size != 0U) {
        stream.write(static_cast<const char*>(input),
                     static_cast<std::streamsize>(input_size));
      }
      stream.close();
      if (!stream) {
        return fail_filesystem("failed to write input.bin");
      }
    }
    const std::filesystem::path report_path = staging / "report.json";
    {
      std::ofstream stream{report_path, std::ios::binary | std::ios::trunc};
      if (!stream) {
        return fail_filesystem("failed to write report.json");
      }
      report_stream_sink<4096> sink{};
      sink.write = replay_write_file_chunk;
      sink.context = &stream;
      report_append_json(sink, *report,
                         std::string_view{replay_mode_name(options->mode)},
                         declared_size);
      if (!sink.finish()) {
        return fail_filesystem("failed to write report.json");
      }
      stream.close();
      if (!stream) {
        return fail_filesystem("failed to write report.json");
      }
    }
    const std::filesystem::path meta_path = staging / "meta.json";
    {
      std::ofstream stream{meta_path, std::ios::binary | std::ios::trunc};
      if (!stream) {
        return fail_filesystem("failed to write meta.json");
      }
      report_stream_sink<4096> sink{};
      sink.write = replay_write_file_chunk;
      sink.context = &stream;
      replay_append_meta_json(sink, *options, *report, input_size,
                              std::string_view{sha256});
      if (!sink.finish()) {
        return fail_filesystem("failed to write meta.json");
      }
      stream.close();
      if (!stream) {
        return fail_filesystem("failed to write meta.json");
      }
    }
    const std::filesystem::path command_path = staging / "command.txt";
    {
      std::ofstream stream{command_path, std::ios::binary | std::ios::trunc};
      if (!stream) {
        return fail_filesystem("failed to write command.txt");
      }
      report_stream_sink<4096> sink{};
      sink.write = replay_write_file_chunk;
      sink.context = &stream;
      replay_append_command_text(sink, *options);
      sink.push_back('\n');
      if (!sink.finish()) {
        return fail_filesystem("failed to write command.txt");
      }
      stream.close();
      if (!stream) {
        return fail_filesystem("failed to write command.txt");
      }
    }
    constexpr const char* artifact_files[4] = {
        "input.bin", "report.json", "meta.json", "command.txt"};
    std::error_code status_error;
    const std::filesystem::file_status final_status =
        std::filesystem::symlink_status(directory, status_error);
    const bool final_missing =
        status_error == std::errc::no_such_file_or_directory ||
        (!status_error &&
         final_status.type() == std::filesystem::file_type::not_found);
    if (status_error && !final_missing) {
      return fail_filesystem("failed to create artifact directory");
    }
    if (!final_missing &&
        final_status.type() != std::filesystem::file_type::directory) {
      return fail_filesystem("failed to create artifact directory");
    }
    if (!final_missing) {
      for (const char* name : artifact_files) {
        std::error_code entry_error;
        const std::filesystem::file_status entry_status =
            std::filesystem::symlink_status(directory / name, entry_error);
        if (entry_error == std::errc::no_such_file_or_directory) {
          continue;
        }
        if (entry_error ||
            (entry_status.type() != std::filesystem::file_type::not_found &&
             entry_status.type() != std::filesystem::file_type::regular)) {
          return fail_filesystem(std::string{"failed to write "} + name);
        }
      }
      std::error_code backup_error;
      std::filesystem::remove_all(backup, backup_error);
      if (backup_error) {
        return fail_filesystem("failed to publish artifact directory");
      }
      std::filesystem::rename(directory, backup, filesystem_error);
      if (filesystem_error) {
        return fail_filesystem("failed to publish artifact directory");
      }
      std::filesystem::rename(staging, directory, filesystem_error);
      if (filesystem_error) {
        std::error_code restore_error;
        std::filesystem::rename(backup, directory, restore_error);
        return fail_filesystem("failed to publish artifact directory");
      }
      std::error_code remove_error;
      std::filesystem::remove_all(backup, remove_error);
    } else {
      std::filesystem::rename(staging, directory, filesystem_error);
      if (filesystem_error) {
        return fail_filesystem("failed to publish artifact directory");
      }
    }
    copy_truncated(artifact->sha256, sizeof(artifact->sha256),
                   std::string_view{sha256});
    const std::string directory_text = directory.string();
    copy_truncated(artifact->directory, sizeof(artifact->directory),
                   directory_text);
    clear_replay_error(error);
    return 1;
  } catch (const std::bad_alloc&) {
    cleanup_staging();
    set_replay_error(error, REFLECTSAN_RT_REPLAY_ALLOCATION_FAILURE,
                     "failed to allocate replay artifact memory");
    return 0;
  } catch (...) {
    cleanup_staging();
    set_replay_error(error, REFLECTSAN_RT_REPLAY_FILESYSTEM_ERROR,
                     "replay artifact write failed");
    return 0;
  }
}
}  // extern "C"
