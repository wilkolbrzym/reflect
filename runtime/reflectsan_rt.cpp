#include "reflectsan_rt.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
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
    return left.base == right.base;
  }
  return left.base < right.base + right.size &&
         right.base < left.base + left.size;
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

const char* report_category_name(reflectsan_rt_category value) noexcept {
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
    if (size < capacity) {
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
    if (size < capacity) {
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

template <typename Sink>
void report_append_escaped(Sink& out, std::string_view text) noexcept {
  constexpr char hex[] = "0123456789abcdef";
  out.push_back('"');
  for (const char character : text) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte == '"') {
      out.append("\\\"");
    } else if (byte == '\\') {
      out.append("\\\\");
    } else if (byte == '\n') {
      out.append("\\n");
    } else if (byte == '\r') {
      out.append("\\r");
    } else if (byte == '\t') {
      out.append("\\t");
    } else if (byte < 0x20U || byte >= 0x7FU) {
      out.append("\\u00");
      out.push_back(hex[(byte >> 4U) & 0x0FU]);
      out.push_back(hex[byte & 0x0FU]);
    } else {
      out.push_back(character);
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

const char* reflectsan_rt_mode_name(reflectsan_rt_mode value) {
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

int reflectsan_rt_mode_compatible(reflectsan_rt_mode compiled,
                                  reflectsan_rt_mode selected) {
  if (!valid_mode(static_cast<int>(compiled)) ||
      !valid_mode(static_cast<int>(selected))) {
    return 0;
  }
  return mode_compatible(static_cast<int>(compiled),
                         static_cast<int>(selected));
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

int reflectsan_rt_options_defaults(reflectsan_rt_mode mode,
                                   reflectsan_rt_options* out) {
  if (out == nullptr || !valid_mode(static_cast<int>(mode))) {
    return 0;
  }
  std::memset(out, 0, sizeof(*out));
  out->mode = static_cast<int>(mode);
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

const char* reflectsan_rt_region_name(reflectsan_rt_region_kind value) {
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

const char* reflectsan_rt_allocation_state_name(
    reflectsan_rt_allocation_state value) {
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

const char* reflectsan_rt_provenance_kind_name(
    reflectsan_rt_provenance_kind value) {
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
    reflectsan_rt_shadow_state* state, reflectsan_rt_provenance_kind kind,
    uint32_t site_id, int32_t parent, int32_t* out_node,
    reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (out_node != nullptr) {
    *out_node = -1;
  }
  if (state == nullptr || out_node == nullptr) {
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
    reflectsan_rt_region_kind region, uint32_t allocator_tag,
    uint32_t alloc_site_id, int32_t provenance, uint32_t scope_id,
    uint32_t frame_id, uint32_t arena_id, uint64_t arena_epoch,
    reflectsan_rt_diagnostic* error) {
  clear_shadow_diagnostic(error);
  if (state == nullptr) {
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
  if (state->record_count >= shadow_allocation_capacity) {
    for (std::size_t index = 0; index < state->record_count; ++index) {
      if (state->records[index].state ==
          static_cast<uint8_t>(REFLECTSAN_RT_ALLOCATION_RECYCLED)) {
        reusable_slot = index;
        break;
      }
    }
    if (reusable_slot == shadow_allocation_capacity) {
      set_shadow_diagnostic(
          error,
          static_cast<uint16_t>(
              REFLECTSAN_RT_CODE_RUNTIME_ALLOCATION_TABLE_OVERFLOW),
          state->record_count, base, size, shadow_allocation_capacity,
          "allocation table capacity is exhausted");
      return nullptr;
    }
  }
  for (std::size_t index = 0; index < state->record_count; ++index) {
    if (index == reusable_slot) {
      continue;
    }
    const reflectsan_rt_allocation_record& existing = state->records[index];
    if (shadow_ranges_overlap(probe, existing)) {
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

const char* reflectsan_rt_category_name(reflectsan_rt_category value) {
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
  for (size_t index = 0; index < state->entry_count; ++index) {
    if (report_entry_matches(state->entries[index], site_id, thread_id,
                             error)) {
      ++state->dropped_count;
      return 0;
    }
  }
  if (state->entry_count >= state->limit ||
      state->entry_count >= report_entry_capacity) {
    ++state->dropped_count;
    return 0;
  }
  reflectsan_rt_report_entry& entry = state->entries[state->entry_count];
  std::memset(&entry, 0, sizeof(entry));
  entry.sequence = state->next_sequence;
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
}  // extern "C"
