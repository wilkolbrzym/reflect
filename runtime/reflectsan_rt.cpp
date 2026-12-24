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

}  // extern "C"
