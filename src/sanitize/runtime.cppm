module;

#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

export module reflect.sanitize.runtime;

import reflect.sanitize.core;

export namespace reflect::sanitize::runtime {

enum class mode : std::uint8_t {
  fast,
  full,
  fuzz,
  ci,
};

inline constexpr std::string_view mode_name(mode value) noexcept {
  switch (value) {
    case mode::fast:
      return "fast";
    case mode::full:
      return "full";
    case mode::fuzz:
      return "fuzz";
    case mode::ci:
      return "ci";
  }
  return "unknown";
}

inline constexpr std::optional<mode> parse_mode(
    std::string_view text) noexcept {
  if (text == "fast") {
    return mode::fast;
  }
  if (text == "full") {
    return mode::full;
  }
  if (text == "fuzz") {
    return mode::fuzz;
  }
  if (text == "ci") {
    return mode::ci;
  }
  return std::nullopt;
}

enum class config_error_code : std::uint8_t {
  unknown_key = 1,
  duplicate_conflicting_key,
  invalid_value,
  missing_value,
  seed_not_supported,
  artifact_dir_required,
  mode_mismatch,
};

inline constexpr std::string_view config_error_name(
    config_error_code value) noexcept {
  switch (value) {
    case config_error_code::unknown_key:
      return "unknown_key";
    case config_error_code::duplicate_conflicting_key:
      return "duplicate_conflicting_key";
    case config_error_code::invalid_value:
      return "invalid_value";
    case config_error_code::missing_value:
      return "missing_value";
    case config_error_code::seed_not_supported:
      return "seed_not_supported";
    case config_error_code::artifact_dir_required:
      return "artifact_dir_required";
    case config_error_code::mode_mismatch:
      return "mode_mismatch";
  }
  return "unknown";
}

struct config_error {
  config_error_code code_id = config_error_code::invalid_value;
  std::string key{};
  std::string_view detail{};
};

inline constexpr core::code reflect_code(config_error_code value) noexcept {
  switch (value) {
    case config_error_code::unknown_key:
      return core::code::config_unknown_option;
    case config_error_code::duplicate_conflicting_key:
      return core::code::config_duplicate_conflicting_option;
    case config_error_code::invalid_value:
      return core::code::config_invalid_value;
    case config_error_code::missing_value:
      return core::code::config_missing_value;
    case config_error_code::seed_not_supported:
      return core::code::config_seed_rejected;
    case config_error_code::artifact_dir_required:
      return core::code::config_artifact_dir_required;
    case config_error_code::mode_mismatch:
      return core::code::config_mode_mismatch;
  }
  return core::code::config_invalid_value;
}

inline core::diagnostic config_diagnostic(const config_error& error) {
  core::diagnostic result{reflect_code(error.code_id)};
  result.detail = error.detail;
  return result;
}

#if defined(REFLECTSAN_DEFAULT_MODE)
inline constexpr std::string_view compiled_default_mode =
    REFLECTSAN_DEFAULT_MODE;
#else
inline constexpr std::string_view compiled_default_mode = "full";
#endif

#if defined(REFLECTSAN_QUARANTINE_BYTES)
inline constexpr std::size_t compiled_default_quarantine_bytes =
    static_cast<std::size_t>(REFLECTSAN_QUARANTINE_BYTES);
#else
inline constexpr std::size_t compiled_default_quarantine_bytes = 1048576;
#endif

#if defined(REFLECTSAN_REPORT_LIMIT)
inline constexpr std::size_t compiled_default_report_limit =
    static_cast<std::size_t>(REFLECTSAN_REPORT_LIMIT);
#else
inline constexpr std::size_t compiled_default_report_limit = 256;
#endif

struct runtime_options {
  mode selected_mode = mode::full;
  std::size_t quarantine_bytes = compiled_default_quarantine_bytes;
  std::size_t report_limit = compiled_default_report_limit;
  bool continue_mode = false;
  bool exit_on_error = true;
  bool symbolize = false;
  bool flush_each_report = false;
  bool unsigned_overflow = false;
  std::string artifact_dir{};
};

inline mode build_default_mode() noexcept {
  const std::optional<mode> parsed = parse_mode(compiled_default_mode);
  return parsed.value_or(mode::full);
}

inline runtime_options default_options(mode selected) noexcept {
  runtime_options options;
  options.selected_mode = selected;
  options.quarantine_bytes =
      selected == mode::fast ? 0U : compiled_default_quarantine_bytes;
  options.report_limit = compiled_default_report_limit;
  return options;
}

inline runtime_options build_default_options() noexcept {
  return default_options(build_default_mode());
}

struct option_layer {
  std::optional<mode> selected_mode;
  std::optional<std::size_t> quarantine_bytes;
  std::optional<std::size_t> report_limit;
  std::optional<bool> continue_mode;
  std::optional<bool> exit_on_error;
  std::optional<bool> symbolize;
  std::optional<bool> flush_each_report;
  std::optional<bool> unsigned_overflow;
  std::optional<std::string> artifact_dir;
};

namespace detail {

inline constexpr bool is_separator(char character) noexcept {
  return character == ',' || character == ' ' || character == '\t' ||
         character == '\n' || character == '\r';
}

inline std::expected<bool, config_error> parse_bool(std::string_view key,
                                                    std::string_view value) {
  if (value == "true" || value == "1") {
    return true;
  }
  if (value == "false" || value == "0") {
    return false;
  }
  return std::unexpected<config_error>{config_error{
      config_error_code::invalid_value, std::string{key},
      "boolean options accept true, false, 1, or 0"}};
}

inline std::expected<std::size_t, config_error> parse_size(
    std::string_view key, std::string_view value) {
  if (value.empty()) {
    return std::unexpected<config_error>{config_error{
        config_error_code::missing_value, std::string{key},
        "size option requires a decimal value"}};
  }
  const std::size_t maximum = std::numeric_limits<std::size_t>::max();
  std::size_t result = 0;
  for (const char character : value) {
    if (character < '0' || character > '9') {
      return std::unexpected<config_error>{config_error{
          config_error_code::invalid_value, std::string{key},
          "size option accepts decimal digits only"}};
    }
    const std::size_t digit = static_cast<std::size_t>(character - '0');
    if (result > (maximum - digit) / 10U) {
      return std::unexpected<config_error>{config_error{
          config_error_code::invalid_value, std::string{key},
          "size option overflows size_t"}};
    }
    result = result * 10U + digit;
  }
  return result;
}

template <typename T>
inline std::optional<config_error> assign_option(std::optional<T>& field,
                                                 const T& value,
                                                 std::string_view key) {
  if (field.has_value()) {
    if (*field == value) {
      return std::nullopt;
    }
    return config_error{config_error_code::duplicate_conflicting_key,
                        std::string{key},
                        "option is specified with conflicting values"};
  }
  field = value;
  return std::nullopt;
}

inline std::optional<config_error> validate_artifact_dir(
    std::string_view value) {
  if (value.empty()) {
    return config_error{config_error_code::missing_value, "artifact_dir",
                        "artifact_dir requires a non-empty path"};
  }
  for (const char character : value) {
    const unsigned char byte = static_cast<unsigned char>(character);
    if (byte < 0x20U || byte == 0x7FU) {
      return config_error{config_error_code::invalid_value, "artifact_dir",
                          "artifact_dir contains a control byte"};
    }
  }
  return std::nullopt;
}

}  // namespace detail

// Strict key=value parser. Tokens are separated by commas or ASCII
// whitespace. Unknown keys, empty values, invalid values, and conflicting
// duplicates return a stable configuration error.
inline std::expected<option_layer, config_error> parse_option_layer(
    std::string_view text) {
  option_layer layer;
  std::size_t position = 0;
  while (position < text.size()) {
    while (position < text.size() &&
           detail::is_separator(text[position])) {
      ++position;
    }
    if (position >= text.size()) {
      break;
    }
    const std::size_t start = position;
    while (position < text.size() &&
           !detail::is_separator(text[position])) {
      ++position;
    }
    const std::string_view token = text.substr(start, position - start);
    const std::size_t equals = token.find('=');
    if (equals == std::string_view::npos || equals == 0U) {
      return std::unexpected<config_error>{config_error{
          config_error_code::missing_value, std::string{token},
          "option must use key=value syntax"}};
    }
    const std::string_view key = token.substr(0, equals);
    const std::string_view value = token.substr(equals + 1U);
    if (value.empty()) {
      return std::unexpected<config_error>{config_error{
          config_error_code::missing_value, std::string{key},
          "option value is empty"}};
    }
    if (key == "seed") {
      return std::unexpected<config_error>{config_error{
          config_error_code::seed_not_supported, std::string{key},
          "seed is not supported; option order is fixed"}};
    }
    std::optional<config_error> problem;
    if (key == "mode") {
      const std::optional<mode> parsed = parse_mode(value);
      if (!parsed) {
        return std::unexpected<config_error>{config_error{
            config_error_code::invalid_value, std::string{key},
            "mode must be fast, full, fuzz, or ci"}};
      }
      problem = detail::assign_option(layer.selected_mode, *parsed, key);
    } else if (key == "quarantine_bytes") {
      const auto parsed = detail::parse_size(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem =
          detail::assign_option(layer.quarantine_bytes, *parsed, key);
    } else if (key == "report_limit") {
      const auto parsed = detail::parse_size(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      if (*parsed == 0U) {
        return std::unexpected<config_error>{config_error{
            config_error_code::invalid_value, std::string{key},
            "report_limit must be at least 1"}};
      }
      problem = detail::assign_option(layer.report_limit, *parsed, key);
    } else if (key == "continue_mode") {
      const auto parsed = detail::parse_bool(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem = detail::assign_option(layer.continue_mode, *parsed, key);
    } else if (key == "exit_on_error") {
      const auto parsed = detail::parse_bool(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem = detail::assign_option(layer.exit_on_error, *parsed, key);
    } else if (key == "symbolize") {
      const auto parsed = detail::parse_bool(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem = detail::assign_option(layer.symbolize, *parsed, key);
    } else if (key == "flush_each_report") {
      const auto parsed = detail::parse_bool(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem =
          detail::assign_option(layer.flush_each_report, *parsed, key);
    } else if (key == "unsigned_overflow") {
      const auto parsed = detail::parse_bool(key, value);
      if (!parsed) {
        return std::unexpected<config_error>{parsed.error()};
      }
      problem =
          detail::assign_option(layer.unsigned_overflow, *parsed, key);
    } else if (key == "artifact_dir") {
      const std::optional<config_error> invalid =
          detail::validate_artifact_dir(value);
      if (invalid.has_value()) {
        return std::unexpected<config_error>{*invalid};
      }
      problem = detail::assign_option(layer.artifact_dir,
                                      std::string{value}, key);
    } else {
      return std::unexpected<config_error>{config_error{
          config_error_code::unknown_key, std::string{key},
          "unknown option key"}};
    }
    if (problem.has_value()) {
      return std::unexpected<config_error>{*problem};
    }
  }
  return layer;
}

template <typename T>
inline const T& pick_option(const T& fallback, const option_layer& cli,
                            const option_layer& env,
                            const option_layer& config,
                            std::optional<T> option_layer::*member) {
  if ((cli.*member).has_value()) {
    return *(cli.*member);
  }
  if ((env.*member).has_value()) {
    return *(env.*member);
  }
  if ((config.*member).has_value()) {
    return *(config.*member);
  }
  return fallback;
}

// Build mode fixes the compiled check set. A fast build accepts only fast
// runtime options; full, fuzz, and ci builds share full instrumentation and
// accept every runtime mode. Normal builds without ReflectSan definitions do
// not enforce a compiled restriction.
inline constexpr bool mode_compatible(mode compiled, mode selected) noexcept {
  return compiled != mode::fast || selected == mode::fast;
}

#if defined(REFLECTSAN_ENABLED) && REFLECTSAN_ENABLED
inline constexpr bool enforce_compiled_mode = true;
#else
inline constexpr bool enforce_compiled_mode = false;
#endif

// Resolve layers in fixed precedence order: CLI wrapper, environment, runtime
// configuration call. Mode-specific defaults apply only to fields that no
// layer sets.
inline std::expected<runtime_options, config_error> resolve_option_layers(
    const option_layer& cli, const option_layer& env,
    const option_layer& config) {
  const mode selected = pick_option<mode>(build_default_mode(), cli, env,
                                          config,
                                          &option_layer::selected_mode);
  if (enforce_compiled_mode &&
      !mode_compatible(build_default_mode(), selected)) {
    return std::unexpected<config_error>{config_error{
        config_error_code::mode_mismatch, "mode",
        "runtime mode is incompatible with the compiled build mode"}};
  }
  runtime_options options = default_options(selected);
  options.quarantine_bytes = pick_option<std::size_t>(
      options.quarantine_bytes, cli, env, config,
      &option_layer::quarantine_bytes);
  options.report_limit = pick_option<std::size_t>(
      options.report_limit, cli, env, config,
      &option_layer::report_limit);
  if (options.report_limit == 0U) {
    return std::unexpected<config_error>{config_error{
        config_error_code::invalid_value, "report_limit",
        "report_limit must be at least 1"}};
  }
  options.continue_mode = pick_option<bool>(
      false, cli, env, config, &option_layer::continue_mode);
  options.exit_on_error = pick_option<bool>(
      true, cli, env, config, &option_layer::exit_on_error);
  options.symbolize = pick_option<bool>(
      false, cli, env, config, &option_layer::symbolize);
  options.flush_each_report = pick_option<bool>(
      false, cli, env, config, &option_layer::flush_each_report);
  options.unsigned_overflow = pick_option<bool>(
      false, cli, env, config, &option_layer::unsigned_overflow);
  if (selected == mode::fast && options.unsigned_overflow) {
    return std::unexpected<config_error>{config_error{
        config_error_code::mode_mismatch, "unsigned_overflow",
        "unsigned_overflow is only available in full, fuzz, and ci modes"}};
  }
  options.artifact_dir = pick_option<std::string>(
      std::string{}, cli, env, config, &option_layer::artifact_dir);
  if (selected == mode::fuzz && options.artifact_dir.empty()) {
    return std::unexpected<config_error>{config_error{
        config_error_code::artifact_dir_required, "artifact_dir",
        "fuzz mode requires artifact_dir"}};
  }
  return options;
}

inline std::expected<runtime_options, config_error> parse_runtime_options(
    std::string_view text) {
  const auto layer = parse_option_layer(text);
  if (!layer) {
    return std::unexpected<config_error>{layer.error()};
  }
  return resolve_option_layers(option_layer{}, option_layer{}, *layer);
}

inline std::expected<runtime_options, config_error> resolve_from_environment(
    std::string_view cli_text, const option_layer& config,
    const char* variable = "REFLECTSAN_OPTIONS") {
  const auto cli = parse_option_layer(cli_text);
  if (!cli) {
    return std::unexpected<config_error>{cli.error()};
  }
  if (variable == nullptr) {
    return std::unexpected<config_error>{config_error{
        config_error_code::invalid_value, "variable",
        "environment variable name must not be null"}};
  }
  if (variable[0] == '\0') {
    return std::unexpected<config_error>{config_error{
        config_error_code::invalid_value, "variable",
        "environment variable name must not be empty"}};
  }
  option_layer env;
  const char* raw = std::getenv(variable);
  if (raw != nullptr && raw[0] != '\0') {
    const auto parsed = parse_option_layer(std::string_view{raw});
    if (!parsed) {
      return std::unexpected<config_error>{parsed.error()};
    }
    env = *parsed;
  }
  return resolve_option_layers(*cli, env, config);
}

namespace detail {

inline constexpr std::uint64_t fnv_offset_basis = 14695981039346656037ULL;
inline constexpr std::uint64_t fnv_prime = 1099511628211ULL;

inline constexpr std::uint64_t hash_bytes(std::uint64_t hash,
                                          std::string_view data) noexcept {
  for (const char character : data) {
    hash ^= static_cast<std::uint64_t>(
        static_cast<unsigned char>(character));
    hash *= fnv_prime;
  }
  return hash;
}

inline constexpr std::uint64_t hash_u32(std::uint64_t hash,
                                        std::uint32_t value) noexcept {
  for (unsigned int shift = 0; shift < 32U; shift += 8U) {
    hash ^= static_cast<std::uint64_t>((value >> shift) & 0xFFU);
    hash *= fnv_prime;
  }
  return hash;
}

}  // namespace detail

// Deterministic 64-bit site key derived from repository-relative path,
// 1-based line and column, mangled function name, check class, and occurrence
// ordinal using FNV-1a 64.
inline constexpr std::uint64_t witness_site_key(
    std::string_view path, std::uint32_t line, std::uint32_t column,
    std::string_view function, std::string_view check_class,
    std::uint32_t ordinal = 0) noexcept {
  std::uint64_t hash = detail::fnv_offset_basis;
  hash = detail::hash_bytes(hash, path);
  hash = detail::hash_u32(hash, 0U);
  hash = detail::hash_u32(hash, line);
  hash = detail::hash_u32(hash, column);
  hash = detail::hash_bytes(hash, function);
  hash = detail::hash_u32(hash, 0U);
  hash = detail::hash_bytes(hash, check_class);
  hash = detail::hash_u32(hash, ordinal);
  return hash;
}

inline constexpr std::uint32_t fold_site_key(std::uint64_t key) noexcept {
  return static_cast<std::uint32_t>(key ^ (key >> 32U));
}

// Public 32-bit site id folded from the 64-bit site key. Collision resolution
// and the full key manifest are part of the static site-table contract.
inline constexpr std::uint32_t witness_site_id(
    std::string_view path, std::uint32_t line, std::uint32_t column,
    std::string_view function, std::string_view check_class,
    std::uint32_t ordinal = 0) noexcept {
  return fold_site_key(witness_site_key(path, line, column, function,
                                        check_class, ordinal));
}

inline constexpr std::uint32_t site_engine_builder_finish =
    witness_site_id("src/engine/engine.cppm", 1606, 1,
                    "reflect::engine::builder::finish", "dom", 0);

inline constexpr std::uint32_t site_engine_builder_text_view =
    witness_site_id("src/engine/engine.cppm", 1406, 1,
                    "reflect::engine::builder::text_view", "text", 0);

inline constexpr std::uint32_t site_engine_builder_make_array_since =
    witness_site_id("src/engine/engine.cppm", 1440, 1,
                    "reflect::engine::builder::make_array_since",
                    "builder-mark", 0);

inline constexpr std::uint32_t site_engine_builder_make_object_since =
    witness_site_id("src/engine/engine.cppm", 1482, 1,
                    "reflect::engine::builder::make_object_since",
                    "builder-mark", 0);

inline constexpr std::uint32_t site_scanner_tape_build =
    witness_site_id("src/formats/json/scanner.cppm", 2123, 1,
                    "reflect::json::scanner::structural_index::build", "tape",
                    0);

inline constexpr std::uint32_t site_parser_run =
    witness_site_id("src/formats/json/parser.cppm", 175, 1,
                    "reflect::json::parser::detail::parser::run", "parser", 0);

inline constexpr std::uint32_t site_serializer_stringify =
    witness_site_id("src/formats/json/serializer.cppm", 1730, 1,
                    "reflect::json::stringify", "dom", 0);

inline constexpr std::uint32_t site_ondemand_decode_token =
    witness_site_id("src/formats/json/ondemand.cppm", 3887, 1,
                    "reflect::json::ondemand::document::decode_token",
                    "utf8", 0);

inline constexpr std::uint32_t site_stream_segment_bounds =
    witness_site_id("src/formats/json/stream.cppm", 485, 1,
                    "reflect::json::stream::document_stream::parse_value_at",
                    "stream", 0);

inline constexpr std::uint32_t site_stream_rebase =
    witness_site_id("src/formats/json/stream.cppm", 268, 1,
                    "reflect::json::stream::stream_document::rebase",
                    "stream", 0);

inline constexpr std::uint32_t site_stream_rebase_error =
    witness_site_id("src/formats/json/stream.cppm", 189, 1,
                    "reflect::json::stream::detail::rebase_error",
                    "stream", 0);

inline constexpr std::uint32_t site_patch_path_token =
    witness_site_id("src/formats/json/patch.cppm", 605, 1,
                    "reflect::json::patch::detail::parse_pointer",
                    "patch", 0);

inline constexpr std::uint32_t site_patch_frame_next =
    witness_site_id("src/formats/json/patch.cppm", 273, 1,
                    "reflect::json::patch::detail::from_value",
                    "patch-frame", 0);

inline constexpr std::uint32_t site_patch_emit_next =
    witness_site_id("src/formats/json/patch.cppm", 361, 1,
                    "reflect::json::patch::detail::to_document",
                    "patch-frame", 0);

inline constexpr std::uint32_t site_patch_copy_node =
    witness_site_id("src/formats/json/patch.cppm", 248, 1,
                    "reflect::json::patch::detail::from_value",
                    "patch-node", 0);

inline constexpr std::uint32_t site_parser_value_boundary =
    witness_site_id("src/formats/json/parser.cppm", 910, 1,
                    "reflect::json::parser::detail::parser::parse_value",
                    "parser", 0);

inline constexpr std::uint32_t site_ondemand_token_pointer =
    witness_site_id("src/formats/json/ondemand.cppm", 3265, 1,
                    "reflect::json::ondemand::value::current_depth",
                    "ondemand-token-pointer", 0);

inline constexpr std::uint32_t site_ondemand_token_index =
    witness_site_id("src/formats/json/ondemand.cppm", 5244, 1,
                    "reflect::json::ondemand::read_token",
                    "ondemand-token-index", 0);

inline constexpr std::uint32_t site_ondemand_depth_walk =
    witness_site_id("src/formats/json/ondemand.cppm", 3265, 1,
                    "reflect::json::ondemand::value::current_depth",
                    "ondemand-depth", 0);

inline constexpr std::uint32_t site_scanner_simd_block =
    witness_site_id("src/formats/json/scanner.cppm", 1769, 1,
                    "reflect::json::scanner::detail::stage1_indexer::"
                    "process_block",
                    "simd-block", 0);

inline constexpr std::uint32_t site_engine_builder_size =
    witness_site_id("src/engine/engine.cppm", 1126, 1,
                    "reflect::engine::builder::sanitize_size",
                    "builder-size", 0);

inline constexpr std::uint32_t site_engine_builder_push =
    witness_site_id("src/engine/engine.cppm", 1442, 1,
                    "reflect::engine::builder::push", "builder-push", 0);

inline constexpr std::uint32_t site_engine_builder_pool_class =
    witness_site_id("src/engine/engine.cppm", 407, 1,
                    "reflect::engine::detail::pooled_allocator::allocate",
                    "builder-pool", 0);

inline constexpr std::uint32_t site_scanner_decode_string =
    witness_site_id("src/formats/json/scanner.cppm", 2221, 1,
                    "reflect::json::scanner::decode_string",
                    "escape-decode", 0);

inline constexpr std::uint32_t site_parser_decode_string =
    witness_site_id("src/formats/json/parser.cppm", 37, 1,
                    "reflect::json::parser::detail::sanitize_decoded_string",
                    "escape-decode", 0);

struct site_descriptor {
  std::uint32_t site_id = 0;
  std::uint64_t site_key = 0;
  std::string_view file{};
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string_view function{};
  std::string_view check_class{};
  std::string_view proof_status{};
  std::string_view proof_rule{};
  std::string_view witness_class{};
};

namespace detail {

inline constexpr site_descriptor make_site_descriptor(
    std::string_view file, std::uint32_t line, std::uint32_t column,
    std::string_view function, std::string_view check_class) noexcept {
  const std::uint64_t key =
      witness_site_key(file, line, column, function, check_class, 0);
  return site_descriptor{fold_site_key(key), key, file, line, column,
                         function, check_class, "checked", "",
                         "reflect_witness"};
}

inline constexpr std::array<site_descriptor, 25> site_descriptor_table{{
    make_site_descriptor("src/engine/engine.cppm", 1606, 1,
                         "reflect::engine::builder::finish", "dom"),
    make_site_descriptor("src/engine/engine.cppm", 1406, 1,
                         "reflect::engine::builder::text_view", "text"),
    make_site_descriptor("src/formats/json/scanner.cppm", 2123, 1,
                         "reflect::json::scanner::structural_index::build",
                         "tape"),
    make_site_descriptor("src/formats/json/parser.cppm", 175, 1,
                         "reflect::json::parser::detail::parser::run",
                         "parser"),
    make_site_descriptor("src/formats/json/serializer.cppm", 1730, 1,
                         "reflect::json::stringify", "dom"),
    make_site_descriptor("src/formats/json/ondemand.cppm", 3887, 1,
                         "reflect::json::ondemand::document::decode_token",
                         "utf8"),
    make_site_descriptor(
        "src/formats/json/stream.cppm", 485, 1,
        "reflect::json::stream::document_stream::parse_value_at", "stream"),
    make_site_descriptor("src/formats/json/stream.cppm", 268, 1,
                         "reflect::json::stream::stream_document::rebase",
                         "stream"),
    make_site_descriptor("src/formats/json/stream.cppm", 189, 1,
                         "reflect::json::stream::detail::rebase_error",
                         "stream"),
    make_site_descriptor("src/formats/json/patch.cppm", 605, 1,
                         "reflect::json::patch::detail::parse_pointer",
                         "patch"),
    make_site_descriptor("src/formats/json/patch.cppm", 273, 1,
                         "reflect::json::patch::detail::from_value",
                         "patch-frame"),
    make_site_descriptor("src/formats/json/patch.cppm", 361, 1,
                         "reflect::json::patch::detail::to_document",
                         "patch-frame"),
    make_site_descriptor("src/formats/json/patch.cppm", 248, 1,
                         "reflect::json::patch::detail::from_value",
                         "patch-node"),
    make_site_descriptor("src/engine/engine.cppm", 1440, 1,
                         "reflect::engine::builder::make_array_since",
                         "builder-mark"),
    make_site_descriptor("src/engine/engine.cppm", 1482, 1,
                         "reflect::engine::builder::make_object_since",
                         "builder-mark"),
    make_site_descriptor("src/formats/json/parser.cppm", 910, 1,
                         "reflect::json::parser::detail::parser::parse_value",
                         "parser"),
    make_site_descriptor("src/formats/json/ondemand.cppm", 3265, 1,
                         "reflect::json::ondemand::value::current_depth",
                         "ondemand-token-pointer"),
    make_site_descriptor("src/formats/json/ondemand.cppm", 5244, 1,
                         "reflect::json::ondemand::read_token",
                         "ondemand-token-index"),
    make_site_descriptor("src/formats/json/ondemand.cppm", 3265, 1,
                         "reflect::json::ondemand::value::current_depth",
                         "ondemand-depth"),
    make_site_descriptor(
        "src/formats/json/scanner.cppm", 1769, 1,
        "reflect::json::scanner::detail::stage1_indexer::process_block",
        "simd-block"),
    make_site_descriptor("src/engine/engine.cppm", 1126, 1,
                         "reflect::engine::builder::sanitize_size",
                         "builder-size"),
    make_site_descriptor("src/engine/engine.cppm", 1442, 1,
                         "reflect::engine::builder::push", "builder-push"),
    make_site_descriptor(
        "src/engine/engine.cppm", 407, 1,
        "reflect::engine::detail::pooled_allocator::allocate", "builder-pool"),
    make_site_descriptor("src/formats/json/scanner.cppm", 2221, 1,
                         "reflect::json::scanner::decode_string",
                         "escape-decode"),
    make_site_descriptor("src/formats/json/parser.cppm", 37, 1,
                         "reflect::json::parser::detail::sanitize_decoded_string",
                         "escape-decode"),
}};

}  // namespace detail

static_assert(detail::site_descriptor_table[0].site_id ==
                  site_engine_builder_finish,
              "builder finish site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[1].site_id ==
                  site_engine_builder_text_view,
              "builder text view site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[2].site_id ==
                  site_scanner_tape_build,
              "scanner tape build site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[3].site_id == site_parser_run,
              "parser run site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[4].site_id ==
                  site_serializer_stringify,
              "serializer stringify site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[5].site_id ==
                  site_ondemand_decode_token,
              "on-demand decode site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[6].site_id ==
                  site_stream_segment_bounds,
              "stream segment site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[7].site_id == site_stream_rebase,
              "stream rebase site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[8].site_id ==
                  site_stream_rebase_error,
              "stream rebase error site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[9].site_id ==
                  site_patch_path_token,
              "patch path site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[10].site_id ==
                  site_patch_frame_next,
              "patch frame site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[11].site_id ==
                  site_patch_emit_next,
              "patch emit site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[12].site_id ==
                  site_patch_copy_node,
              "patch copy site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[13].site_id ==
                  site_engine_builder_make_array_since,
              "builder array mark site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[14].site_id ==
                  site_engine_builder_make_object_since,
              "builder object mark site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[15].site_id ==
                  site_parser_value_boundary,
              "parser value boundary site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[16].site_id ==
                  site_ondemand_token_pointer,
              "on-demand token pointer site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[17].site_id ==
                  site_ondemand_token_index,
              "on-demand token index site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[18].site_id ==
                  site_ondemand_depth_walk,
              "on-demand depth walk site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[19].site_id ==
                  site_scanner_simd_block,
              "scanner SIMD block site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[20].site_id ==
                  site_engine_builder_size,
              "builder size site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[21].site_id ==
                  site_engine_builder_push,
              "builder push site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[22].site_id ==
                  site_engine_builder_pool_class,
              "builder pool site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[23].site_id ==
                  site_scanner_decode_string,
              "scanner decode site id drifted from descriptor table");
static_assert(detail::site_descriptor_table[24].site_id ==
                  site_parser_decode_string,
              "parser decode site id drifted from descriptor table");

// Sorted static site and proof table for manifest export. The table is
// ordered by site_id with site_key as a deterministic tie-break so callers can
// detect and reject unresolved 32-bit collisions. The definition is emitted
// once in the compiled module implementation unit.
std::span<const site_descriptor> site_manifest() noexcept;

// Verifies the static manifest contract: every descriptor recomputes from its
// tuple and no two descriptors share a folded 32-bit site id or 64-bit key.
inline bool site_manifest_valid() noexcept {
  const std::span<const site_descriptor> sites = site_manifest();
  for (std::size_t index = 0; index < sites.size(); ++index) {
    const site_descriptor& site = sites[index];
    if (site.site_id != witness_site_id(site.file, site.line, site.column,
                                        site.function, site.check_class) ||
        site.site_key != witness_site_key(site.file, site.line, site.column,
                                          site.function, site.check_class)) {
      return false;
    }
    if (index > 0U) {
      const site_descriptor& previous = sites[index - 1U];
      if (site.site_id <= previous.site_id ||
          site.site_key == previous.site_key) {
        return false;
      }
    }
  }
  return true;
}

inline core::site_location site_location_for(
    std::uint32_t site_id) noexcept {
  for (const site_descriptor& site : site_manifest()) {
    if (site.site_id == site_id) {
      return core::site_location{site.file, site.line, site.column,
                                 site.function};
    }
  }
  return {};
}

enum class violation_action : std::uint8_t {
  record_only,
  exit_two,
  exit_three,
  abort_process,
};

inline constexpr std::string_view violation_action_name(
    violation_action value) noexcept {
  switch (value) {
    case violation_action::record_only:
      return "record_only";
    case violation_action::exit_two:
      return "exit_two";
    case violation_action::exit_three:
      return "exit_three";
    case violation_action::abort_process:
      return "abort_process";
  }
  return "unknown";
}

// Deterministic process-wide thread registry. Thread 0 is the first thread
// that touches the runtime, which is the main thread for single-threaded
// programs. Registration order is fixed by program execution; cross-thread
// execution order is not part of the deterministic guarantee. Definitions are
// emitted once in the compiled module implementation unit.
std::uint32_t allocate_thread_id() noexcept;

std::uint32_t current_thread_id() noexcept;

struct runtime_state {
  runtime_options options{};
  core::report_builder report{};
  std::uint32_t thread_id = 0;
  bool violation_seen = false;
  std::uint64_t violations_seen = 0;
  std::uint64_t checks_checked = 0;
  std::string_view replay_input{};

  explicit runtime_state(runtime_options configured = build_default_options())
      : options(std::move(configured)),
        report(options.report_limit),
        thread_id(current_thread_id()) {}

  // Policy is per category. Collection mode only suppresses fatal handling
  // for Reflect witnesses; address, temporal, arithmetic, type, and config
  // violations remain fatal. Configuration errors always fail closed with
  // exit code 3.
  violation_action policy(
      core::code code_id = core::code::text_range_out_of_bounds) const noexcept {
    const core::category kind = core::category_of(code_id);
    if (kind == core::category::config) {
      return violation_action::exit_three;
    }
    if (kind == core::category::reflect &&
        (options.continue_mode || !options.exit_on_error)) {
      return violation_action::record_only;
    }
    if (options.selected_mode == mode::ci) {
      return violation_action::exit_two;
    }
    return violation_action::abort_process;
  }

  violation_action record(std::uint32_t site_id, const core::diagnostic& error,
                          const core::site_location& location = {}) noexcept {
    violation_seen = true;
    ++violations_seen;
    const core::site_location resolved =
        location.file.empty() ? site_location_for(site_id) : location;
    try {
      report.add(site_id, error, resolved, thread_id);
    } catch (...) {
      // Witness hooks are noexcept and must keep reporting violations even
      // when diagnostic storage cannot be allocated. The report builder
      // publishes an entry only after all of its fields are staged, so a
      // failed add leaves existing entries intact.
    }
    return policy(error.code_id);
  }

  int exit_code() const noexcept {
    return violation_seen ? 2 : 0;
  }

  void reset(runtime_options configured) {
    options = std::move(configured);
    report = core::report_builder{options.report_limit};
    violation_seen = false;
    violations_seen = 0;
    checks_checked = 0;
    replay_input = {};
  }
};

// Thread-local active runtime state with a single definition in the compiled
// module implementation unit so every importer shares one registry and state
// instance instead of a per-TU inline function-local static.
runtime_state& active_runtime() noexcept;

inline void reset_runtime(const runtime_options& options) {
  active_runtime().reset(options);
}

inline void reset_runtime_to_defaults() {
  active_runtime().reset(build_default_options());
}

inline std::string render_active_report_json(
    std::size_t input_size = core::no_value) {
  const runtime_state& state = active_runtime();
  return core::render_report_json(
      state.report, mode_name(state.options.selected_mode), input_size);
}

namespace detail {

inline bool write_file_chunk(void* context, const char* data,
                             std::size_t size) noexcept {
  auto* file = static_cast<std::FILE*>(context);
  if (file == nullptr) {
    return false;
  }
  return std::fwrite(data, 1, size, file) == size;
}

}  // namespace detail

// Allocation-free fatal report writer. Streams the active report in chunks
// through a stack buffer so memory or lifetime violations can be reported
// without general heap allocation. Output bytes match
// render_active_report_json exactly.
inline bool write_active_report_json(
    std::FILE* file, std::size_t input_size = core::no_value) noexcept {
  const runtime_state& state = active_runtime();
  return core::write_report_json(
      detail::write_file_chunk, file, state.report,
      mode_name(state.options.selected_mode), input_size);
}

inline constexpr std::string_view replay_schema = "reflectsan.replay.v1";
inline constexpr std::string_view tool_version = "0.1.0";
inline constexpr std::uint32_t abi_version = 2;

namespace detail {

inline void append_hash_field(std::string& out, std::string_view field) {
  out += std::to_string(field.size());
  out.push_back(':');
  out += field;
  out.push_back(';');
}

inline void append_hash_bool(std::string& out, std::string_view key,
                             bool value) {
  out += key;
  out.push_back('=');
  out += value ? "true" : "false";
  out.push_back(';');
}

inline void append_hash_size(std::string& out, std::string_view key,
                             std::size_t value) {
  out += key;
  out.push_back('=');
  out += std::to_string(value);
  out.push_back(';');
}

}  // namespace detail

// Canonical sorted option string for replay hashing and metadata. The
// artifact directory is intentionally excluded so the same violation hashes
// and names identically regardless of where artifacts are written.
inline std::string canonical_replay_options(
    const runtime_options& options) {
  std::string out;
  detail::append_hash_bool(out, "continue_mode", options.continue_mode);
  detail::append_hash_bool(out, "exit_on_error", options.exit_on_error);
  detail::append_hash_bool(out, "flush_each_report",
                           options.flush_each_report);
  out += "mode=";
  out += mode_name(options.selected_mode);
  out.push_back(';');
  detail::append_hash_size(out, "quarantine_bytes",
                           options.quarantine_bytes);
  detail::append_hash_size(out, "report_limit", options.report_limit);
  detail::append_hash_bool(out, "symbolize", options.symbolize);
  detail::append_hash_bool(out, "unsigned_overflow",
                           options.unsigned_overflow);
  return out;
}

// Canonical replay hash over length-prefixed schema, tool version, ABI
// version, mode, canonical options, and input bytes.
inline std::string replay_sha256(const runtime_options& options,
                                 std::string_view input) {
  std::string canonical;
  detail::append_hash_field(canonical, replay_schema);
  detail::append_hash_field(canonical, tool_version);
  detail::append_hash_field(canonical, std::to_string(abi_version));
  detail::append_hash_field(canonical, mode_name(options.selected_mode));
  detail::append_hash_field(canonical, canonical_replay_options(options));
  detail::append_hash_field(canonical, input);
  return core::sha256_hex(canonical);
}

// Deterministic replay command line independent of the artifact directory.
inline std::string replay_command_text(const runtime_options& options) {
  std::string command = "reflectsan replay --mode ";
  command += mode_name(options.selected_mode);
  command += " --options \"";
  command += canonical_replay_options(options);
  command += "\" --input input.bin --report report.json";
  return command;
}

// Deterministic replay metadata renderer. Field order is fixed and no
// absolute path, timestamp, hostname, or environment data is included.
inline std::string render_replay_meta_json(
    const runtime_options& options, const core::report_builder& report,
    std::string_view input, std::string_view sha256) {
  const std::string canonical = canonical_replay_options(options);
  const std::string command = replay_command_text(options);
  std::string out;
  out += "{\"schema\":";
  core::append_json_string(out, replay_schema);
  out += ",\"tool_version\":";
  core::append_json_string(out, tool_version);
  out += ",\"abi_version\":";
  out += std::to_string(abi_version);
  out += ",\"mode\":";
  core::append_json_string(out, mode_name(options.selected_mode));
  out += ",\"canonical_options\":";
  core::append_json_string(out, canonical);
  out += ",\"input_size\":";
  out += std::to_string(input.size());
  out += ",\"sha256\":";
  core::append_json_string(out, sha256);
  out += ",\"first_error\":";
  if (report.entries().empty()) {
    out += "null";
  } else {
    core::append_report_entry_json(out, report.entries().front());
  }
  out += ",\"replay_command\":";
  core::append_json_string(out, command);
  out += "}\n";
  return out;
}

struct replay_artifact {
  std::string sha256{};
  std::string directory{};

  [[nodiscard]] bool ok() const noexcept { return !sha256.empty(); }
};

// Write input.bin, report.json, meta.json, and command.txt under
// <artifact_dir>/<sha256>/. All four files are staged in a temporary sibling
// directory and published with a rename; on failure the staging directory is
// removed and no partial artifact directory is left behind. Returns an empty
// result on filesystem failure.
inline replay_artifact write_replay_artifact(
    const runtime_options& options, const core::report_builder& report,
    std::string_view input, std::size_t input_size = core::no_value) {
  if (options.artifact_dir.empty()) {
    return {};
  }
  replay_artifact artifact{};
  artifact.sha256 = replay_sha256(options, input);
  const std::filesystem::path root = options.artifact_dir;
  const std::filesystem::path directory = root / artifact.sha256;
  const std::filesystem::path staging =
      root / ("." + artifact.sha256 + ".tmp");
  const std::filesystem::path backup =
      root / ("." + artifact.sha256 + ".bak");
  const auto remove_staging = [&staging]() {
    std::error_code cleanup_error;
    std::filesystem::remove_all(staging, cleanup_error);
  };
  remove_staging();
  std::error_code error;
  std::filesystem::create_directories(staging, error);
  if (error) {
    return {};
  }
  const std::size_t declared_size =
      input_size == core::no_value ? input.size() : input_size;
  const std::string report_json =
      core::render_report_json(report, mode_name(options.selected_mode),
                               declared_size);
  const std::string meta_json =
      render_replay_meta_json(options, report, input, artifact.sha256);
  std::string command_text = replay_command_text(options);
  command_text.push_back('\n');
  const auto write_file = [&](const char* name,
                              std::string_view content) -> bool {
    std::ofstream stream{staging / name,
                         std::ios::binary | std::ios::trunc};
    if (!stream) {
      return false;
    }
    stream.write(content.data(),
                 static_cast<std::streamsize>(content.size()));
    stream.close();
    return static_cast<bool>(stream);
  };
  if (!write_file("input.bin", input) ||
      !write_file("report.json", report_json) ||
      !write_file("meta.json", meta_json) ||
      !write_file("command.txt", command_text)) {
    remove_staging();
    return {};
  }
  constexpr std::array<const char*, 4> artifact_files{
      "input.bin", "report.json", "meta.json", "command.txt"};
  std::error_code status_error;
  const std::filesystem::file_status final_status =
      std::filesystem::symlink_status(directory, status_error);
  if (status_error &&
      status_error != std::errc::no_such_file_or_directory) {
    remove_staging();
    return {};
  }
  const bool final_exists =
      status_error != std::errc::no_such_file_or_directory &&
      final_status.type() != std::filesystem::file_type::not_found;
  if (final_exists &&
      final_status.type() != std::filesystem::file_type::directory) {
    remove_staging();
    return {};
  }
  if (final_exists) {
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
        remove_staging();
        return {};
      }
    }
    std::error_code backup_error;
    std::filesystem::remove_all(backup, backup_error);
    if (backup_error) {
      remove_staging();
      return {};
    }
    std::filesystem::rename(directory, backup, error);
    if (error) {
      remove_staging();
      return {};
    }
    std::filesystem::rename(staging, directory, error);
    if (error) {
      std::error_code restore_error;
      std::filesystem::rename(backup, directory, restore_error);
      remove_staging();
      return {};
    }
    std::error_code remove_error;
    std::filesystem::remove_all(backup, remove_error);
  } else {
    std::filesystem::rename(staging, directory, error);
    if (error) {
      remove_staging();
      return {};
    }
  }
  artifact.directory = directory.string();
  return artifact;
}

namespace detail {

inline void handle_violation_action(violation_action action,
                                    std::size_t input_size) noexcept {
  if (action == violation_action::record_only) {
    return;
  }
  const runtime_state& state = active_runtime();
  if (state.options.selected_mode == mode::fuzz &&
      !state.options.artifact_dir.empty()) {
    try {
      static_cast<void>(write_replay_artifact(
          state.options, state.report, state.replay_input, input_size));
    } catch (...) {
      // Fatal handling runs on a noexcept path; continue to the streaming
      // report and configured exit/abort action without heap allocation.
    }
  }
  static_cast<void>(write_active_report_json(stderr, input_size));
  static_cast<void>(std::fflush(stderr));
  if (action == violation_action::exit_three) {
    std::exit(3);
  }
  if (action == violation_action::exit_two) {
    std::exit(2);
  }
  std::abort();
}

inline void report_if_invalid(const core::validation_result& result,
                              std::uint32_t site_id,
                              std::size_t input_size) noexcept {
  if (result) {
    return;
  }
  runtime_state& state = active_runtime();
  const violation_action action = state.record(site_id, result.error());
  handle_violation_action(action, input_size);
}

}  // namespace detail

// Reflect-aware hook entry points. Each increments the deterministic check
// counter and reports the first witness violation through the active runtime
// state. In record-only modes the call returns and library return values are
// untouched; in fatal modes the process exits or aborts with the JSON report.
inline void check_builder_mark_witness(std::size_t mark,
                                       std::size_t current_size,
                                       std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_builder_mark(mark, current_size),
                            site_id, current_size);
}

inline void check_builder_mark_history_witness(
    std::size_t mark, std::size_t current_size, std::size_t previous_end,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_builder_mark_history(mark, current_size, previous_end),
      site_id, current_size);
}

inline void check_text_range_witness(std::size_t arena_size,
                                     std::uint32_t offset,
                                     std::uint32_t length,
                                     std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_text_range(arena_size, offset, length), site_id,
      arena_size);
}

inline void check_dom_witness(const core::dom_witness& witness,
                              std::uint32_t site_id,
                              std::size_t input_size = core::no_value) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_dom(witness), site_id, input_size);
}

inline void check_tape_witness(std::span<const core::tape_token> tokens,
                               std::string_view input, std::size_t max_depth,
                               std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  state.replay_input = input;
  detail::report_if_invalid(core::check_tape(tokens, input, max_depth),
                            site_id, input.size());
  state.replay_input = {};
}

inline void check_utf8_witness(std::string_view text,
                               std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  state.replay_input = text;
  detail::report_if_invalid(core::check_utf8(text), site_id, text.size());
  state.replay_input = {};
}

inline void check_parser_witness(const core::parser_witness& witness,
                                 std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  state.replay_input = witness.input;
  detail::report_if_invalid(core::check_parser(witness), site_id,
                            witness.input_size);
  state.replay_input = {};
}

inline void check_ondemand_token_pointer_witness(
    std::size_t token_count, std::size_t token_offset,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_ondemand_token_pointer(token_count, token_offset), site_id,
      token_count);
}

inline void check_ondemand_token_index_witness(
    std::size_t token_count, std::size_t token_index,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_ondemand_token_index(token_count, token_index), site_id,
      token_count);
}

inline void check_ondemand_depth_walk_witness(
    std::size_t token_count, std::size_t self_index, std::size_t depth,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_ondemand_depth_walk(token_count, self_index, depth),
      site_id, token_count);
}

inline void check_simd_block_witness(
    const core::simd_block_witness& witness,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_simd_block(witness), site_id,
                            witness.input_size);
}

inline void check_stream_segment_witness(std::size_t input_size,
                                         std::size_t begin, std::size_t end,
                                         std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_stream_segment(input_size, begin, end), site_id,
      input_size);
}

inline void check_stream_rebase_witness(std::size_t source_size,
                                        std::size_t base, std::size_t length,
                                        std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_stream_rebase(source_size, base, length), site_id,
      source_size);
}

inline void check_patch_path_witness(std::string_view token,
                                     std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_patch_path_token(token), site_id,
                            token.size());
}

inline void check_patch_frame_next_witness(std::size_t source_size,
                                           std::size_t next,
                                           std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_patch_frame_next(source_size, next),
                            site_id, source_size);
}

inline void check_patch_node_witness(std::uint8_t kind_value,
                                     std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_patch_node(kind_value), site_id,
                            core::no_value);
}

inline void check_builder_node_index_witness(std::size_t node_count,
                                             std::size_t index,
                                             std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_builder_node_index(node_count, index), site_id, node_count);
}

inline void check_builder_size_witness(std::size_t current_size,
                                       std::size_t add_size,
                                       std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(core::check_builder_size(current_size, add_size),
                            site_id, current_size);
}

inline void check_builder_pool_class_witness(
    std::size_t requested_bytes, std::size_t size_class,
    std::size_t min_bytes, std::size_t class_count,
    std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  detail::report_if_invalid(
      core::check_builder_pool_class(requested_bytes, size_class, min_bytes,
                                     class_count),
      site_id, requested_bytes);
}

inline void check_escape_decode_witness(std::string_view decoded,
                                        std::uint32_t site_id) noexcept {
  runtime_state& state = active_runtime();
  ++state.checks_checked;
  state.replay_input = decoded;
  detail::report_if_invalid(core::check_escape_decode(decoded), site_id,
                            decoded.size());
  state.replay_input = {};
}

}  // namespace reflect::sanitize::runtime
