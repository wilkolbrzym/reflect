// Head-to-head Glaze v9.1.0 benchmark-suite comparison.
//
// Workload inputs and shapes are adapted from the Glaze v9.1.0 benchmark
// suite (see ATTRIBUTION.md). Both libraries execute the same workloads on
// identical input bytes through one shared timing harness.

#include "../bench_common.hpp"

#include <glaze/beve.hpp>
#include <glaze/core/context.hpp>
#include <glaze/json.hpp>
#include <glaze/util/parse.hpp>
#include <glaze/util/zmij.hpp>

#include <algorithm>
#include <cerrno>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <optional>
#include <random>
#include <string>
#include <string_view>
#include <system_error>
#include <time.h>
#include <utility>
#include <vector>

#if defined(__linux__)
#include <sched.h>
#endif

import reflect;

namespace {

struct escape_opts : glz::opts {
  bool escape_control_characters = true;
};

constexpr std::uint64_t kHashSeed = 1469598103934665603ULL;

void hash_u64(std::uint64_t& hash, std::uint64_t value) {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFULL;
    hash *= 1099511628211ULL;
  }
}

void hash_tag(std::uint64_t& hash, std::uint8_t tag) {
  hash ^= tag;
  hash *= 1099511628211ULL;
}

void hash_bytes(std::uint64_t& hash, std::string_view bytes) {
  hash_u64(hash, static_cast<std::uint64_t>(bytes.size()));
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
}

void hash_double(std::uint64_t& hash, double value) {
  const double normalized = value == 0.0 ? 0.0 : value;
  std::uint64_t bits = 0;
  std::memcpy(&bits, &normalized, sizeof(bits));
  hash_u64(hash, bits);
}

void hash_lookup_bool(std::uint64_t& hash, bool value) {
  hash_tag(hash, 1);
  hash_tag(hash, value ? 1 : 0);
}
void hash_lookup_number(std::uint64_t& hash, double value) {
  hash_tag(hash, 2);
  hash_double(hash, value);
}
void hash_lookup_int(std::uint64_t& hash, std::int64_t value) {
  hash_lookup_number(hash, static_cast<double>(value));
}
void hash_lookup_string(std::uint64_t& hash, std::string_view value) {
  hash_tag(hash, 3);
  hash_bytes(hash, value);
}

bool hash_reflect_value(const reflect::engine::value& value,
                        std::uint64_t& hash) {
  using reflect::engine::kind;
  switch (value.type()) {
    case kind::null_value:
      hash_tag(hash, 0);
      return true;
    case kind::boolean:
      hash_tag(hash, 1);
      hash_tag(hash, value.as_bool() ? 1 : 0);
      return true;
    case kind::integer:
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value.as_int64()));
      return true;
    case kind::floating:
      hash_tag(hash, 2);
      hash_double(hash, value.as_double());
      return true;
    case kind::string:
      hash_tag(hash, 3);
      hash_bytes(hash, value.as_string());
      return true;
    case kind::array: {
      hash_tag(hash, 4);
      hash_u64(hash, static_cast<std::uint64_t>(value.size()));
      for (std::size_t i = 0; i < value.size(); ++i) {
        if (!hash_reflect_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
    case kind::object: {
      hash_tag(hash, 5);
      hash_u64(hash, static_cast<std::uint64_t>(value.size()));
      for (std::size_t i = 0; i < value.size(); ++i) {
        hash_bytes(hash, value.key_at(i));
        if (!hash_reflect_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
  }
  return false;
}

bool hash_glaze_value(const glz::generic& value, std::uint64_t& hash) {
  if (value.holds<std::nullptr_t>()) {
    hash_tag(hash, 0);
    return true;
  }
  if (const auto* flag = value.get_if<bool>()) {
    hash_tag(hash, 1);
    hash_tag(hash, *flag ? 1 : 0);
    return true;
  }
  if (const auto* number = value.get_if<double>()) {
    hash_tag(hash, 2);
    hash_double(hash, *number);
    return true;
  }
  if (const auto* text = value.get_if<std::string>()) {
    hash_tag(hash, 3);
    hash_bytes(hash, *text);
    return true;
  }
  if (const auto* array = value.get_if<glz::generic::array_t>()) {
    hash_tag(hash, 4);
    hash_u64(hash, static_cast<std::uint64_t>(array->size()));
    for (const auto& child : *array) {
      if (!hash_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  if (const auto* object = value.get_if<glz::generic::object_t>()) {
    hash_tag(hash, 5);
    hash_u64(hash, static_cast<std::uint64_t>(object->size()));
    for (const auto& [key, child] : *object) {
      hash_bytes(hash, key);
      if (!hash_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

std::uint64_t glaze_dom_marker(const glz::generic& value) {
  return std::visit(
      [](const auto& item) -> std::uint64_t {
        using T = std::decay_t<decltype(item)>;
        if constexpr (std::is_same_v<T, std::nullptr_t>) {
          return 0;
        } else if constexpr (std::is_same_v<T, bool>) {
          return item ? 1U : 0U;
        } else if constexpr (std::is_same_v<T, double>) {
          return static_cast<std::uint64_t>(item);
        } else if constexpr (std::is_same_v<T, std::string>) {
          return static_cast<std::uint64_t>(item.size());
        } else {
          return static_cast<std::uint64_t>(item.size());
        }
      },
      value.data);
}

std::uint64_t reflect_dom_marker(const reflect::engine::value& value) {
  using reflect::engine::kind;
  switch (value.type()) {
    case kind::null_value:
      return 0;
    case kind::boolean:
      return value.as_bool() ? 1U : 0U;
    case kind::integer:
      return static_cast<std::uint64_t>(value.as_int64());
    case kind::floating:
      return static_cast<std::uint64_t>(value.as_double());
    case kind::string:
      return static_cast<std::uint64_t>(value.as_string().size());
    case kind::array:
    case kind::object:
      return static_cast<std::uint64_t>(value.size());
  }
  return 0;
}

inline void do_not_optimize(const void* pointer) {
  asm volatile("" : : "r"(pointer) : "memory");
}

bool verify_dom_equivalence(const std::string& input) {
  glz::generic glaze_value{};
  if (glz::read_json(glaze_value, input)) {
    return false;
  }
  auto reflect_document = reflect::json::parse(input);
  if (!reflect_document) {
    return false;
  }
  std::uint64_t glaze_hash = kHashSeed;
  std::uint64_t reflect_hash = kHashSeed;
  if (!hash_glaze_value(glaze_value, glaze_hash)) {
    return false;
  }
  if (!hash_reflect_value(reflect_document->root(), reflect_hash)) {
    return false;
  }
  return glaze_hash == reflect_hash;
}

std::optional<std::uint64_t> semantic_json_hash(std::string_view text,
                                                bool validate_utf8) {
  reflect::json::parse_options options;
  options.validate_utf8 = validate_utf8;
  auto document = reflect::json::parse(text, options);
  if (!document) {
    return std::nullopt;
  }
  std::uint64_t hash = kHashSeed;
  if (!hash_reflect_value(document->root(), hash)) {
    return std::nullopt;
  }
  return hash;
}

bool semantic_outputs_equal(std::string_view left, std::string_view right) {
  if (left == right) {
    return true;
  }
  std::optional<std::uint64_t> left_hash = semantic_json_hash(left, true);
  if (!left_hash) {
    left_hash = semantic_json_hash(left, false);
  }
  std::optional<std::uint64_t> right_hash = semantic_json_hash(right, true);
  if (!right_hash) {
    right_hash = semantic_json_hash(right, false);
  }
  return left_hash && right_hash && *left_hash == *right_hash;
}

int hex_digit_value(char value) {
  if (value >= '0' && value <= '9') {
    return value - '0';
  }
  if (value >= 'a' && value <= 'f') {
    return value - 'a' + 10;
  }
  if (value >= 'A' && value <= 'F') {
    return value - 'A' + 10;
  }
  return -1;
}

// Decode a JSON string output leniently: both libraries emit valid JSON for
// quotes/backslashes and Glaze's default writer leaves some control bytes raw.
bool decode_string_output(std::string_view output, std::string& decoded) {
  decoded.clear();
  if (output.size() < 2 || output.front() != '"' || output.back() != '"') {
    return false;
  }
  std::size_t i = 1;
  const std::size_t end = output.size() - 1;
  while (i < end) {
    const char current = output[i++];
    if (current != '\\') {
      decoded.push_back(current);
      continue;
    }
    if (i >= end) {
      return false;
    }
    const char escaped = output[i++];
    switch (escaped) {
      case '"':
      case '\\':
      case '/':
        decoded.push_back(escaped);
        break;
      case 'b':
        decoded.push_back('\b');
        break;
      case 'f':
        decoded.push_back('\f');
        break;
      case 'n':
        decoded.push_back('\n');
        break;
      case 'r':
        decoded.push_back('\r');
        break;
      case 't':
        decoded.push_back('\t');
        break;
      case 'u': {
        if (i + 4 > end) {
          return false;
        }
        unsigned code_point = 0;
        for (int digit = 0; digit < 4; ++digit) {
          const int value = hex_digit_value(output[i + static_cast<std::size_t>(digit)]);
          if (value < 0) {
            return false;
          }
          code_point = (code_point << 4) | static_cast<unsigned>(value);
        }
        i += 4;
        if (code_point <= 0x7FU) {
          decoded.push_back(static_cast<char>(code_point));
        } else if (code_point <= 0x7FFU) {
          decoded.push_back(static_cast<char>(0xC0U | (code_point >> 6)));
          decoded.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
        } else {
          decoded.push_back(static_cast<char>(0xE0U | (code_point >> 12)));
          decoded.push_back(
              static_cast<char>(0x80U | ((code_point >> 6) & 0x3FU)));
          decoded.push_back(static_cast<char>(0x80U | (code_point & 0x3FU)));
        }
        break;
      }
      default:
        return false;
    }
  }
  return true;
}

bool verify_string_write(std::string_view input, std::string_view output) {
  std::string decoded;
  return decode_string_output(output, decoded) && decoded == input;
}

bool verify_generic_write(const glz::generic& glaze_value,
                          const reflect::json::document& reflect_document) {
  std::string glaze_out;
  if (glz::write_json(glaze_value, glaze_out)) {
    return false;
  }
  const std::string reflect_out = reflect::json::stringify(reflect_document);
  return semantic_outputs_equal(glaze_out, reflect_out);
}

bool verify_generic_roundtrip(const std::string& input) {
  glz::generic glaze_value{};
  if (glz::read_json(glaze_value, input)) {
    return false;
  }
  auto reflect_document = reflect::json::parse(input);
  if (!reflect_document) {
    return false;
  }
  return verify_generic_write(glaze_value, *reflect_document);
}

std::uint64_t hash_beve_bytes(std::string_view bytes) {
  std::uint64_t hash = kHashSeed;
  hash_bytes(hash, bytes);
  return hash;
}

std::uint64_t glaze_beve_parse_hash(std::string_view input) {
  glz::generic value{};
  if (glz::read_beve(value, input)) {
    std::abort();
  }
  std::uint64_t hash = kHashSeed;
  if (!hash_glaze_value(value, hash)) {
    std::abort();
  }
  return hash;
}

std::uint64_t reflect_beve_parse_hash(std::string_view input) {
  auto document = reflect::beve::parser::parse(input);
  if (!document) {
    std::abort();
  }
  std::uint64_t hash = kHashSeed;
  if (!hash_reflect_value(document->root(), hash)) {
    std::abort();
  }
  return hash;
}

std::uint64_t glaze_beve_write_hash(const glz::generic& value) {
  std::string output;
  if (glz::write_beve(value, output)) {
    std::abort();
  }
  do_not_optimize(output.data());
  return hash_beve_bytes(output);
}

std::uint64_t reflect_beve_write_hash(
    const reflect::engine::document& document) {
  const std::string output =
      reflect::beve::serializer::stringify(document);
  do_not_optimize(output.data());
  return hash_beve_bytes(output);
}

std::uint64_t glaze_beve_roundtrip_hash(std::string_view input) {
  glz::generic value{};
  if (glz::read_beve(value, input)) {
    std::abort();
  }
  std::string output;
  if (glz::write_beve(value, output)) {
    std::abort();
  }
  do_not_optimize(output.data());
  return hash_beve_bytes(output);
}

std::uint64_t reflect_beve_roundtrip_hash(std::string_view input) {
  auto document = reflect::beve::parser::parse(input);
  if (!document) {
    std::abort();
  }
  const std::string output =
      reflect::beve::serializer::stringify(*document);
  do_not_optimize(output.data());
  return hash_beve_bytes(output);
}

bool verify_beve_parse(std::string_view input) {
  glz::generic value{};
  if (glz::read_beve(value, input)) {
    return false;
  }
  auto document = reflect::beve::parser::parse(input);
  if (!document) {
    return false;
  }
  std::uint64_t glaze_hash = kHashSeed;
  std::uint64_t reflect_hash = kHashSeed;
  if (!hash_glaze_value(value, glaze_hash) ||
      !hash_reflect_value(document->root(), reflect_hash)) {
    return false;
  }
  if (glaze_hash != reflect_hash) {
    return false;
  }
  std::string glaze_output;
  if (glz::write_beve(value, glaze_output)) {
    return false;
  }
  const std::string reflect_output =
      reflect::beve::serializer::stringify(*document);
  return glaze_output == reflect_output;
}

bool verify_beve_write(const glz::generic& value,
                       const reflect::engine::document& document) {
  std::string glaze_output;
  if (glz::write_beve(value, glaze_output)) {
    return false;
  }
  const std::string reflect_output =
      reflect::beve::serializer::stringify(document);
  return glaze_output == reflect_output;
}

bool verify_beve_roundtrip(std::string_view input) {
  glz::generic value{};
  if (glz::read_beve(value, input)) {
    return false;
  }
  std::string glaze_output;
  if (glz::write_beve(value, glaze_output)) {
    return false;
  }
  auto document = reflect::beve::parser::parse(input);
  if (!document) {
    return false;
  }
  const std::string reflect_output =
      reflect::beve::serializer::stringify(*document);
  return glaze_output == reflect_output &&
         verify_beve_parse(input);
}

std::string generate_users_json(std::size_t count) {
  std::string json = R"({"users":[)";
  for (std::size_t i = 0; i < count; ++i) {
    if (i > 0) {
      json += ",";
    }
    json += R"({"id":)";
    json += std::to_string(i);
    json += R"(,"name":"User )";
    json += std::to_string(i);
    json += R"(","email":"user)";
    json += std::to_string(i);
    json += R"(@test.com","age":)";
    json += std::to_string(20 + (i % 50));
    json += R"(,"active":)";
    json += (i % 2 == 0) ? "true" : "false";
    json += R"(,"score":)";
    json += std::to_string(i * 10);
    json += "}";
  }
  json += R"(],"count":)";
  json += std::to_string(count);
  json += "}";
  return json;
}

std::string generate_prettified_users(std::size_t count) {
  std::string json = "{\n  \"users\": [\n";
  for (std::size_t i = 0; i < count; ++i) {
    if (i > 0) {
      json += ",\n";
    }
    json += "    { \"id\": ";
    json += std::to_string(i);
    json += ", \"name\": \"User ";
    json += std::to_string(i);
    json += "\", \"email\": \"user";
    json += std::to_string(i);
    json += "@test.com\", \"age\": ";
    json += std::to_string(20 + (i % 50));
    json += ", \"active\": ";
    json += (i % 2 == 0) ? "true" : "false";
    json += ", \"score\": ";
    json += std::to_string(i * 10);
    json += " }";
  }
  json += "\n  ],\n  \"count\": ";
  json += std::to_string(count);
  json += "\n}\n";
  return json;
}

std::string generate_ascii(std::size_t length, std::uint64_t seed = 42) {
  std::mt19937 rng(static_cast<std::uint32_t>(seed));
  std::uniform_int_distribution<int> dist('a', 'z');
  std::string text;
  text.reserve(length);
  for (std::size_t i = 0; i < length; ++i) {
    text += static_cast<char>(dist(rng));
  }
  return text;
}

std::string generate_escaped(std::size_t length, std::uint64_t seed = 42) {
  std::mt19937 rng(static_cast<std::uint32_t>(seed));
  std::uniform_int_distribution<int> dist(0, 99);
  std::string text;
  text.reserve(length);
  for (std::size_t i = 0; i < length; ++i) {
    const int roll = dist(rng);
    if (roll < 5) {
      text += '"';
    } else if (roll < 10) {
      text += '\\';
    } else if (roll < 13) {
      text += '\n';
    } else if (roll < 15) {
      text += '\t';
    } else {
      text += static_cast<char>('a' + (roll % 26));
    }
  }
  return text;
}

std::string generate_utf8(std::size_t approx_length, std::uint64_t seed = 42) {
  std::mt19937 rng(static_cast<std::uint32_t>(seed));
  std::uniform_int_distribution<int> dist(0, 3);
  std::string text;
  text.reserve(approx_length * 2);
  while (text.size() < approx_length) {
    switch (dist(rng)) {
      case 0:
        text += static_cast<char>('a' + (rng() % 26));
        break;
      case 1:
        text += static_cast<char>(0xC0 | (rng() % 32));
        text += static_cast<char>(0x80 | (rng() % 64));
        break;
      case 2:
        text += static_cast<char>(0xE0 | (rng() % 16));
        text += static_cast<char>(0x80 | (rng() % 64));
        text += static_cast<char>(0x80 | (rng() % 64));
        break;
      default:
        text += static_cast<char>(0xF0 | (rng() % 8));
        text += static_cast<char>(0x80 | (rng() % 64));
        text += static_cast<char>(0x80 | (rng() % 64));
        text += static_cast<char>(0x80 | (rng() % 64));
        break;
    }
  }
  return text;
}

std::string generate_high_bytes(std::size_t length, std::uint64_t seed = 42) {
  std::mt19937 rng(static_cast<std::uint32_t>(seed));
  std::uniform_int_distribution<int> dist(0x80, 0xFF);
  std::string text;
  text.reserve(length);
  for (std::size_t i = 0; i < length; ++i) {
    text += static_cast<char>(dist(rng));
  }
  return text;
}

std::string generate_all_control_chars() {
  std::string block;
  for (int i = 0; i < 32; ++i) {
    block += static_cast<char>(i);
  }
  std::string result;
  for (int i = 0; i < 16; ++i) {
    result += block;
  }
  return result;
}

std::string generate_boundary_0x1f(std::size_t length) {
  std::string text(length, 'x');
  for (std::size_t i = 0; i < length; i += 7) {
    text[i] = 0x1F;
  }
  return text;
}

std::string generate_boundary_alternating(std::size_t length) {
  std::string text;
  text.reserve(length);
  for (std::size_t i = 0; i < length; ++i) {
    text += (i % 2 == 0) ? char(0x1F) : char(0x20);
  }
  return text;
}

std::vector<float> generate_random_floats(std::size_t count,
                                          std::uint32_t seed = 12345) {
  std::mt19937 rng(seed);
  std::uniform_int_distribution<std::uint32_t> dist;
  std::vector<float> result;
  result.reserve(count);
  while (result.size() < count) {
    const std::uint32_t bits = dist(rng);
    float value = 0.0F;
    std::memcpy(&value, &bits, sizeof(value));
    if (!std::isnan(value) && !std::isinf(value)) {
      result.push_back(value);
    }
  }
  return result;
}

std::vector<double> generate_random_doubles(std::size_t count,
                                            std::uint64_t seed = 12345) {
  std::mt19937_64 rng(seed);
  std::uniform_int_distribution<std::uint64_t> dist;
  std::vector<double> result;
  result.reserve(count);
  while (result.size() < count) {
    const std::uint64_t bits = dist(rng);
    double value = 0.0;
    std::memcpy(&value, &bits, sizeof(value));
    if (!std::isnan(value) && !std::isinf(value)) {
      result.push_back(value);
    }
  }
  return result;
}

template <class T>
std::vector<std::string> serialize_values(const std::vector<T>& values) {
  std::vector<std::string> result;
  result.reserve(values.size());
  char buffer[64];
  for (const T value : values) {
    const char* const end = glz::to_chars(buffer, value);
    result.emplace_back(buffer, static_cast<std::size_t>(end - buffer));
  }
  return result;
}

template <class T>
bool verify_float_roundtrip(const std::vector<T>& values) {
  std::string output;
  output.reserve(64);
  for (const T value : values) {
    output.clear();
    if (glz::write_json(value, output)) {
      return false;
    }
    T parsed = T{};
    const auto* const begin = output.data();
    const auto* const end = begin + output.size();
    const std::from_chars_result result = std::from_chars(begin, end, parsed);
    if (result.ec != std::errc{} || result.ptr != end ||
        !(parsed == value)) {
      return false;
    }
    output.clear();
    reflect::json::stringify_to(output, value);
    parsed = T{};
    const auto* const rbegin = output.data();
    const auto* const rend = rbegin + output.size();
    const std::from_chars_result rresult =
        std::from_chars(rbegin, rend, parsed);
    if (rresult.ec != std::errc{} || rresult.ptr != rend ||
        !(parsed == value)) {
      return false;
    }
  }
  return true;
}

template <class T>
std::uint64_t glaze_format_values(const std::vector<T>& values) {
  std::string output;
  output.reserve(64);
  std::uint64_t total = 0;
  std::uint64_t sink = 0;
  for (const T value : values) {
    output.clear();
    if (glz::write_json(value, output)) {
      std::abort();
    }
    total += static_cast<std::uint64_t>(output.size());
    if (!output.empty()) {
      sink += static_cast<unsigned char>(output.front());
    }
  }
  do_not_optimize(&sink);
  return total;
}

template <class T>
std::uint64_t reflect_format_values(const std::vector<T>& values) {
  std::string output;
  output.reserve(64);
  std::uint64_t total = 0;
  std::uint64_t sink = 0;
  for (const T value : values) {
    output.clear();
    reflect::json::stringify_to(output, value);
    total += static_cast<std::uint64_t>(output.size());
    if (!output.empty()) {
      sink += static_cast<unsigned char>(output.front());
    }
  }
  do_not_optimize(&sink);
  return total;
}

template <class T>
std::uint64_t glaze_parse_scalars(const std::vector<std::string>& texts) {
  std::uint64_t hash = kHashSeed;
  for (const std::string& text : texts) {
    T value = T{};
    if (glz::read_json(value, text)) {
      std::abort();
    }
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(T));
    hash_u64(hash, bits);
  }
  return hash;
}

template <class T>
std::uint64_t reflect_parse_scalars(const std::vector<std::string>& texts) {
  std::uint64_t hash = kHashSeed;
  for (const std::string& text : texts) {
    auto parsed = reflect::json::parse<T>(text);
    if (!parsed) {
      std::abort();
    }
    const T value = *parsed;
    std::uint64_t bits = 0;
    std::memcpy(&bits, &value, sizeof(T));
    hash_u64(hash, bits);
  }
  return hash;
}

template <class T>
bool verify_scalar_parse(const std::vector<T>& expected,
                         const std::vector<std::string>& texts) {
  for (std::size_t i = 0; i < texts.size(); ++i) {
    T glaze_value = T{};
    if (glz::read_json(glaze_value, texts[i]) || !(glaze_value == expected[i])) {
      return false;
    }
    auto reflect_value = reflect::json::parse<T>(texts[i]);
    if (!reflect_value || !(*reflect_value == expected[i])) {
      return false;
    }
  }
  return true;
}

struct timing_stats {
  double median_wall_ns = 0.0;
  double median_cpu_ns = 0.0;
  double median_wall_mib = 0.0;
  std::uint64_t checksum = 0;
  bool stable = true;
};

double median_of(std::vector<double> values) {
  if (values.empty()) {
    return 0.0;
  }
  std::sort(values.begin(), values.end());
  const std::size_t count = values.size();
  if (count % 2 == 0) {
    return (values[count / 2 - 1] + values[count / 2]) * 0.5;
  }
  return values[count / 2];
}

template <class Fn>
timing_stats measure(Fn&& fn, std::size_t bytes_per_op, int iterations,
                     int warmup, int rounds) {
  volatile std::uint64_t sink = 0;
  std::uint64_t first_checksum = 0;
  bool have_checksum = false;
  bool stable = true;
  std::vector<double> wall_samples;
  std::vector<double> cpu_samples;
  wall_samples.reserve(static_cast<std::size_t>(iterations) *
                       static_cast<std::size_t>(rounds));
  cpu_samples.reserve(static_cast<std::size_t>(iterations) *
                      static_cast<std::size_t>(rounds));

  for (int round = 0; round < rounds; ++round) {
    for (int i = 0; i < warmup; ++i) {
      sink = sink ^ fn();
    }
    for (int i = 0; i < iterations; ++i) {
      timespec cpu_start{};
      timespec cpu_end{};
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu_start);
      const auto wall_start = std::chrono::steady_clock::now();
      const std::uint64_t value = fn();
      const auto wall_end = std::chrono::steady_clock::now();
      clock_gettime(CLOCK_THREAD_CPUTIME_ID, &cpu_end);
      sink = sink ^ value;
      if (!have_checksum) {
        first_checksum = value;
        have_checksum = true;
      } else if (value != first_checksum) {
        stable = false;
      }
      const double wall_ns =
          std::chrono::duration<double, std::nano>(wall_end - wall_start)
              .count();
      const double cpu_ns =
          static_cast<double>(cpu_end.tv_sec - cpu_start.tv_sec) * 1e9 +
          static_cast<double>(cpu_end.tv_nsec - cpu_start.tv_nsec);
      wall_samples.push_back(wall_ns);
      cpu_samples.push_back(cpu_ns);
    }
  }

  timing_stats stats;
  stats.median_wall_ns = median_of(wall_samples);
  stats.median_cpu_ns = median_of(cpu_samples);
  if (stats.median_wall_ns > 0.0) {
    const double mib = static_cast<double>(bytes_per_op) / (1024.0 * 1024.0);
    stats.median_wall_mib = mib * 1e9 / stats.median_wall_ns;
  }
  stats.checksum = first_checksum;
  stats.stable = stable;
  return stats;
}

struct pair_case {
  std::string name;
  std::string category;
  std::size_t glaze_bytes = 0;
  std::size_t reflect_bytes = 0;
  std::function<std::uint64_t()> glaze;
  std::function<std::uint64_t()> reflect;
  std::function<bool()> verify;
};

std::string pin_current_thread() {
#if defined(__linux__)
  const int cpu = sched_getcpu();
  if (cpu >= 0) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(static_cast<std::size_t>(cpu), &set);
    if (sched_setaffinity(0, sizeof(set), &set) == 0) {
      return "CPU " + std::to_string(cpu);
    }
  }
#endif
  return "unavailable";
}

void print_row(const pair_case& item, const char* library,
               const timing_stats& stats, std::size_t bytes, bool verified) {
  std::printf("| %s | %s | %s | %zu | %.2f | %.1f | %.1f | %llu | %s | %s |\n",
              item.name.c_str(), item.category.c_str(), library, bytes,
              stats.median_wall_mib, stats.median_wall_ns,
              stats.median_cpu_ns,
              static_cast<unsigned long long>(stats.checksum),
              stats.stable ? "yes" : "no", verified ? "yes" : "no");
}

void run_pair(const pair_case& item, int iterations, int warmup, int rounds,
              bool& all_ok) {
  const timing_stats glaze_stats =
      measure(item.glaze, item.glaze_bytes, iterations, warmup, rounds);
  const timing_stats reflect_stats =
      measure(item.reflect, item.reflect_bytes, iterations, warmup, rounds);
  bool verified = false;
  if (item.verify) {
    verified = item.verify();
  } else {
    verified = item.glaze() == item.reflect();
  }
  if (!verified) {
    std::fprintf(stderr, "verification failed: %s\n", item.name.c_str());
    all_ok = false;
  }
  if (!glaze_stats.stable || !reflect_stats.stable) {
    std::fprintf(stderr, "unstable checksum: %s (glaze=%s reflect=%s)\n",
                 item.name.c_str(), glaze_stats.stable ? "yes" : "no",
                 reflect_stats.stable ? "yes" : "no");
    all_ok = false;
  }
  print_row(item, "glaze 9.1.0", glaze_stats, item.glaze_bytes, verified);
  print_row(item, "reflect", reflect_stats, item.reflect_bytes, verified);
}

struct skip_case {
  std::string name;
  std::string buffer;
  std::string pattern;
  bool single = false;
};

std::string build_repeated(const std::string& whitespace, char delimiter,
                           std::size_t count) {
  std::string buffer;
  const std::size_t token_size = whitespace.size() + 1;
  buffer.reserve(token_size * count);
  for (std::size_t i = 0; i < count; ++i) {
    buffer += whitespace;
    buffer += delimiter;
  }
  return buffer;
}

std::vector<skip_case> build_skip_cases() {
  constexpr std::size_t kCount = 500000;
  std::vector<skip_case> cases;

  {
    std::string ws = "\n";
    ws.append(8, ' ');
    cases.push_back({"skip_ws_indent_8sp", build_repeated(ws, '{', kCount),
                     ws, false});
  }
  {
    std::string ws = "\n";
    ws.append(4, ' ');
    cases.push_back({"skip_ws_indent_4sp", build_repeated(ws, '{', kCount),
                     ws, false});
  }
  {
    const std::string ws_a = "\n  ";
    const std::string ws_b = "\n    ";
    std::string buffer;
    buffer.reserve((ws_a.size() + 1 + ws_b.size() + 1) * (kCount / 2));
    for (std::size_t i = 0; i < kCount / 2; ++i) {
      buffer += ws_a;
      buffer += '{';
      buffer += ws_b;
      buffer += '{';
    }
    cases.push_back(
        {"skip_ws_alternating_2_4sp", std::move(buffer), ws_a, false});
  }
  {
    const std::string primary = "\n    ";
    const std::string deeper = "\n      ";
    const std::string shallow = "\n  ";
    std::string buffer;
    buffer.reserve(kCount * 6);
    for (std::size_t i = 0; i < kCount; ++i) {
      const std::size_t mod = i % 10;
      if (mod < 8) {
        buffer += primary;
      } else if (mod < 9) {
        buffer += deeper;
      } else {
        buffer += shallow;
      }
      buffer += '{';
    }
    cases.push_back(
        {"skip_ws_realistic_80_10_10", std::move(buffer), primary, false});
  }
  {
    std::string buffer(4096, ' ');
    buffer += 'x';
    const std::string pattern(8, ' ');
    cases.push_back(
        {"skip_ws_contiguous_4096", std::move(buffer), pattern, true});
  }
  return cases;
}

std::string build_exact_payload(std::string_view prefix,
                                std::string_view repeated,
                                std::string_view suffix,
                                std::size_t target_size) {
  std::string out;
  out.reserve(target_size);
  out.append(prefix.data(), prefix.size());
  while (out.size() + repeated.size() + suffix.size() <= target_size) {
    out.append(repeated.data(), repeated.size());
  }
  static constexpr std::string_view ascii_pad =
      "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 .,:;_-";
  while (out.size() + suffix.size() < target_size) {
    const std::size_t remaining = target_size - suffix.size() - out.size();
    const std::size_t n = (std::min)(remaining, ascii_pad.size());
    out.append(ascii_pad.data(), n);
  }
  out.append(suffix.data(), suffix.size());
  return out;
}

struct utf8_case {
  std::string name;
  std::string payload;
  std::size_t repetitions = 1;
};

std::size_t repetitions_per_run(std::size_t payload_size) {
  if (payload_size < 256) {
    return 256;
  }
  if (payload_size < 1024) {
    return 64;
  }
  if (payload_size < 4 * 1024) {
    return 16;
  }
  return 1;
}

std::vector<utf8_case> build_utf8_cases() {
  std::vector<utf8_case> cases;
  auto add = [&cases](std::string name, std::string payload) {
    const std::size_t repeats = repetitions_per_run(payload.size());
    cases.push_back({std::move(name), std::move(payload), repeats});
  };
  add("utf8_ws_subscribe_124b",
      build_exact_payload(
          R"({"op":"subscribe","channel":"prices:eurusd","last_id":8321,"trace":")",
          "a7c42", R"("})", 124));
  add("utf8_ws_subscribe_ack_126b",
      build_exact_payload(
          R"({"op":"subscribed","channel":"prices:eurusd","server_ts":1718181024123,"cursor":")",
          "42", R"(","compression":"none"})", 126));
  add("utf8_ws_chat_512b",
      build_exact_payload(
          R"({"type":"chat.message","room":"general","user":"mila","text":")",
          "thanks for the update \xF0\x9F\x91\x8D status looks good; next deploy at 14:00 CET. ",
          R"(","mentions":["ops"],"id":"msg-83421"})", 512));
  add("utf8_ws_presence_1k",
      build_exact_payload(
          R"({"type":"presence.snapshot","room":"lobby","members":")",
          "u0001 online idle typing; u0002 away; u0003 online mobile; ",
          R"(","seq":1842203})", 1024));
  add("utf8_ws_edit_4k",
      build_exact_payload(
          R"({"type":"doc.patch","doc":"roadmap","ops_text":")",
          "replace /sections/12/body with caf\xC3\xA9 notes "
          "\xE2\x82\xAC budget marker and editor reaction \xF0\x9F\x93\x9D; ",
          R"(","rev":4892})", 4 * 1024));
  add("utf8_ws_telemetry_16k",
      build_exact_payload(
          R"({"type":"telemetry.batch","source":"edge-ws-17","lines":")",
          "INFO 2026-06-13T18:42:11Z ws route=/v1/stream latency_ms=4 bytes_out=918 status=ok\\n",
          R"(","dropped":0})", 16 * 1024));
  add("utf8_ws_state_64k",
      build_exact_payload(
          R"({"type":"state.snapshot","app":"trading","version":8891,"state":")",
          "EURUSD bid=1.08421 ask=1.08423 qty=125000; BTCUSD bid=67210.5 ask=67211.0 qty=0.42; ",
          R"(","complete":true})", 64 * 1024 + 1));
  add("utf8_ws_history_256k",
      build_exact_payload(
          R"({"type":"chat.history","room":"support","transcript":")",
          "agent: received message \xF0\x9F\x93\xA8; user: "
          "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82 / "
          "\xE4\xB8\x96\xE7\x95\x8C / "
          "\xE3\x81\x93\xE3\x82\x93\xE3\x81\xAB\xE3\x81\xA1\xE3\x81\xAF status ok\\n",
          R"(","page":7})", 256 * 1024));
  return cases;
}

struct named_string {
  std::string name;
  std::string value;
};

std::vector<named_string> build_string_write_cases() {
  std::vector<named_string> cases;
  cases.push_back({"string_write_ascii_64", generate_ascii(64)});
  cases.push_back({"string_write_ascii_1024", generate_ascii(1024)});
  cases.push_back({"string_write_ascii_16384", generate_ascii(16384)});
  cases.push_back({"string_write_escaped_64", generate_escaped(64)});
  cases.push_back({"string_write_escaped_1024", generate_escaped(1024)});
  cases.push_back({"string_write_escaped_16384", generate_escaped(16384)});
  cases.push_back({"string_write_utf8_4096", generate_utf8(4096)});
  cases.push_back({"string_write_high_bytes_4096", generate_high_bytes(4096)});
  cases.push_back({"string_write_controls_512", generate_all_control_chars()});
  cases.push_back(
      {"string_write_boundary_0x1f_1024", generate_boundary_0x1f(1024)});
  cases.push_back(
      {"string_write_alt_0x1f_0x20_1024", generate_boundary_alternating(1024)});
  return cases;
}

}  // namespace

int main(int argc, char** argv) {
  int iterations = 20;
  int warmup = 5;
  int rounds = 3;
  for (int i = 1; i < argc; ++i) {
    const std::string_view arg = argv[i];
    if (arg == "--iterations" && i + 1 < argc) {
      iterations = std::atoi(argv[++i]);
    } else if (arg == "--warmup" && i + 1 < argc) {
      warmup = std::atoi(argv[++i]);
    } else if (arg == "--rounds" && i + 1 < argc) {
      rounds = std::atoi(argv[++i]);
    } else {
      std::fprintf(stderr,
                   "usage: %s [--iterations N] [--warmup N] [--rounds N]\n",
                   argv[0]);
      return 2;
    }
  }
  if (iterations <= 0 || warmup < 0 || rounds <= 0) {
    std::fprintf(stderr, "error: invalid iteration/warmup/round count\n");
    return 2;
  }

  if (!reflect::simd::is_isa_supported(reflect::simd::isa::avx2) ||
      !reflect::simd::set_isa_override(reflect::simd::isa::avx2)) {
    std::fprintf(stderr, "error: AVX2 is required for this run\n");
    return 2;
  }

  // Sanity check that both validators actually reject malformed UTF-8.
  {
    const char invalid[] = {static_cast<char>(0xFF)};
    std::string bad_json = "\"";
    bad_json.push_back(static_cast<char>(0xFF));
    bad_json += "\"";
    if (glz::validate_utf8(invalid, 1) ||
        reflect::json::is_valid(std::string_view{bad_json})) {
      std::fprintf(stderr, "error: UTF-8 validator self-test failed\n");
      return 2;
    }
  }

  const std::string pinned = pin_current_thread();

  // Generic benchmark inputs (Glaze generic_benchmark.cpp).
  const std::string generic_small = R"({
   "id": 12345,
   "name": "Alice Smith",
   "email": "alice@example.com",
   "age": 30,
   "active": true,
   "score": 98.5,
   "role": "admin",
   "verified": false
})";
  const std::string generic_medium = R"({
   "user": {
      "id": 12345,
      "name": "Alice Smith",
      "email": "alice@example.com",
      "age": 30,
      "active": true
   },
   "settings": {
      "theme": "dark",
      "language": "en",
      "notifications": true,
      "timezone": "UTC",
      "currency": "USD"
   },
   "scores": [95, 87, 92, 88, 91],
   "metadata": {
      "created": "2024-01-15",
      "updated": "2024-06-20",
      "version": 3,
      "source": "api",
      "format": "json"
   },
   "tags": ["premium", "verified", "active"]
})";
  const std::string generic_large = generate_users_json(100);

  glz::generic glaze_small{};
  glz::generic glaze_medium{};
  glz::generic glaze_large{};
  if (glz::read_json(glaze_small, generic_small) ||
      glz::read_json(glaze_medium, generic_medium) ||
      glz::read_json(glaze_large, generic_large)) {
    std::fprintf(stderr, "error: Glaze generic setup parse failed\n");
    return 1;
  }
  auto parsed_small = reflect::json::parse(generic_small);
  auto parsed_medium = reflect::json::parse(generic_medium);
  auto parsed_large = reflect::json::parse(generic_large);
  if (!parsed_small || !parsed_medium || !parsed_large) {
    std::fprintf(stderr, "error: Reflect DOM setup parse failed\n");
    return 1;
  }
  reflect::json::document reflect_small = std::move(*parsed_small);
  reflect::json::document reflect_medium = std::move(*parsed_medium);
  reflect::json::document reflect_large = std::move(*parsed_large);

  std::string beve_medium;
  if (glz::write_beve(glaze_medium, beve_medium)) {
    std::fprintf(stderr, "error: Glaze BEVE setup write failed\n");
    return 1;
  }
  auto parsed_beve_medium = reflect::beve::parser::parse(beve_medium);
  if (!parsed_beve_medium) {
    std::fprintf(stderr, "error: Reflect BEVE setup parse failed\n");
    return 1;
  }
  reflect::engine::document reflect_beve_medium =
      std::move(*parsed_beve_medium);

  // Lazy benchmark inputs (Glaze lazy_benchmark.cpp).
  const std::string lazy_small =
      R"({"name":"John Doe","age":30,"active":true,"balance":12345.67})";
  const std::string lazy_nested = R"({
   "user": {
      "id": 12345,
      "profile": {
         "name": "Alice Smith",
         "email": "alice@example.com",
         "verified": true
      },
      "settings": {
         "theme": "dark",
         "notifications": true
      }
   },
   "timestamp": 1699999999
})";
  const std::string lazy_array = R"({
   "items": [
      {"id": 1, "value": 100},
      {"id": 2, "value": 200},
      {"id": 3, "value": 300},
      {"id": 4, "value": 400},
      {"id": 5, "value": 500},
      {"id": 6, "value": 600},
      {"id": 7, "value": 700},
      {"id": 8, "value": 800},
      {"id": 9, "value": 900},
      {"id": 10, "value": 1000}
   ],
   "total": 10
})";
  const std::string lazy_large = generate_users_json(1000);
  const std::string lazy_pretty = generate_prettified_users(1000);

  const std::vector<skip_case> skip_cases = build_skip_cases();
  const std::vector<utf8_case> utf8_cases = build_utf8_cases();
  const std::vector<named_string> string_write_cases =
      build_string_write_cases();
  constexpr std::size_t kFloatCount = 100000;
  const std::vector<float> floats = generate_random_floats(kFloatCount);
  const std::vector<double> doubles = generate_random_doubles(kFloatCount);
  const std::vector<std::string> float_texts = serialize_values(floats);
  const std::vector<std::string> double_texts = serialize_values(doubles);

  std::size_t float_text_bytes = 0;
  std::size_t double_text_bytes = 0;
  for (const std::string& text : float_texts) {
    float_text_bytes += text.size();
  }
  for (const std::string& text : double_texts) {
    double_text_bytes += text.size();
  }
  const std::size_t glaze_float_write_bytes = glaze_format_values(floats);
  const std::size_t reflect_float_write_bytes = reflect_format_values(floats);
  const std::size_t glaze_double_write_bytes = glaze_format_values(doubles);
  const std::size_t reflect_double_write_bytes =
      reflect_format_values(doubles);

  std::vector<pair_case> cases;

  // Generic DOM parse/write/key lookup.
  cases.push_back({"generic_dom_parse_small", "generic",
                   generic_small.size(), generic_small.size(),
                   [&]() -> std::uint64_t {
                     glz::generic value{};
                     if (glz::read_json(value, generic_small)) {
                       std::abort();
                     }
                     return glaze_dom_marker(value);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::parse(generic_small);
                     if (!doc) {
                       std::abort();
                     }
                     return reflect_dom_marker(doc->root());
                   },
                   [&]() { return verify_dom_equivalence(generic_small); }});
  cases.push_back({"generic_dom_parse_medium", "generic",
                   generic_medium.size(), generic_medium.size(),
                   [&]() -> std::uint64_t {
                     glz::generic value{};
                     if (glz::read_json(value, generic_medium)) {
                       std::abort();
                     }
                     return glaze_dom_marker(value);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::parse(generic_medium);
                     if (!doc) {
                       std::abort();
                     }
                     return reflect_dom_marker(doc->root());
                   },
                   [&]() { return verify_dom_equivalence(generic_medium); }});
  cases.push_back({"generic_dom_parse_large", "generic", generic_large.size(),
                   generic_large.size(),
                   [&]() -> std::uint64_t {
                     glz::generic value{};
                     if (glz::read_json(value, generic_large)) {
                       std::abort();
                     }
                     return glaze_dom_marker(value);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::parse(generic_large);
                     if (!doc) {
                       std::abort();
                     }
                     return reflect_dom_marker(doc->root());
                   },
                   [&]() { return verify_dom_equivalence(generic_large); }});

  cases.push_back({"generic_dom_write_small", "generic",
                   generic_small.size(), generic_small.size(),
                   [&]() -> std::uint64_t {
                     std::string out;
                     if (glz::write_json(glaze_small, out)) {
                       std::abort();
                     }
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() -> std::uint64_t {
                     const std::string out =
                         reflect::json::stringify(reflect_small);
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() {
                     return verify_generic_write(glaze_small, reflect_small);
                   }});
  cases.push_back({"generic_dom_write_medium", "generic",
                   generic_medium.size(), generic_medium.size(),
                   [&]() -> std::uint64_t {
                     std::string out;
                     if (glz::write_json(glaze_medium, out)) {
                       std::abort();
                     }
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() -> std::uint64_t {
                     const std::string out =
                         reflect::json::stringify(reflect_medium);
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() {
                     return verify_generic_write(glaze_medium, reflect_medium);
                   }});
  cases.push_back({"generic_key_lookup_small", "generic",
                   generic_small.size(), generic_small.size(),
                   [&]() -> std::uint64_t {
                     const double sum =
                         glaze_small["id"].get<double>() +
                         glaze_small["age"].get<double>() +
                         glaze_small["score"].get<double>() +
                         (glaze_small["active"].get<bool>() ? 1.0 : 0.0);
                     std::uint64_t bits = 0;
                     std::memcpy(&bits, &sum, sizeof(bits));
                     return bits;
                   },
                   [&]() -> std::uint64_t {
                     const auto root = reflect_small.root();
                     const double sum = root["id"].as_double() +
                                        root["age"].as_double() +
                                        root["score"].as_double() +
                                        (root["active"].as_bool() ? 1.0 : 0.0);
                     std::uint64_t bits = 0;
                     std::memcpy(&bits, &sum, sizeof(bits));
                     return bits;
                   },
                   nullptr});
  cases.push_back({"generic_roundtrip_medium", "generic",
                   generic_medium.size(), generic_medium.size(),
                   [&]() -> std::uint64_t {
                     glz::generic value{};
                     if (glz::read_json(value, generic_medium)) {
                       std::abort();
                     }
                     std::string out;
                     if (glz::write_json(value, out)) {
                       std::abort();
                     }
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::parse(generic_medium);
                     if (!doc) {
                       std::abort();
                     }
                     const std::string out = reflect::json::stringify(*doc);
                     do_not_optimize(out.data());
                     return out.size();
                   },
                   [&]() {
                     return verify_generic_roundtrip(generic_medium);
                   }});

  // BEVE parse, write, and roundtrip on Glaze-produced BEVE bytes.
  cases.push_back({"beve_parse_medium", "beve", beve_medium.size(),
                   beve_medium.size(),
                   [&]() { return glaze_beve_parse_hash(beve_medium); },
                   [&]() { return reflect_beve_parse_hash(beve_medium); },
                   [&]() { return verify_beve_parse(beve_medium); }});
  cases.push_back({"beve_stringify_medium", "beve", beve_medium.size(),
                   beve_medium.size(),
                   [&]() { return glaze_beve_write_hash(glaze_medium); },
                   [&]() {
                     return reflect_beve_write_hash(reflect_beve_medium);
                   },
                   [&]() {
                     return verify_beve_write(glaze_medium,
                                              reflect_beve_medium);
                   }});
  cases.push_back({"beve_roundtrip_medium", "beve", beve_medium.size(),
                   beve_medium.size(),
                   [&]() {
                     return glaze_beve_roundtrip_hash(beve_medium);
                   },
                   [&]() {
                     return reflect_beve_roundtrip_hash(beve_medium);
                   },
                   [&]() { return verify_beve_roundtrip(beve_medium); }});

  // Lazy / on-demand workloads.
  cases.push_back({"ondemand_field_small", "lazy", lazy_small.size(),
                   lazy_small.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_small);
                     if (!result) {
                       std::abort();
                     }
                     auto name = (*result)["name"].get<std::string_view>();
                     if (!name) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, *name);
                     return hash;
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_small);
                     if (!doc) {
                       std::abort();
                     }
                     const auto name = doc->root()["name"];
                     if (!name.is_string()) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, name.as_string());
                     return hash;
                   },
                   nullptr});
  cases.push_back({"ondemand_field_nested", "lazy", lazy_nested.size(),
                   lazy_nested.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_nested);
                     if (!result) {
                       std::abort();
                     }
                     auto email =
                         (*result)["user"]["profile"]["email"]
                             .get<std::string_view>();
                     if (!email) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, *email);
                     return hash;
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_nested);
                     if (!doc) {
                       std::abort();
                     }
                     const auto email =
                         doc->root()["user"]["profile"]["email"];
                     if (!email.is_string()) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, email.as_string());
                     return hash;
                   },
                   nullptr});
  cases.push_back({"ondemand_multiple_fields_small", "lazy",
                   lazy_small.size(), lazy_small.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_small);
                     if (!result) {
                       std::abort();
                     }
                     auto& doc = *result;
                     auto name = doc["name"].get<std::string_view>();
                     auto age = doc["age"].get<std::int64_t>();
                     auto active = doc["active"].get<bool>();
                     auto balance = doc["balance"].get<double>();
                     if (!name || !age || !active || !balance) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, *name);
                     hash_lookup_int(hash, *age);
                     hash_lookup_bool(hash, *active);
                     hash_lookup_number(hash, *balance);
                     return hash;
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_small);
                     if (!doc) {
                       std::abort();
                     }
                     const auto root = doc->root();
                     const auto name = root["name"];
                     const auto age = root["age"];
                     const auto active = root["active"];
                     const auto balance = root["balance"];
                     if (!name.is_string() || !age.is_int64() ||
                         !active.is_bool() || !balance.is_number()) {
                       std::abort();
                     }
                     std::uint64_t hash = kHashSeed;
                     hash_lookup_string(hash, name.as_string());
                     hash_lookup_int(hash, age.as_int64());
                     hash_lookup_bool(hash, active.as_bool());
                     hash_lookup_number(hash, balance.as_double());
                     return hash;
                   },
                   nullptr});
  cases.push_back({"ondemand_array_iter_sum", "lazy", lazy_array.size(),
                   lazy_array.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_array);
                     if (!result) {
                       std::abort();
                     }
                     auto items = (*result)["items"];
                     std::int64_t sum = 0;
                     for (auto& item : items) {
                       auto value = item["value"].get<std::int64_t>();
                       if (!value) {
                         std::abort();
                       }
                       sum += *value;
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_array);
                     if (!doc) {
                       std::abort();
                     }
                     std::int64_t sum = 0;
                     for (const auto item : doc->root()["items"].elements()) {
                       if (!item["value"].is_int64()) {
                         std::abort();
                       }
                       sum += item["value"].as_int64();
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   nullptr});
  cases.push_back({"ondemand_large_iter_sum", "lazy", lazy_large.size(),
                   lazy_large.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_large);
                     if (!result) {
                       std::abort();
                     }
                     auto users = (*result)["users"];
                     std::int64_t sum = 0;
                     for (auto& user : users) {
                       auto score = user["score"].get<std::int64_t>();
                       if (!score) {
                         std::abort();
                       }
                       sum += *score;
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_large);
                     if (!doc) {
                       std::abort();
                     }
                     std::int64_t sum = 0;
                     for (const auto user : doc->root()["users"].elements()) {
                       if (!user["score"].is_int64()) {
                         std::abort();
                       }
                       sum += user["score"].as_int64();
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   nullptr});
  cases.push_back({"ondemand_large_random10", "lazy", lazy_large.size(),
                   lazy_large.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_large);
                     if (!result) {
                       std::abort();
                     }
                     auto users = (*result)["users"];
                     std::int64_t sum = 0;
                     for (int i = 0; i < 10; ++i) {
                       auto id = users[static_cast<std::size_t>(i * 100)]["id"]
                                     .get<std::int64_t>();
                       if (!id) {
                         std::abort();
                       }
                       sum += *id;
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_large);
                     if (!doc) {
                       std::abort();
                     }
                     const auto users = doc->root()["users"];
                     std::int64_t sum = 0;
                     for (std::size_t i = 0; i < 10; ++i) {
                       const auto id = users[i * 100]["id"];
                       if (!id.is_int64()) {
                         std::abort();
                       }
                       sum += id.as_int64();
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   nullptr});
  cases.push_back({"ondemand_validate_parse_large", "lazy",
                   lazy_large.size(), lazy_large.size(),
                   [&]() -> std::uint64_t {
                     if (glz::validate_json(lazy_large)) {
                       std::abort();
                     }
                     auto result = glz::lazy_json(lazy_large);
                     if (!result) {
                       std::abort();
                     }
                     return static_cast<std::uint64_t>(
                         (*result)["users"].size());
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_large);
                     if (!doc) {
                       std::abort();
                     }
                     return static_cast<std::uint64_t>(
                         doc->root()["users"].size());
                   },
                   nullptr});
  cases.push_back({"ondemand_large_pretty_iter_sum", "lazy",
                   lazy_pretty.size(), lazy_pretty.size(),
                   [&]() -> std::uint64_t {
                     auto result = glz::lazy_json(lazy_pretty);
                     if (!result) {
                       std::abort();
                     }
                     auto users = (*result)["users"];
                     std::int64_t sum = 0;
                     for (auto& user : users) {
                       auto score = user["score"].get<std::int64_t>();
                       if (!score) {
                         std::abort();
                       }
                       sum += *score;
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   [&]() -> std::uint64_t {
                     auto doc = reflect::json::ondemand::parse(lazy_pretty);
                     if (!doc) {
                       std::abort();
                     }
                     std::int64_t sum = 0;
                     for (const auto user : doc->root()["users"].elements()) {
                       if (!user["score"].is_int64()) {
                         std::abort();
                       }
                       sum += user["score"].as_int64();
                     }
                     return static_cast<std::uint64_t>(sum);
                   },
                   nullptr});

  // Whitespace skipping.
  for (const skip_case& item : skip_cases) {
    cases.push_back(
        {item.name, "skip_ws", item.buffer.size(), item.buffer.size(),
         [&item]() -> std::uint64_t {
           const std::string& buffer = item.buffer;
           const char* it = buffer.data();
           const char* const end = buffer.data() + buffer.size();
           glz::context context{};
           std::uint64_t skipped = 0;
           if (item.single) {
             const char* const before = it;
             if (!item.pattern.empty() &&
                 item.pattern.size() < static_cast<std::size_t>(end - it)) {
               glz::skip_matching_ws(item.pattern.data(), it,
                                     item.pattern.size());
             }
             if (glz::skip_ws<glz::ws_opts{false, false, false}>(context, it,
                                                                 end)) {
               std::abort();
             }
             skipped = static_cast<std::uint64_t>(it - before);
             return skipped;
           }
           while (it < end) {
             const char* const before = it;
             if (!item.pattern.empty() &&
                 item.pattern.size() < static_cast<std::size_t>(end - it)) {
               glz::skip_matching_ws(item.pattern.data(), it,
                                     item.pattern.size());
             }
             if (glz::skip_ws<glz::ws_opts{false, false, false}>(context, it,
                                                                 end)) {
               std::abort();
             }
             skipped += static_cast<std::uint64_t>(it - before);
             if (it < end) {
               ++it;
             }
           }
           return skipped;
         },
         [&item]() -> std::uint64_t {
           const std::string_view buffer{item.buffer};
           if (item.single) {
             return static_cast<std::uint64_t>(
                 reflect::simd::skip_whitespace(buffer, 0));
           }
           std::size_t position = 0;
           std::uint64_t skipped = 0;
           while (position < buffer.size()) {
             const std::size_t next =
                 reflect::simd::skip_whitespace(buffer, position);
             skipped += static_cast<std::uint64_t>(next - position);
             position = next;
             if (position < buffer.size()) {
               ++position;
             }
           }
           return skipped;
         },
         nullptr});
  }

  // UTF-8 validation of the WebSocket payload cases.
  for (const utf8_case& item : utf8_cases) {
    cases.push_back(
        {item.name, "utf8",
         item.payload.size() * item.repetitions,
         item.payload.size() * item.repetitions,
         [&item]() -> std::uint64_t {
           bool valid = true;
           for (std::size_t repeat = 0; repeat < item.repetitions; ++repeat) {
             valid = glz::validate_utf8(item.payload.data(),
                                        item.payload.size()) &&
                     valid;
           }
           return valid ? static_cast<std::uint64_t>(item.repetitions) : 0;
         },
         [&item]() -> std::uint64_t {
           bool valid = true;
           for (std::size_t repeat = 0; repeat < item.repetitions; ++repeat) {
             valid = reflect::json::is_valid(item.payload) && valid;
           }
           return valid ? static_cast<std::uint64_t>(item.repetitions) : 0;
         },
         nullptr});
  }

  // String serialization.
  for (const named_string& item : string_write_cases) {
    cases.push_back(
        {item.name, "string_write", item.value.size(), item.value.size(),
         [&item]() -> std::uint64_t {
           std::string out;
           if (glz::write<escape_opts{}>(item.value, out)) {
             std::abort();
           }
           do_not_optimize(out.data());
           return static_cast<std::uint64_t>(out.size());
         },
         [&item]() -> std::uint64_t {
           const std::string out = reflect::json::stringify(item.value);
           do_not_optimize(out.data());
           return static_cast<std::uint64_t>(out.size());
         },
         [&item]() {
           std::string glaze_out;
           if (glz::write<escape_opts{}>(item.value, glaze_out)) {
             return false;
           }
           const std::string reflect_out =
               reflect::json::stringify(item.value);
           return verify_string_write(item.value, glaze_out) &&
                  verify_string_write(item.value, reflect_out);
         }});
  }

  // Float serialization and number parsing.
  cases.push_back({"float_write_100k", "float_write",
                   glaze_float_write_bytes, reflect_float_write_bytes,
                   [&]() { return glaze_format_values(floats); },
                   [&]() { return reflect_format_values(floats); },
                   [&]() { return verify_float_roundtrip(floats); }});
  cases.push_back({"double_write_100k", "float_write",
                   glaze_double_write_bytes, reflect_double_write_bytes,
                   [&]() { return glaze_format_values(doubles); },
                   [&]() { return reflect_format_values(doubles); },
                   [&]() { return verify_float_roundtrip(doubles); }});
  cases.push_back({"float_parse_scalar_json_100k", "simple_float",
                   float_text_bytes, float_text_bytes,
                   [&]() { return glaze_parse_scalars<float>(float_texts); },
                   [&]() { return reflect_parse_scalars<float>(float_texts); },
                   [&]() { return verify_scalar_parse(floats, float_texts); }});
  cases.push_back({"double_parse_scalar_json_100k", "simple_float",
                   double_text_bytes, double_text_bytes,
                   [&]() { return glaze_parse_scalars<double>(double_texts); },
                   [&]() { return reflect_parse_scalars<double>(double_texts); },
                   [&]() {
                     return verify_scalar_parse(doubles, double_texts);
                   }});

  std::printf("# Glaze benchmark suite comparison\n\n");
  std::printf("- Compiler: %s\n", bench::compiler_info().c_str());
  std::printf("- Build type: %s\n", bench::build_type().c_str());
#ifdef REFLECT_GLAZE_SUITE_FLAGS
  std::printf("- Build flags: %s\n", REFLECT_GLAZE_SUITE_FLAGS);
#endif
#ifdef REFLECT_GLAZE_SUITE_GLAZE_INCLUDE
  std::printf("- Glaze include: %s\n", REFLECT_GLAZE_SUITE_GLAZE_INCLUDE);
#endif
  std::printf("- Reflect ISA: %s\n",
              reflect::simd::isa_name(reflect::simd::active_isa()).data());
  std::printf("- Thread pinning: %s\n", pinned.c_str());
  std::printf(
      "- Timing: steady_clock wall + CLOCK_THREAD_CPUTIME_ID, warmup %d, "
      "iterations %d, rounds %d, median\n\n",
      warmup, iterations, rounds);

  std::printf(
      "| Benchmark | Category | Library | Bytes | Median MiB/s (wall) | "
      "Median ns/op (wall) | Median ns/op (CPU) | Checksum | Stable | "
      "Verified |\n");
  std::printf(
      "| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | --- | --- |\n");

  bool all_ok = true;
  for (const pair_case& item : cases) {
    run_pair(item, iterations, warmup, rounds, all_ok);
  }

  std::printf("\n");
  if (!all_ok) {
    std::printf("RESULT: FAILED (verification or checksum failure)\n");
    return 1;
  }
  std::printf("RESULT: all checks passed\n");
  return 0;
}
