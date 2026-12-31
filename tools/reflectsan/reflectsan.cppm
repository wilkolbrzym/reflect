module;

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <map>
#include <optional>
#include <ostream>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <cerrno>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

export module reflect.tool.reflectsan;

import reflect.sanitize.core;
import reflect.sanitize.runtime;

export namespace reflect::sanitize::tool {

enum class inspect_error_kind : std::uint8_t {
  invalid_json,
  invalid_schema,
};

struct inspect_error {
  inspect_error_kind kind = inspect_error_kind::invalid_schema;
  std::string message{};
};

using inspect_result = std::expected<std::string, inspect_error>;

inline constexpr std::string_view manifest_schema = "reflectsan.manifest.v1";
inline constexpr std::string_view report_schema = "reflectsan.report.v1";
inline constexpr std::size_t max_report_file_bytes = 64U * 1024U * 1024U;
inline constexpr std::string_view usage_text =
    "usage: reflectsan inspect <report.json> | reflectsan manifest | "
    "reflectsan replay --mode <mode> --options <key=value> --input <path> "
    "--report <path> | reflectsan compile [--mode <mode>] [--dry-run] -- "
    "<compiler command> | reflectsan run [--mode <mode>] "
    "[--options <key=value>] [--dry-run] -- <binary> [args...] | "
    "reflectsan help\n";

namespace detail {

struct json_value {
  enum class kind : std::uint8_t {
    null_value,
    boolean,
    number,
    string,
    array,
    object,
  };

  kind type = kind::null_value;
  bool boolean = false;
  std::string scalar{};
  std::vector<json_value> items{};
  std::vector<std::string> keys{};
  std::vector<json_value> values{};
};

class json_parser {
 public:
  explicit json_parser(std::string_view input) : input_(input) {}

  bool parse(json_value& out, std::string& error) {
    skip_whitespace();
    if (!parse_value(out, 0)) {
      error = error_;
      return false;
    }
    skip_whitespace();
    if (position_ != input_.size()) {
      fail("unexpected trailing content");
      error = error_;
      return false;
    }
    return true;
  }

 private:
  static constexpr std::size_t max_depth = 64;

  void skip_whitespace() noexcept {
    while (position_ < input_.size() &&
           (input_[position_] == ' ' || input_[position_] == '\n' ||
            input_[position_] == '\r' || input_[position_] == '\t')) {
      ++position_;
    }
  }

  bool fail(std::string_view message) {
    error_ = std::string{message} + " at byte " +
             std::to_string(position_);
    return false;
  }

  bool parse_value(json_value& out, std::size_t depth) {
    if (depth > max_depth) {
      return fail("nesting depth exceeded");
    }
    if (position_ >= input_.size()) {
      return fail("unexpected end of input");
    }
    const char character = input_[position_];
    if (character == '{') {
      return parse_object(out, depth);
    }
    if (character == '[') {
      return parse_array(out, depth);
    }
    if (character == '"') {
      out.type = json_value::kind::string;
      return parse_string(out.scalar);
    }
    if (character == 't') {
      return parse_literal("true", json_value::kind::boolean, out, true);
    }
    if (character == 'f') {
      return parse_literal("false", json_value::kind::boolean, out, false);
    }
    if (character == 'n') {
      return parse_literal("null", json_value::kind::null_value, out, false);
    }
    if (character == '-' || (character >= '0' && character <= '9')) {
      return parse_number(out);
    }
    return fail("expected JSON value");
  }

  bool parse_literal(std::string_view literal, json_value::kind type,
                     json_value& out, bool boolean) {
    if (input_.substr(position_, literal.size()) != literal) {
      return fail("invalid literal");
    }
    position_ += literal.size();
    out.type = type;
    out.boolean = boolean;
    return true;
  }

  bool parse_number(json_value& out) {
    const std::size_t start = position_;
    if (position_ < input_.size() && input_[position_] == '-') {
      ++position_;
    }
    if (position_ >= input_.size()) {
      return fail("invalid number");
    }
    if (input_[position_] == '0') {
      ++position_;
    } else if (input_[position_] >= '1' && input_[position_] <= '9') {
      while (position_ < input_.size() && input_[position_] >= '0' &&
             input_[position_] <= '9') {
        ++position_;
      }
    } else {
      return fail("invalid number");
    }
    if (position_ < input_.size() && input_[position_] == '.') {
      ++position_;
      if (position_ >= input_.size() || input_[position_] < '0' ||
          input_[position_] > '9') {
        return fail("invalid number fraction");
      }
      while (position_ < input_.size() && input_[position_] >= '0' &&
             input_[position_] <= '9') {
        ++position_;
      }
    }
    if (position_ < input_.size() &&
        (input_[position_] == 'e' || input_[position_] == 'E')) {
      ++position_;
      if (position_ < input_.size() &&
          (input_[position_] == '+' || input_[position_] == '-')) {
        ++position_;
      }
      if (position_ >= input_.size() || input_[position_] < '0' ||
          input_[position_] > '9') {
        return fail("invalid number exponent");
      }
      while (position_ < input_.size() && input_[position_] >= '0' &&
             input_[position_] <= '9') {
        ++position_;
      }
    }
    out.type = json_value::kind::number;
    out.scalar = input_.substr(start, position_ - start);
    return true;
  }

  static bool is_hex(char character) noexcept {
    return (character >= '0' && character <= '9') ||
           (character >= 'a' && character <= 'f') ||
           (character >= 'A' && character <= 'F');
  }

  static std::uint32_t hex_value(char character) noexcept {
    if (character >= '0' && character <= '9') {
      return static_cast<std::uint32_t>(character - '0');
    }
    if (character >= 'a' && character <= 'f') {
      return static_cast<std::uint32_t>(character - 'a') + 10U;
    }
    return static_cast<std::uint32_t>(character - 'A') + 10U;
  }

  // Standard RFC 8259 \uXXXX decoding to UTF-8. Bytes 0x80..0x7FF use two
  // bytes; previously 0x80..0xFF were mapped to single raw bytes, which was
  // not standard JSON text.
  void append_utf8(std::string& out, std::uint32_t codepoint) {
    if (codepoint <= 0x7FU) {
      out.push_back(static_cast<char>(codepoint));
    } else if (codepoint <= 0x7FFU) {
      out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
      out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else if (codepoint <= 0xFFFFU) {
      out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
      out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
      out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    } else {
      out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
      out.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
      out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
      out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
    }
  }

  bool parse_unicode_escape(std::uint32_t& codepoint) {
    if (position_ + 4U > input_.size()) {
      return fail("truncated unicode escape");
    }
    std::uint32_t value = 0;
    for (unsigned int index = 0; index < 4U; ++index) {
      const char character = input_[position_ + index];
      if (!is_hex(character)) {
        return fail("invalid unicode escape");
      }
      value = (value << 4U) | hex_value(character);
    }
    position_ += 4U;
    if (value >= 0xD800U && value <= 0xDBFFU) {
      if (position_ + 6U > input_.size() || input_[position_] != '\\' ||
          input_[position_ + 1U] != 'u') {
        return fail("lone high surrogate");
      }
      position_ += 2U;
      const std::size_t saved = position_;
      std::uint32_t low = 0;
      for (unsigned int index = 0; index < 4U; ++index) {
        const char character = input_[position_ + index];
        if (!is_hex(character)) {
          return fail("invalid unicode escape");
        }
        low = (low << 4U) | hex_value(character);
      }
      position_ += 4U;
      if (low < 0xDC00U || low > 0xDFFFU) {
        position_ = saved;
        return fail("invalid surrogate pair");
      }
      value = 0x10000U + ((value - 0xD800U) << 10U) + (low - 0xDC00U);
    } else if (value >= 0xDC00U && value <= 0xDFFFU) {
      return fail("lone low surrogate");
    }
    codepoint = value;
    return true;
  }

  bool parse_raw_utf8(std::string& out) {
    const unsigned char lead = static_cast<unsigned char>(input_[position_]);
    std::size_t length = 0;
    std::uint32_t minimum = 0;
    std::uint32_t codepoint = 0;
    if ((lead & 0xE0U) == 0xC0U) {
      length = 2;
      minimum = 0x80U;
      codepoint = lead & 0x1FU;
    } else if ((lead & 0xF0U) == 0xE0U) {
      length = 3;
      minimum = 0x800U;
      codepoint = lead & 0x0FU;
    } else if ((lead & 0xF8U) == 0xF0U) {
      length = 4;
      minimum = 0x10000U;
      codepoint = lead & 0x07U;
    } else {
      return fail("invalid UTF-8 lead byte");
    }
    if (position_ + length > input_.size()) {
      return fail("truncated UTF-8 sequence");
    }
    for (std::size_t index = 1; index < length; ++index) {
      const unsigned char byte =
          static_cast<unsigned char>(input_[position_ + index]);
      if ((byte & 0xC0U) != 0x80U) {
        return fail("invalid UTF-8 continuation byte");
      }
      codepoint = (codepoint << 6U) | (byte & 0x3FU);
    }
    if (codepoint < minimum || codepoint > 0x10FFFFU ||
        (codepoint >= 0xD800U && codepoint <= 0xDFFFU)) {
      return fail("invalid UTF-8 code point");
    }
    out.append(input_.substr(position_, length));
    position_ += length;
    return true;
  }

  bool parse_string(std::string& out) {
    ++position_;
    out.clear();
    while (position_ < input_.size()) {
      const unsigned char byte =
          static_cast<unsigned char>(input_[position_]);
      if (byte == '"') {
        ++position_;
        return true;
      }
      if (byte == '\\') {
        ++position_;
        if (position_ >= input_.size()) {
          return fail("truncated escape");
        }
        const char escape = input_[position_++];
        switch (escape) {
          case '"':
            out.push_back('"');
            break;
          case '\\':
            out.push_back('\\');
            break;
          case '/':
            out.push_back('/');
            break;
          case 'b':
            out.push_back('\b');
            break;
          case 'f':
            out.push_back('\f');
            break;
          case 'n':
            out.push_back('\n');
            break;
          case 'r':
            out.push_back('\r');
            break;
          case 't':
            out.push_back('\t');
            break;
          case 'u': {
            std::uint32_t codepoint = 0;
            if (!parse_unicode_escape(codepoint)) {
              return false;
            }
            append_utf8(out, codepoint);
            break;
          }
          default:
            return fail("invalid escape");
        }
        continue;
      }
      if (byte < 0x20U) {
        return fail("unescaped control character");
      }
      if (byte >= 0x80U) {
        if (!parse_raw_utf8(out)) {
          return false;
        }
        continue;
      }
      out.push_back(static_cast<char>(byte));
      ++position_;
    }
    return fail("unterminated string");
  }

  bool parse_array(json_value& out, std::size_t depth) {
    ++position_;
    out.type = json_value::kind::array;
    skip_whitespace();
    if (position_ < input_.size() && input_[position_] == ']') {
      ++position_;
      return true;
    }
    while (true) {
      json_value item;
      if (!parse_value(item, depth + 1U)) {
        return false;
      }
      out.items.push_back(std::move(item));
      skip_whitespace();
      if (position_ >= input_.size()) {
        return fail("unterminated array");
      }
      if (input_[position_] == ',') {
        ++position_;
        skip_whitespace();
        continue;
      }
      if (input_[position_] == ']') {
        ++position_;
        return true;
      }
      return fail("expected array separator");
    }
  }

  bool parse_object(json_value& out, std::size_t depth) {
    ++position_;
    out.type = json_value::kind::object;
    skip_whitespace();
    if (position_ < input_.size() && input_[position_] == '}') {
      ++position_;
      return true;
    }
    while (true) {
      if (position_ >= input_.size() || input_[position_] != '"') {
        return fail("expected object key");
      }
      std::string key;
      if (!parse_string(key)) {
        return false;
      }
      skip_whitespace();
      if (position_ >= input_.size() || input_[position_] != ':') {
        return fail("expected ':' after object key");
      }
      ++position_;
      skip_whitespace();
      json_value value;
      if (!parse_value(value, depth + 1U)) {
        return false;
      }
      out.keys.push_back(std::move(key));
      out.values.push_back(std::move(value));
      skip_whitespace();
      if (position_ >= input_.size()) {
        return fail("unterminated object");
      }
      if (input_[position_] == ',') {
        ++position_;
        skip_whitespace();
        continue;
      }
      if (input_[position_] == '}') {
        ++position_;
        return true;
      }
      return fail("expected object separator");
    }
  }

  std::string_view input_;
  std::size_t position_ = 0;
  std::string error_{};
};

struct parsed_provenance {
  std::string kind{};
  std::uint32_t site_id = 0;
  std::string detail{};
};

struct parsed_entry {
  std::uint64_t sequence = 0;
  std::uint32_t thread_id = 0;
  std::uint32_t site_id = 0;
  core::code code_id = core::code::text_offset_out_of_range;
  std::size_t index = core::no_value;
  std::size_t offset = core::no_value;
  std::size_t length = core::no_value;
  std::size_t limit = core::no_value;
  std::string file{};
  std::string function{};
  std::string path{};
  std::string detail{};
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::vector<parsed_provenance> provenance{};
};

class report_validator {
 public:
  inspect_result run(std::string_view input) {
    json_value root;
    std::string parse_error;
    if (!json_parser{input}.parse(root, parse_error)) {
      return std::unexpected(inspect_error{
          inspect_error_kind::invalid_json,
          std::string{"invalid JSON: "} + parse_error});
    }
    if (!validate_report(root)) {
      return std::unexpected(error_);
    }
    return render();
  }

 private:
  bool fail(std::string_view message) {
    error_ = inspect_error{inspect_error_kind::invalid_schema,
                           std::string{"invalid report: "} +
                               std::string{message}};
    return false;
  }

  static constexpr std::string_view top_level_fields[] = {
      "schema", "mode", "input_size", "error_count", "dropped_count",
      "errors"};
  static constexpr std::string_view entry_fields[] = {
      "sequence",     "thread_id", "site_id", "category", "code",
      "name",         "index",     "offset",  "length",   "limit",
      "file",         "line",      "column",  "function", "path",
      "detail",       "provenance"};
  static constexpr std::string_view provenance_fields[] = {"kind", "site_id",
                                                            "detail"};

  bool validate_members(const json_value& object,
                        std::span<const std::string_view> expected,
                        std::string_view context) {
    if (object.type != json_value::kind::object) {
      return fail(std::string{context} + " must be an object");
    }
    if (object.keys.size() != expected.size() ||
        object.keys.size() != object.values.size()) {
      return fail(std::string{context} + " has unexpected field set");
    }
    for (const std::string& member_key : object.keys) {
      const bool known = std::find(expected.begin(), expected.end(),
                                   std::string_view{member_key}) !=
                         expected.end();
      if (!known) {
        return fail(std::string{context} + " has an unknown field");
      }
    }
    for (const std::string_view key : expected) {
      std::size_t matches = 0;
      for (const std::string& member_key : object.keys) {
        if (member_key == key) {
          ++matches;
        }
      }
      if (matches != 1U) {
        return fail(std::string{context} + " is missing or has duplicate " +
                    std::string{key});
      }
    }
    return true;
  }

  const json_value* member(const json_value& object,
                           std::string_view key) const noexcept {
    for (std::size_t index = 0; index < object.keys.size(); ++index) {
      if (object.keys[index] == key) {
        return &object.values[index];
      }
    }
    return nullptr;
  }

  bool read_string(const json_value& value, std::string_view context,
                   std::string& out) {
    if (value.type != json_value::kind::string) {
      return fail(std::string{context} + " must be a string");
    }
    out = value.scalar;
    return true;
  }

  bool parse_uint(std::string_view token, std::uint64_t& out) const noexcept {
    if (token.empty()) {
      return false;
    }
    std::uint64_t value = 0;
    for (const char character : token) {
      if (character < '0' || character > '9') {
        return false;
      }
      const std::uint64_t digit =
          static_cast<std::uint64_t>(character - '0');
      if (value > (std::numeric_limits<std::uint64_t>::max() - digit) /
                      10U) {
        return false;
      }
      value = value * 10U + digit;
    }
    out = value;
    return true;
  }

  bool read_u64(const json_value& value, std::string_view context,
                std::uint64_t& out) {
    if (value.type != json_value::kind::number ||
        !parse_uint(value.scalar, out)) {
      return fail(std::string{context} +
                  " must be an unsigned 64-bit integer");
    }
    return true;
  }

  bool read_u32(const json_value& value, std::string_view context,
                std::uint32_t& out) {
    std::uint64_t parsed = 0;
    if (!read_u64(value, context, parsed) ||
        parsed > std::numeric_limits<std::uint32_t>::max()) {
      return fail(std::string{context} +
                  " must be an unsigned 32-bit integer");
    }
    out = static_cast<std::uint32_t>(parsed);
    return true;
  }

  bool read_optional_size(const json_value& value, std::string_view context,
                          std::size_t& out) {
    if (value.type == json_value::kind::null_value) {
      out = core::no_value;
      return true;
    }
    std::uint64_t parsed = 0;
    if (!read_u64(value, context, parsed) || parsed >= core::no_value) {
      return fail(std::string{context} +
                  " must be null or an unsigned size value");
    }
    out = static_cast<std::size_t>(parsed);
    return true;
  }

  bool read_optional_string(const json_value& value,
                            std::string_view context, std::string& out) {
    if (value.type == json_value::kind::null_value) {
      out.clear();
      return true;
    }
    if (!read_string(value, context, out)) {
      return false;
    }
    if (out.empty()) {
      return fail(std::string{context} + " must be null or non-empty");
    }
    return true;
  }

  bool read_optional_u32(const json_value& value, std::string_view context,
                         std::uint32_t& out) {
    if (value.type == json_value::kind::null_value) {
      out = 0U;
      return true;
    }
    if (!read_u32(value, context, out) || out == 0U) {
      return fail(std::string{context} +
                  " must be null or a positive 32-bit integer");
    }
    return true;
  }

  bool validate_entry(const json_value& value, parsed_entry& entry) {
    if (!validate_members(value, entry_fields, "error entry")) {
      return false;
    }
    if (!read_u64(*member(value, "sequence"), "error sequence",
                  entry.sequence) ||
        !read_u32(*member(value, "thread_id"), "error thread_id",
                  entry.thread_id) ||
        !read_u32(*member(value, "site_id"), "error site_id",
                  entry.site_id)) {
      return false;
    }
    std::string category_text;
    if (!read_string(*member(value, "category"), "error category",
                     category_text)) {
      return false;
    }
    std::uint32_t numeric_code = 0;
    if (!read_u32(*member(value, "code"), "error code", numeric_code)) {
      return false;
    }
    if (numeric_code >
        std::numeric_limits<std::uint16_t>::max()) {
      return fail("error code is outside the diagnostic range");
    }
    const auto parsed_code = static_cast<core::code>(numeric_code);
    const std::string_view code_text = core::code_name(parsed_code);
    if (code_text == "unknown") {
      return fail("error code is unknown");
    }
    entry.code_id = parsed_code;
    std::string name_text;
    if (!read_string(*member(value, "name"), "error name", name_text)) {
      return false;
    }
    if (category_text != core::category_name(core::category_of(parsed_code))) {
      return fail("error category does not match the diagnostic code");
    }
    if (name_text != code_text) {
      return fail("error name does not match the diagnostic code");
    }
    if (!read_optional_size(*member(value, "index"), "error index",
                            entry.index) ||
        !read_optional_size(*member(value, "offset"), "error offset",
                            entry.offset) ||
        !read_optional_size(*member(value, "length"), "error length",
                            entry.length) ||
        !read_optional_size(*member(value, "limit"), "error limit",
                            entry.limit)) {
      return false;
    }
    if (!read_optional_string(*member(value, "file"), "error file",
                              entry.file) ||
        !read_optional_u32(*member(value, "line"), "error line",
                           entry.line) ||
        !read_optional_u32(*member(value, "column"), "error column",
                           entry.column) ||
        !read_optional_string(*member(value, "function"), "error function",
                              entry.function) ||
        !read_optional_string(*member(value, "path"), "error path",
                              entry.path) ||
        !read_string(*member(value, "detail"), "error detail",
                     entry.detail)) {
      return false;
    }
    const json_value& provenance = *member(value, "provenance");
    if (provenance.type == json_value::kind::null_value) {
      return true;
    }
    if (provenance.type != json_value::kind::array ||
        provenance.items.empty()) {
      return fail("error provenance must be null or a non-empty array");
    }
    entry.provenance.reserve(provenance.items.size());
    for (const json_value& item : provenance.items) {
      if (!validate_members(item, provenance_fields, "provenance entry")) {
        return false;
      }
      parsed_provenance record;
      if (!read_string(*member(item, "kind"), "provenance kind",
                       record.kind) ||
          !read_u32(*member(item, "site_id"), "provenance site_id",
                    record.site_id) ||
          !read_string(*member(item, "detail"), "provenance detail",
                       record.detail)) {
        return false;
      }
      entry.provenance.push_back(std::move(record));
    }
    return true;
  }

  bool validate_report(const json_value& root) {
    if (!validate_members(root, top_level_fields, "report")) {
      return false;
    }
    std::string schema_text;
    if (!read_string(*member(root, "schema"), "report schema",
                     schema_text)) {
      return false;
    }
    if (schema_text != report_schema) {
      return fail("unsupported report schema");
    }
    std::string mode_text;
    if (!read_string(*member(root, "mode"), "report mode", mode_text)) {
      return false;
    }
    const std::optional<runtime::mode> parsed_mode =
        runtime::parse_mode(mode_text);
    if (!parsed_mode.has_value()) {
      return fail("report mode is unknown");
    }
    mode_ = mode_text;
    if (!read_optional_size(*member(root, "input_size"), "report input_size",
                            input_size_)) {
      return false;
    }
    std::uint64_t error_count = 0;
    if (!read_u64(*member(root, "error_count"), "report error_count",
                  error_count) ||
        !read_u64(*member(root, "dropped_count"), "report dropped_count",
                  dropped_count_)) {
      return false;
    }
    const json_value& errors = *member(root, "errors");
    if (errors.type != json_value::kind::array) {
      return fail("report errors must be an array");
    }
    if (error_count != errors.items.size()) {
      return fail("report error_count does not match errors length");
    }
    entries_.reserve(errors.items.size());
    for (const json_value& item : errors.items) {
      parsed_entry entry;
      if (!validate_entry(item, entry)) {
        return false;
      }
      entries_.push_back(std::move(entry));
    }
    std::map<std::uint32_t, std::vector<std::uint64_t>> sequences;
    for (const parsed_entry& entry : entries_) {
      sequences[entry.thread_id].push_back(entry.sequence);
    }
    for (auto& [thread_id, values] : sequences) {
      static_cast<void>(thread_id);
      std::sort(values.begin(), values.end());
      for (std::size_t index = 0; index < values.size(); ++index) {
        if (values[index] != index) {
          return fail("per-thread error sequences are not contiguous");
        }
      }
    }
    std::sort(entries_.begin(), entries_.end(),
              [](const parsed_entry& left, const parsed_entry& right) {
                if (left.thread_id != right.thread_id) {
                  return left.thread_id < right.thread_id;
                }
                return left.sequence < right.sequence;
              });
    core::report_builder builder{entries_.size()};
    for (const parsed_entry& entry : entries_) {
      core::diagnostic diagnostic{entry.code_id};
      diagnostic.index = entry.index;
      diagnostic.offset = entry.offset;
      diagnostic.length = entry.length;
      diagnostic.limit = entry.limit;
      diagnostic.detail = entry.detail;
      diagnostic.path = entry.path;
      std::vector<core::provenance_entry> provenance;
      provenance.reserve(entry.provenance.size());
      for (const parsed_provenance& item : entry.provenance) {
        provenance.push_back(core::provenance_entry{
            item.kind, item.site_id, item.detail});
      }
      diagnostic.provenance = provenance;
      core::site_location location{entry.file, entry.line, entry.column,
                                   entry.function};
      builder.add(entry.site_id, diagnostic, location, entry.thread_id);
    }
    if (builder.entries().size() != entries_.size()) {
      return fail("report contains duplicate error entries");
    }
    return true;
  }

  std::string render() const {
    std::string out;
    out += "{\"schema\":\"";
    out += report_schema;
    out += "\",\"mode\":";
    core::append_json_string(out, mode_);
    out += ",\"input_size\":";
    if (input_size_ == core::no_value) {
      out += "null";
    } else {
      out += std::to_string(input_size_);
    }
    out += ",\"error_count\":";
    out += std::to_string(entries_.size());
    out += ",\"dropped_count\":";
    out += std::to_string(dropped_count_);
    out += ",\"errors\":[";
    bool first = true;
    for (const parsed_entry& entry : entries_) {
      if (!first) {
        out.push_back(',');
      }
      first = false;
      core::report_entry rendered;
      rendered.sequence = entry.sequence;
      rendered.thread_id = entry.thread_id;
      rendered.site_id = entry.site_id;
      rendered.error.code_id = entry.code_id;
      rendered.error.index = entry.index;
      rendered.error.offset = entry.offset;
      rendered.error.length = entry.length;
      rendered.error.limit = entry.limit;
      rendered.file = entry.file;
      rendered.function = entry.function;
      rendered.path = entry.path;
      rendered.detail = entry.detail;
      rendered.line = entry.line;
      rendered.column = entry.column;
      rendered.provenance.reserve(entry.provenance.size());
      for (const parsed_provenance& item : entry.provenance) {
        rendered.provenance.push_back(
            core::owned_provenance{item.kind, item.site_id, item.detail});
      }
      rendered.error.detail = rendered.detail;
      rendered.error.path = rendered.path;
      core::append_report_entry_json(out, rendered);
    }
    out += "]}\n";
    return out;
  }

  inspect_error error_{};
  std::string mode_{};
  std::size_t input_size_ = core::no_value;
  std::uint64_t dropped_count_ = 0;
  std::vector<parsed_entry> entries_{};
};

std::expected<std::string, std::string> render_manifest() {
  if (!runtime::site_manifest_valid()) {
    return std::unexpected(
        std::string{"site manifest failed validation"});
  }
  std::string out;
  out += "{\"schema\":\"";
  out += manifest_schema;
  out += "\",\"sites\":[";
  bool first = true;
  for (const runtime::site_descriptor& site : runtime::site_manifest()) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    out += "{\"site_id\":";
    out += std::to_string(site.site_id);
    out += ",\"site_key\":";
    out += std::to_string(site.site_key);
    out += ",\"file\":";
    core::append_json_string(out, site.file);
    out += ",\"line\":";
    out += std::to_string(site.line);
    out += ",\"column\":";
    out += std::to_string(site.column);
    out += ",\"function\":";
    core::append_json_string(out, site.function);
    out += ",\"check_class\":";
    core::append_json_string(out, site.check_class);
    out += ",\"proof_status\":";
    core::append_json_string(out, site.proof_status);
    out += ",\"proof_rule\":";
    if (site.proof_rule.empty()) {
      out += "null";
    } else {
      core::append_json_string(out, site.proof_rule);
    }
    out += ",\"witness_class\":";
    core::append_json_string(out, site.witness_class);
    out.push_back('}');
  }
  out += "]}\n";
  return out;
}

bool read_file(std::string_view path, std::string& out) {
  if (path.find('\0') != std::string_view::npos) {
    return false;
  }
  try {
    const std::filesystem::path file_path{std::string{path}};
    std::error_code status_error;
    const std::filesystem::file_status status =
        std::filesystem::status(file_path, status_error);
    if (status_error || !std::filesystem::is_regular_file(status)) {
      return false;
    }
    const std::uintmax_t bounded_size =
        std::filesystem::file_size(file_path, status_error);
    if (status_error || bounded_size > max_report_file_bytes) {
      return false;
    }
    std::ifstream stream{std::string{path}, std::ios::binary};
    if (!stream) {
      return false;
    }
    stream.seekg(0, std::ios::end);
    const std::streamoff size = stream.tellg();
    if (size < 0 ||
        static_cast<std::uintmax_t>(size) > max_report_file_bytes) {
      return false;
    }
    stream.seekg(0, std::ios::beg);
    out.resize(static_cast<std::size_t>(size));
    if (size > 0) {
      stream.read(out.data(), size);
      if (!stream) {
        return false;
      }
    }
    return true;
  } catch (...) {
    out.clear();
    return false;
  }
}

struct subcommand_arguments {
  bool dry_run = false;
  bool has_mode = false;
  bool has_options = false;
  std::string mode_text{};
  std::string options_text{};
  std::vector<std::string_view> command{};
};

inline bool parse_subcommand_arguments(
    std::span<const std::string_view> args, bool allow_options,
    subcommand_arguments& parsed, std::string& error) {
  for (std::size_t check = 1U; check < args.size(); ++check) {
    if (args[check].find('\0') != std::string_view::npos) {
      error = "argument contains NUL byte";
      return false;
    }
  }
  std::size_t index = 1U;
  bool command_separator = false;
  while (index < args.size()) {
    const std::string_view argument = args[index];
    if (argument == "--") {
      command_separator = true;
      ++index;
      break;
    }
    if (argument == "--dry-run") {
      parsed.dry_run = true;
      ++index;
      continue;
    }
    if (argument == "--mode" || argument.starts_with("--mode=")) {
      if (parsed.has_mode) {
        error = "mode specified more than once";
        return false;
      }
      parsed.has_mode = true;
      if (argument == "--mode") {
        if (index + 1U >= args.size()) {
          error = "mode requires a value";
          return false;
        }
        parsed.mode_text.assign(args[index + 1U]);
        index += 2U;
      } else {
        parsed.mode_text.assign(argument.substr(7U));
        ++index;
      }
      if (!runtime::parse_mode(parsed.mode_text).has_value()) {
        error = "mode must be fast, full, fuzz, or ci";
        return false;
      }
      continue;
    }
    if (allow_options &&
        (argument == "--options" || argument.starts_with("--options="))) {
      if (parsed.has_options) {
        error = "options specified more than once";
        return false;
      }
      parsed.has_options = true;
      if (argument == "--options") {
        if (index + 1U >= args.size()) {
          error = "options requires a value";
          return false;
        }
        parsed.options_text.assign(args[index + 1U]);
        index += 2U;
      } else {
        parsed.options_text.assign(argument.substr(10U));
        ++index;
      }
      continue;
    }
    error = "unknown argument: ";
    error += argument;
    return false;
  }
  if (!command_separator || index >= args.size()) {
    error = "missing command after --";
    return false;
  }
  parsed.command.assign(args.begin() + static_cast<std::ptrdiff_t>(index),
                        args.end());
  return true;
}

inline bool is_shell_safe(char character) noexcept {
  const bool letter = (character >= 'a' && character <= 'z') ||
                      (character >= 'A' && character <= 'Z');
  const bool digit = character >= '0' && character <= '9';
  switch (character) {
    case '_':
    case '@':
    case '%':
    case '+':
    case ',':
    case '-':
    case '.':
    case '/':
    case ':':
    case '=':
      return true;
    default:
      return letter || digit;
  }
}

inline void append_shell_quoted(std::string& out, std::string_view value) {
  bool safe = !value.empty();
  for (const char character : value) {
    if (!is_shell_safe(character)) {
      safe = false;
      break;
    }
  }
  if (safe) {
    out += value;
    return;
  }
  out.push_back('\'');
  for (const char character : value) {
    if (character == '\'') {
      out += "'\\''";
    } else {
      out.push_back(character);
    }
  }
  out.push_back('\'');
}

inline void render_command_line(std::span<const std::string> command,
                                std::string& out) {
  for (std::size_t index = 0; index < command.size(); ++index) {
    if (index != 0U) {
      out.push_back(' ');
    }
    append_shell_quoted(out, command[index]);
  }
  out.push_back('\n');
}

inline std::string build_mode_flag(const std::string& selected_mode) {
  std::string flag = "-DREFLECTSAN_DEFAULT_MODE=\"";
  if (selected_mode.empty()) {
    flag += runtime::mode_name(runtime::build_default_mode());
  } else {
    flag += selected_mode;
  }
  flag.push_back('"');
  return flag;
}

inline std::vector<std::string> build_compile_command(
    const subcommand_arguments& parsed) {
  std::vector<std::string> command;
  command.reserve(parsed.command.size() + 3U);
  command.emplace_back(parsed.command[0]);
  command.emplace_back("-DREFLECTSAN_ENABLED=1");
  command.emplace_back("-DREFLECTSAN_WITNESS=1");
  command.push_back(build_mode_flag(parsed.mode_text));
  for (std::size_t index = 1U; index < parsed.command.size(); ++index) {
    command.emplace_back(parsed.command[index]);
  }
  return command;
}

inline bool compose_run_options(const subcommand_arguments& parsed,
                                std::string& options, std::string& error) {
  if (!parsed.mode_text.empty()) {
    options = "mode=" + parsed.mode_text;
  }
  if (!parsed.options_text.empty()) {
    if (!options.empty()) {
      options.push_back(',');
    }
    options += parsed.options_text;
  }
  if (options.empty()) {
    return true;
  }
  const auto resolved = runtime::parse_runtime_options(options);
  if (!resolved) {
    error = runtime::config_error_name(resolved.error().code_id);
    error += ": ";
    error += resolved.error().key;
    error += ": ";
    error += resolved.error().detail;
    return false;
  }
  return true;
}

// Returns the child exit code, or -1 with error set when the process cannot
// be started or waited for.
inline int execute_command(const std::vector<std::string>& command,
                           const std::string& options, bool set_options,
                           std::string& error) {
#if defined(__unix__) || defined(__APPLE__)
  std::vector<char*> arguments;
  arguments.reserve(command.size() + 1U);
  for (const std::string& argument : command) {
    arguments.push_back(const_cast<char*>(argument.c_str()));
  }
  arguments.push_back(nullptr);
  std::string previous_options;
  bool had_previous_options = false;
  if (set_options) {
    const char* previous = std::getenv("REFLECTSAN_OPTIONS");
    if (previous != nullptr) {
      had_previous_options = true;
      previous_options = previous;
    }
    if (setenv("REFLECTSAN_OPTIONS", options.c_str(), 1) != 0) {
      error = std::strerror(errno);
      return -1;
    }
  }
  pid_t child = 0;
  const int spawn_status = posix_spawnp(
      &child, command[0].c_str(), nullptr, nullptr, arguments.data(),
      environ);
  if (set_options) {
    if (had_previous_options) {
      static_cast<void>(
          setenv("REFLECTSAN_OPTIONS", previous_options.c_str(), 1));
    } else {
      static_cast<void>(unsetenv("REFLECTSAN_OPTIONS"));
    }
  }
  if (spawn_status != 0) {
    error = std::strerror(spawn_status);
    return -1;
  }
  int status = 0;
  for (;;) {
    const pid_t waited = waitpid(child, &status, 0);
    if (waited < 0) {
      if (errno == EINTR) {
        continue;
      }
      error = std::strerror(errno);
      return -1;
    }
    break;
  }
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  if (WIFSIGNALED(status)) {
    return 128 + WTERMSIG(status);
  }
  error = "process terminated without an exit status";
  return -1;
#else
  static_cast<void>(command);
  static_cast<void>(options);
  static_cast<void>(set_options);
  error = "process execution is unavailable on this platform";
  return -1;
#endif
}

inline int run_compile_command(std::span<const std::string_view> args,
                               std::string& out, std::string& err) {
  subcommand_arguments parsed;
  std::string problem;
  if (!parse_subcommand_arguments(args, false, parsed, problem)) {
    err += "reflectsan compile: ";
    err += problem;
    err.push_back('\n');
    return 3;
  }
  const std::vector<std::string> command = build_compile_command(parsed);
  if (parsed.dry_run) {
    render_command_line(command, out);
    return 0;
  }
  std::string execute_error;
  const int status = execute_command(command, {}, false, execute_error);
  if (status < 0) {
    err += "reflectsan compile: cannot execute ";
    err += command[0];
    err += ": ";
    err += execute_error;
    err.push_back('\n');
    return 3;
  }
  return status;
}

inline int run_run_command(std::span<const std::string_view> args,
                           std::string& out, std::string& err) {
  subcommand_arguments parsed;
  std::string problem;
  if (!parse_subcommand_arguments(args, true, parsed, problem)) {
    err += "reflectsan run: ";
    err += problem;
    err.push_back('\n');
    return 3;
  }
  std::string options;
  if (!compose_run_options(parsed, options, problem)) {
    err += "reflectsan run: ";
    err += problem;
    err.push_back('\n');
    return 3;
  }
  std::vector<std::string> command;
  command.reserve(parsed.command.size());
  for (const std::string_view argument : parsed.command) {
    command.emplace_back(argument);
  }
  if (parsed.dry_run) {
    if (!options.empty()) {
      out += "REFLECTSAN_OPTIONS=";
      append_shell_quoted(out, options);
      out.push_back(' ');
    }
    render_command_line(command, out);
    return 0;
  }
  std::string execute_error;
  const int status =
      execute_command(command, options, !options.empty(), execute_error);
  if (status < 0) {
    err += "reflectsan run: cannot execute ";
    err += command[0];
    err += ": ";
    err += execute_error;
    err.push_back('\n');
    return 3;
  }
  return status;
}

inline int run_replay_command(std::span<const std::string_view> args,
                              std::string& out, std::string& err) {
  const auto fail = [&](std::string_view message) {
    err += "reflectsan replay: ";
    err += message;
    err.push_back('\n');
    return 3;
  };
  std::string mode_text;
  std::string options_text;
  std::string input_path;
  std::string report_path;
  bool has_mode = false;
  bool has_options = false;
  bool has_input = false;
  bool has_report = false;
  const auto parse_flag = [&](std::string_view argument,
                              std::string_view name, bool& seen,
                              std::string& field, std::string& problem,
                              std::size_t& index) -> bool {
    bool matched = argument == name;
    std::string_view value;
    if (!matched && argument.size() > name.size() &&
        argument.starts_with(name) && argument[name.size()] == '=') {
      matched = true;
      value = argument.substr(name.size() + 1U);
    }
    if (!matched) {
      return false;
    }
    if (seen) {
      problem = std::string{name.substr(2U)} + " specified more than once";
      return true;
    }
    seen = true;
    if (argument == name) {
      if (index + 1U >= args.size()) {
        problem = std::string{name.substr(2U)} + " requires a value";
        return true;
      }
      field.assign(args[++index]);
      return true;
    }
    if (value.empty()) {
      problem = std::string{name.substr(2U)} + " requires a value";
      return true;
    }
    field.assign(value);
    return true;
  };
  for (std::size_t index = 1U; index < args.size(); ++index) {
    const std::string_view argument = args[index];
    std::string problem;
    if (parse_flag(argument, "--mode", has_mode, mode_text, problem, index) ||
        parse_flag(argument, "--options", has_options, options_text, problem,
                   index) ||
        parse_flag(argument, "--input", has_input, input_path, problem,
                   index) ||
        parse_flag(argument, "--report", has_report, report_path, problem,
                   index)) {
      if (!problem.empty()) {
        return fail(problem);
      }
      continue;
    }
    return fail(std::string{"unknown argument: "} + std::string{argument});
  }
  if (!has_mode) {
    return fail("missing --mode");
  }
  if (!has_options) {
    return fail("missing --options");
  }
  if (!has_input) {
    return fail("missing --input");
  }
  if (!has_report) {
    return fail("missing --report");
  }
  if (!runtime::parse_mode(mode_text).has_value()) {
    return fail("mode must be fast, full, fuzz, or ci");
  }
  std::string normalized_options = options_text;
  for (char& character : normalized_options) {
    if (character == ';') {
      character = ',';
    }
  }
  normalized_options += ",artifact_dir=.";
  const auto parsed_options =
      runtime::parse_runtime_options(normalized_options);
  if (!parsed_options) {
    std::string problem{runtime::config_error_name(
        parsed_options.error().code_id)};
    problem += ": ";
    problem += parsed_options.error().key;
    problem += ": ";
    problem += parsed_options.error().detail;
    return fail(problem);
  }
  if (runtime::mode_name(parsed_options->selected_mode) != mode_text) {
    return fail("mode does not match --options");
  }
  std::string input_bytes;
  if (!read_file(input_path, input_bytes)) {
    return fail("cannot read input file");
  }
  std::string report_bytes;
  if (!read_file(report_path, report_bytes)) {
    return fail("cannot read report file");
  }
  static_cast<void>(input_bytes);
  const auto report = report_validator{}.run(report_bytes);
  if (!report.has_value()) {
    err += "reflectsan replay: ";
    err += report.error().message;
    err.push_back('\n');
    return 2;
  }
  out += *report;
  return 0;
}

}  // namespace detail

// Validates and canonicalizes a reflectsan.report.v1 JSON document.
inline inspect_result inspect_report(std::string_view input) {
  return detail::report_validator{}.run(input);
}

// Deterministic sorted site and proof table for a build.
inline std::expected<std::string, std::string> render_manifest_json() {
  return detail::render_manifest();
}

// Writes CLI output to the supplied streams. Reports stdout failure as exit
// status 3 while leaving stderr failures from changing the returned status.
inline int write_cli_output(std::ostream& out_stream, std::ostream& err_stream,
                            std::string_view out, std::string_view err,
                            int status) {
  bool stdout_failed = false;
  if (!out.empty()) {
    out_stream.write(out.data(), static_cast<std::streamsize>(out.size()));
    out_stream.flush();
    stdout_failed = !out_stream;
  }
  if (!err.empty()) {
    err_stream.write(err.data(), static_cast<std::streamsize>(err.size()));
    err_stream.flush();
  }
  return stdout_failed ? 3 : status;
}

// Dispatches CLI arguments. input_text supplies stdin content for inspect -.
inline int run_cli(std::span<const std::string_view> args,
                   std::string_view input_text, std::string& out,
                   std::string& err) {
  if (args.empty()) {
    err += usage_text;
    return 3;
  }
  if (args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
    if (args.size() != 1U) {
      err += usage_text;
      return 3;
    }
    out += usage_text;
    return 0;
  }
  if (args[0] == "compile") {
    return detail::run_compile_command(args, out, err);
  }
  if (args[0] == "run") {
    return detail::run_run_command(args, out, err);
  }
  if (args[0] == "replay") {
    return detail::run_replay_command(args, out, err);
  }
  if (args[0] == "manifest") {
    if (args.size() != 1U) {
      err += usage_text;
      return 3;
    }
    const auto manifest = render_manifest_json();
    if (!manifest.has_value()) {
      err += "reflectsan manifest: ";
      err += manifest.error();
      err.push_back('\n');
      return 3;
    }
    out += *manifest;
    return 0;
  }
  if (args[0] == "inspect") {
    if (args.size() != 2U) {
      err += usage_text;
      return 3;
    }
    std::string content;
    if (args[1] == "-") {
      content.assign(input_text);
    } else if (args[1].find('\0') != std::string_view::npos ||
               !detail::read_file(args[1], content)) {
      err += "reflectsan inspect: cannot read report file\n";
      return 3;
    }
    const auto report = inspect_report(content);
    if (!report.has_value()) {
      err += "reflectsan inspect: ";
      err += report.error().message;
      err.push_back('\n');
      return 2;
    }
    out += *report;
    return 0;
  }
  err += usage_text;
  return 3;
}

}  // namespace reflect::sanitize::tool
