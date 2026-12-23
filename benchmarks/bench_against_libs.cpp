#include "bench_common.hpp"

#include <glaze/glaze.hpp>
#include <simdjson.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;

namespace bench_cmp {

struct record {
  std::int64_t id = 0;
  std::string name;
  bool active = false;
  double score = 0.0;
};

auto reflect_fields(const record&) {
  return std::tuple{
      reflect::engine::field{"id", &record::id},
      reflect::engine::field{"name", &record::name},
      reflect::engine::field{"active", &record::active},
      reflect::engine::field{"score", &record::score},
  };
}

inline void hash_u64(std::uint64_t& hash, std::uint64_t value) {
  for (int shift = 0; shift < 64; shift += 8) {
    hash ^= (value >> shift) & 0xFFU;
    hash *= 1099511628211ULL;
  }
}

inline void hash_tag(std::uint64_t& hash, std::uint8_t tag) {
  hash ^= tag;
  hash *= 1099511628211ULL;
}

inline void hash_bytes(std::uint64_t& hash, std::string_view bytes) {
  hash_u64(hash, bytes.size());
  for (const char value : bytes) {
    hash ^= static_cast<unsigned char>(value);
    hash *= 1099511628211ULL;
  }
}

inline void hash_double(std::uint64_t& hash, double value) {
  const double normalized = value == 0.0 ? 0.0 : value;
  std::uint64_t bits = 0;
  static_assert(sizeof(bits) == sizeof(normalized));
  std::memcpy(&bits, &normalized, sizeof(bits));
  hash_u64(hash, bits);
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
      hash_u64(hash, value.size());
      for (std::size_t i = 0; i < value.size(); ++i) {
        if (!hash_reflect_value(value[i], hash)) {
          return false;
        }
      }
      return true;
    }
    case kind::object: {
      hash_tag(hash, 5);
      hash_u64(hash, value.size());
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

bool hash_simdjson_value(simdjson::dom::element element,
                         std::uint64_t& hash) {
  switch (element.type()) {
    case simdjson::dom::element_type::NULL_VALUE:
      hash_tag(hash, 0);
      return true;
    case simdjson::dom::element_type::BOOL: {
      bool value = false;
      if (element.get_bool().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 1);
      hash_tag(hash, value ? 1 : 0);
      return true;
    }
    case simdjson::dom::element_type::INT64: {
      std::int64_t value = 0;
      if (element.get_int64().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value));
      return true;
    }
    case simdjson::dom::element_type::UINT64: {
      std::uint64_t value = 0;
      if (element.get_uint64().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, static_cast<double>(value));
      return true;
    }
    case simdjson::dom::element_type::DOUBLE: {
      double value = 0.0;
      if (element.get_double().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 2);
      hash_double(hash, value);
      return true;
    }
    case simdjson::dom::element_type::STRING: {
      std::string_view value;
      if (element.get_string().get(value) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 3);
      hash_bytes(hash, value);
      return true;
    }
    case simdjson::dom::element_type::ARRAY: {
      simdjson::dom::array array;
      if (element.get_array().get(array) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 4);
      hash_u64(hash, array.size());
      for (simdjson::dom::element child : array) {
        if (!hash_simdjson_value(child, hash)) {
          return false;
        }
      }
      return true;
    }
    case simdjson::dom::element_type::OBJECT: {
      simdjson::dom::object object;
      if (element.get_object().get(object) != simdjson::SUCCESS) {
        return false;
      }
      hash_tag(hash, 5);
      hash_u64(hash, object.size());
      for (simdjson::dom::key_value_pair field : object) {
        hash_bytes(hash, field.key);
        if (!hash_simdjson_value(field.value, hash)) {
          return false;
        }
      }
      return true;
    }
    default:
      return false;
  }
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
    hash_u64(hash, array->size());
    for (const auto& child : *array) {
      if (!hash_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  if (const auto* object = value.get_if<glz::generic::object_t>()) {
    hash_tag(hash, 5);
    hash_u64(hash, object->size());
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

inline void hash_lookup_null(std::uint64_t& hash) {
  hash_tag(hash, 0);
}

inline void hash_lookup_bool(std::uint64_t& hash, bool value) {
  hash_tag(hash, 1);
  hash_tag(hash, value ? 1 : 0);
}

inline void hash_lookup_number(std::uint64_t& hash, double value) {
  hash_tag(hash, 2);
  hash_double(hash, value);
}

inline void hash_lookup_int(std::uint64_t& hash, std::int64_t value) {
  hash_lookup_number(hash, static_cast<double>(value));
}

inline void hash_lookup_string(std::uint64_t& hash, std::string_view value) {
  hash_tag(hash, 3);
  hash_bytes(hash, value);
}

// On-demand traversal checksum: same scalar tags as the DOM checksum, but
// containers emit explicit start/end tags instead of a pre-counted size so
// single-pass on-demand iterators do not have to scan a container twice.
inline void hash_ondemand_array_start(std::uint64_t& hash) { hash_tag(hash, 4); }
inline void hash_ondemand_array_end(std::uint64_t& hash) { hash_tag(hash, 6); }
inline void hash_ondemand_object_start(std::uint64_t& hash) { hash_tag(hash, 5); }
inline void hash_ondemand_object_end(std::uint64_t& hash) { hash_tag(hash, 7); }

bool hash_reflect_ondemand(const reflect::json::ondemand::value& value,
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
      hash_lookup_int(hash, value.as_int64());
      return true;
    case kind::floating:
      hash_lookup_number(hash, value.as_double());
      return true;
    case kind::string:
      hash_lookup_string(hash, value.as_string());
      return true;
    case kind::array: {
      hash_ondemand_array_start(hash);
      for (const auto child : value.elements()) {
        if (!hash_reflect_ondemand(child, hash)) {
          return false;
        }
      }
      hash_ondemand_array_end(hash);
      return true;
    }
    case kind::object: {
      hash_ondemand_object_start(hash);
      for (const auto member : value.items()) {
        hash_bytes(hash, member.key);
        if (!hash_reflect_ondemand(member.value, hash)) {
          return false;
        }
      }
      hash_ondemand_object_end(hash);
      return true;
    }
  }
  return false;
}

bool hash_simdjson_ondemand(simdjson::ondemand::value value,
                            std::uint64_t& hash) {
  simdjson::ondemand::json_type type;
  if (value.type().get(type) != simdjson::SUCCESS) {
    return false;
  }
  switch (type) {
    case simdjson::ondemand::json_type::null:
      hash_tag(hash, 0);
      return true;
    case simdjson::ondemand::json_type::boolean: {
      bool flag = false;
      if (value.get_bool().get(flag) != simdjson::SUCCESS) {
        return false;
      }
      hash_lookup_bool(hash, flag);
      return true;
    }
    case simdjson::ondemand::json_type::number: {
      simdjson::ondemand::number_type number_kind;
      if (value.get_number_type().get(number_kind) != simdjson::SUCCESS) {
        return false;
      }
      double number = 0.0;
      if (number_kind == simdjson::ondemand::number_type::signed_integer) {
        std::int64_t parsed = 0;
        if (value.get_int64().get(parsed) != simdjson::SUCCESS) {
          return false;
        }
        number = static_cast<double>(parsed);
      } else if (number_kind ==
                 simdjson::ondemand::number_type::unsigned_integer) {
        std::uint64_t parsed = 0;
        if (value.get_uint64().get(parsed) != simdjson::SUCCESS) {
          return false;
        }
        number = static_cast<double>(parsed);
      } else if (number_kind ==
                 simdjson::ondemand::number_type::floating_point_number) {
        if (value.get_double().get(number) != simdjson::SUCCESS) {
          return false;
        }
      } else {
        return false;
      }
      hash_lookup_number(hash, number);
      return true;
    }
    case simdjson::ondemand::json_type::string: {
      std::string_view text;
      if (value.get_string().get(text) != simdjson::SUCCESS) {
        return false;
      }
      hash_lookup_string(hash, text);
      return true;
    }
    case simdjson::ondemand::json_type::array: {
      simdjson::ondemand::array array;
      if (value.get_array().get(array) != simdjson::SUCCESS) {
        return false;
      }
      hash_ondemand_array_start(hash);
      for (auto child : array) {
        simdjson::ondemand::value child_value;
        if (child.get(child_value) != simdjson::SUCCESS) {
          return false;
        }
        if (!hash_simdjson_ondemand(child_value, hash)) {
          return false;
        }
      }
      hash_ondemand_array_end(hash);
      return true;
    }
    case simdjson::ondemand::json_type::object: {
      simdjson::ondemand::object object;
      if (value.get_object().get(object) != simdjson::SUCCESS) {
        return false;
      }
      hash_ondemand_object_start(hash);
      for (auto field : object) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
          return false;
        }
        hash_bytes(hash, key);
        simdjson::ondemand::value child = field.value();
        if (!hash_simdjson_ondemand(child, hash)) {
          return false;
        }
      }
      hash_ondemand_object_end(hash);
      return true;
    }
    default:
      return false;
  }
}

template <class View>
bool hash_glaze_lazy(const View& view, std::uint64_t& hash) {
  if (view.has_error()) {
    return false;
  }
  if (view.is_null()) {
    hash_tag(hash, 0);
    return true;
  }
  if (view.is_boolean()) {
    const auto parsed = view.template get<bool>();
    if (!parsed) {
      return false;
    }
    hash_lookup_bool(hash, *parsed);
    return true;
  }
  if (view.is_number()) {
    const auto parsed = view.template get<double>();
    if (!parsed) {
      return false;
    }
    hash_lookup_number(hash, *parsed);
    return true;
  }
  if (view.is_string()) {
    const auto parsed = view.template get<std::string>();
    if (!parsed) {
      return false;
    }
    hash_lookup_string(hash, *parsed);
    return true;
  }
  if (view.is_array()) {
    hash_ondemand_array_start(hash);
    for (const auto child : view) {
      if (!hash_glaze_lazy(child, hash)) {
        return false;
      }
    }
    hash_ondemand_array_end(hash);
    return true;
  }
  if (view.is_object()) {
    hash_ondemand_object_start(hash);
    for (const auto child : view) {
      hash_bytes(hash, child.key());
      if (!hash_glaze_lazy(child, hash)) {
        return false;
      }
    }
    hash_ondemand_object_end(hash);
    return true;
  }
  return false;
}

inline std::uint64_t hash_output(std::string_view bytes) {
  std::uint64_t hash = 1469598103934665603ULL;
  hash_bytes(hash, bytes);
  return hash;
}

void hash_records(const std::vector<record>& records, std::uint64_t& hash) {
  hash_u64(hash, records.size());
  for (const record& item : records) {
    hash_double(hash, static_cast<double>(item.id));
    hash_bytes(hash, item.name);
    hash_tag(hash, item.active ? 1 : 0);
    hash_double(hash, item.score);
  }
}

constexpr std::uint64_t kHashSeed = 1469598103934665603ULL;

std::optional<std::uint64_t> lookup_reflect_ondemand(
    std::string_view payload_name, std::string_view payload) {
  auto document = reflect::json::ondemand::parse(payload);
  if (!document) {
    return std::nullopt;
  }
  const auto root = document->root();
  if (!root.is_array()) {
    return std::nullopt;
  }
  std::uint64_t hash = kHashSeed;
  std::size_t count = 0;
  for (const auto element : root.elements()) {
    if (!element.is_object()) {
      return std::nullopt;
    }
    if (payload_name == "records") {
      const auto id = element["id"];
      const auto name = element["name"];
      const auto active = element["active"];
      const auto score = element["score"];
      if (!id.is_int64() || !name.is_string() || !active.is_bool() ||
          !score.is_number()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, id.as_int64());
      hash_lookup_string(hash, name.as_string());
      hash_lookup_bool(hash, active.as_bool());
      hash_lookup_number(hash, score.as_double());
    } else if (payload_name == "strings") {
      const auto key = element["key"];
      const auto value = element["value"];
      const auto repeat = element["repeat"];
      if (!key.is_string() || !value.is_string() ||
          !repeat.is_string()) {
        return std::nullopt;
      }
      hash_lookup_string(hash, key.as_string());
      hash_lookup_string(hash, value.as_string());
      hash_lookup_string(hash, repeat.as_string());
    } else if (payload_name == "nested") {
      const auto id = element["id"];
      const auto tags = element["tags"];
      const auto meta = element["meta"];
      if (!id.is_int64() || !tags.is_array() || !meta.is_object()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, id.as_int64());
      for (const auto tag : tags.elements()) {
        if (!tag.is_string()) {
          return std::nullopt;
        }
        hash_lookup_string(hash, tag.as_string());
      }
      const auto active = meta["active"];
      const auto scores = meta["scores"];
      const auto info = meta["info"];
      if (!active.is_bool() || !scores.is_array() || !info.is_object()) {
        return std::nullopt;
      }
      hash_lookup_bool(hash, active.as_bool());
      for (const auto score : scores.elements()) {
        if (!score.is_number()) {
          return std::nullopt;
        }
        hash_lookup_number(hash, score.as_double());
      }
      const auto level = info["level"];
      const auto label = info["label"];
      if (!level.is_int64() || !label.is_string()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, level.as_int64());
      hash_lookup_string(hash, label.as_string());
    } else {
      return std::nullopt;
    }
    ++count;
  }
  hash_u64(hash, count);
  return hash;
}

std::optional<std::uint64_t> lookup_simdjson_ondemand(
    simdjson::ondemand::parser& parser,
    const simdjson::padded_string& padded,
    std::string_view payload_name) {
  try {
    simdjson::ondemand::document document = parser.iterate(padded);
    simdjson::ondemand::array array = document.get_array();
    std::uint64_t hash = kHashSeed;
    std::size_t count = 0;
    for (auto element : array) {
      simdjson::ondemand::object object = element.get_object();
      if (payload_name == "records") {
        const std::int64_t id = object.find_field("id").get_int64();
        const std::string_view name =
            object.find_field("name").get_string();
        const bool active = object.find_field("active").get_bool();
        const double score = object.find_field("score").get_double();
        hash_lookup_int(hash, id);
        hash_lookup_string(hash, name);
        hash_lookup_bool(hash, active);
        hash_lookup_number(hash, score);
      } else if (payload_name == "strings") {
        const std::string_view key =
            object.find_field("key").get_string();
        const std::string_view value =
            object.find_field("value").get_string();
        const std::string_view repeat =
            object.find_field("repeat").get_string();
        hash_lookup_string(hash, key);
        hash_lookup_string(hash, value);
        hash_lookup_string(hash, repeat);
      } else if (payload_name == "nested") {
        const std::int64_t id = object.find_field("id").get_int64();
        hash_lookup_int(hash, id);
        simdjson::ondemand::array tags =
            object.find_field("tags").get_array();
        for (auto tag : tags) {
          const std::string_view text = tag.get_string();
          hash_lookup_string(hash, text);
        }
        simdjson::ondemand::object meta =
            object.find_field("meta").get_object();
        hash_lookup_bool(hash, meta.find_field("active").get_bool());
        simdjson::ondemand::array scores =
            meta.find_field("scores").get_array();
        for (auto score : scores) {
          hash_lookup_number(hash, score.get_double());
        }
        simdjson::ondemand::object info =
            meta.find_field("info").get_object();
        hash_lookup_int(hash, info.find_field("level").get_int64());
        hash_lookup_string(hash,
                           info.find_field("label").get_string());
      } else {
        return std::nullopt;
      }
      ++count;
    }
    hash_u64(hash, count);
    return hash;
  } catch (...) {
    return std::nullopt;
  }
}

std::optional<std::uint64_t> lookup_glaze_lazy(
    std::string_view payload_name, std::string_view payload) {
  auto lazy = glz::lazy_json(payload);
  if (!lazy) {
    return std::nullopt;
  }
  const auto root = lazy->root();
  if (!root.is_array()) {
    return std::nullopt;
  }
  std::uint64_t hash = kHashSeed;
  std::size_t count = 0;
  for (const auto element : root) {
    if (payload_name == "records") {
      const auto id = element["id"].template get<std::int64_t>();
      const auto name = element["name"].template get<std::string>();
      const auto active = element["active"].template get<bool>();
      const auto score = element["score"].template get<double>();
      if (!id || !name || !active || !score) {
        return std::nullopt;
      }
      hash_lookup_int(hash, *id);
      hash_lookup_string(hash, *name);
      hash_lookup_bool(hash, *active);
      hash_lookup_number(hash, *score);
    } else if (payload_name == "strings") {
      const auto key = element["key"].template get<std::string>();
      const auto value = element["value"].template get<std::string>();
      const auto repeat = element["repeat"].template get<std::string>();
      if (!key || !value || !repeat) {
        return std::nullopt;
      }
      hash_lookup_string(hash, *key);
      hash_lookup_string(hash, *value);
      hash_lookup_string(hash, *repeat);
    } else if (payload_name == "nested") {
      const auto id = element["id"].template get<std::int64_t>();
      if (!id) {
        return std::nullopt;
      }
      hash_lookup_int(hash, *id);
      const auto tags = element["tags"];
      if (!tags.is_array()) {
        return std::nullopt;
      }
      for (const auto tag : tags) {
        const auto text = tag.template get<std::string>();
        if (!text) {
          return std::nullopt;
        }
        hash_lookup_string(hash, *text);
      }
      const auto meta = element["meta"];
      if (!meta.is_object()) {
        return std::nullopt;
      }
      const auto active = meta["active"].template get<bool>();
      if (!active) {
        return std::nullopt;
      }
      hash_lookup_bool(hash, *active);
      const auto scores = meta["scores"];
      if (!scores.is_array()) {
        return std::nullopt;
      }
      for (const auto score : scores) {
        const auto number = score.template get<double>();
        if (!number) {
          return std::nullopt;
        }
        hash_lookup_number(hash, *number);
      }
      const auto info = meta["info"];
      if (!info.is_object()) {
        return std::nullopt;
      }
      const auto level = info["level"].template get<std::int64_t>();
      const auto label = info["label"].template get<std::string>();
      if (!level || !label) {
        return std::nullopt;
      }
      hash_lookup_int(hash, *level);
      hash_lookup_string(hash, *label);
    } else {
      return std::nullopt;
    }
    ++count;
  }
  hash_u64(hash, count);
  return hash;
}

struct simdjson_ondemand_state {
  simdjson::dom::parser dom_parser;
  simdjson::ondemand::parser ondemand_parser;
  simdjson::padded_string padded;
  explicit simdjson_ondemand_state(const std::string& payload)
      : padded(payload) {}
};

struct row {
  std::string library;
  std::string mode;
  std::string payload;
  std::size_t bytes = 0;
  bench::timing timing;
};

struct outcome {
  bool ok = false;
  bench::timing timing;
};

template <class Fn>
outcome measure(const bench::options& opts, std::size_t bytes, Fn&& fn) {
  outcome result;
  bool ok = true;
  result.timing = bench::measure(
      [&]() -> std::uint64_t {
        const auto value = fn();
        if (!value) {
          ok = false;
          return 0;
        }
        return *value;
      },
      opts.iterations > 0 ? opts.iterations : 50, opts.warmup, bytes);
  result.ok = ok;
  return result;
}

std::string json_escape(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  for (const char c : text) {
    switch (c) {
      case '"':
        out += "\\\"";
        break;
      case '\\':
        out += "\\\\";
        break;
      case '\n':
        out += "\\n";
        break;
      case '\r':
        out += "\\r";
        break;
      case '\t':
        out += "\\t";
        break;
      default:
        out.push_back(c);
        break;
    }
  }
  return out;
}

bool parse_size_list(std::string_view text, std::vector<std::size_t>& out) {
  if (text.empty()) {
    return false;
  }
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t comma = text.find(',', start);
    const std::size_t end = comma == std::string_view::npos ? text.size() : comma;
    const std::string_view token = text.substr(start, end - start);
    if (token.empty()) {
      return false;
    }
    std::size_t value = 0;
    bool ok = true;
    for (const char c : token) {
      if (c < '0' || c > '9') {
        ok = false;
        break;
      }
      const std::size_t digit = static_cast<std::size_t>(c - '0');
      if (value > (static_cast<std::size_t>(-1) - digit) / 10) {
        ok = false;
        break;
      }
      value = value * 10 + digit;
    }
    if (!ok || value == 0) {
      return false;
    }
    out.push_back(value);
    if (comma == std::string_view::npos) {
      break;
    }
    start = comma + 1;
  }
  return true;
}

}  // namespace bench_cmp

int main(int argc, char** argv) {
  bench::options opts;
  opts.iterations = 50;
  opts.warmup = 5;
  opts.bytes = 262144;
  bool json_output = false;
  std::vector<std::size_t> sizes;
  for (int index = 1; index < argc; ++index) {
    const std::string_view arg{argv[index]};
    if (arg == "--json") {
      json_output = true;
    } else if (arg == "--iterations" && index + 1 < argc) {
      opts.iterations = std::atoi(argv[++index]);
    } else if (arg == "--warmup" && index + 1 < argc) {
      opts.warmup = std::atoi(argv[++index]);
    } else if (arg == "--bytes" && index + 1 < argc) {
      opts.bytes = static_cast<std::size_t>(
          std::strtoull(argv[++index], nullptr, 10));
    } else if (arg == "--sizes" && index + 1 < argc) {
      if (!bench_cmp::parse_size_list(argv[++index], sizes)) {
        std::fprintf(stderr,
                     "error: --sizes requires comma-separated positive integers\n");
        return 1;
      }
    } else if (arg == "--help" || arg == "-h") {
      std::printf(
          "usage: reflect_bench_against_libs [--iterations N] [--warmup N] "
          "[--bytes N] [--sizes N[,N...]] [--json]\n");
      return 0;
    } else {
      std::fprintf(stderr, "unknown argument: %.*s\n",
                   static_cast<int>(arg.size()), arg.data());
      return 1;
    }
  }
  if (sizes.empty()) {
    sizes.push_back(opts.bytes);
  }
  for (std::size_t& size : sizes) {
    if (size < 1024) {
      size = 1024;
    }
  }
  if (opts.iterations < 1) {
    opts.iterations = 1;
  }
  if (opts.warmup < 0) {
    opts.warmup = 0;
  }

  std::printf("Reflect vs Glaze v9.1.0 vs simdjson v5.5.0\n");
  std::printf("Compiler: %s | flags: -O3 -DNDEBUG -march=native | "
              "iterations=%d warmup=%d sizes=",
              bench::compiler_info().c_str(), opts.iterations, opts.warmup);
  for (std::size_t i = 0; i < sizes.size(); ++i) {
    std::printf("%s%zu", i == 0 ? "" : ",", sizes[i]);
  }
  std::printf("\n");

  std::vector<bench_cmp::row> rows;
  std::map<std::tuple<std::string, std::string, std::size_t>, std::uint64_t>
      expected;
  bool all_ok = true;

  const auto add_row = [&](const std::string& library,
                           const std::string& mode,
                           const std::string& payload,
                           std::size_t bytes,
                           const bench_cmp::outcome& result) {
    if (!result.ok) {
      std::fprintf(stderr, "FAILED: %s / %s / %s / %zu\n", library.c_str(),
                   mode.c_str(), payload.c_str(), bytes);
      all_ok = false;
      return;
    }
    if (!result.timing.checksum_stable) {
      std::fprintf(stderr,
                   "UNSTABLE CHECKSUM: %s / %s / %s / %zu\n",
                   library.c_str(), mode.c_str(), payload.c_str(), bytes);
      all_ok = false;
    }
    bench_cmp::row entry;
    entry.library = library;
    entry.mode = mode;
    entry.payload = payload;
    entry.bytes = bytes;
    entry.timing = result.timing;
    rows.push_back(std::move(entry));
    const auto key = std::make_tuple(mode, payload, bytes);
    const auto found = expected.find(key);
    if (found == expected.end()) {
      expected.emplace(key, entry.timing.checksum);
    } else if (found->second != entry.timing.checksum) {
      std::fprintf(stderr,
                   "CHECKSUM MISMATCH: %s / %s / %s / %zu: got %llu expected %llu\n",
                   library.c_str(), mode.c_str(), payload.c_str(), bytes,
                   static_cast<unsigned long long>(entry.timing.checksum),
                   static_cast<unsigned long long>(found->second));
      all_ok = false;
    }
  };

  for (const std::size_t target_size : sizes) {
    for (const std::string payload_name :
         {"records", "strings", "numbers", "nested"}) {
      const std::string payload =
          bench::generate_payload(payload_name, target_size);
      if (payload.empty()) {
        std::fprintf(stderr, "failed to generate payload %s\n",
                     payload_name.c_str());
        return 1;
      }
      const std::size_t bytes = payload.size();
      bench_cmp::simdjson_ondemand_state simd_state(payload);

      // DOM parse only: materialize each library's generic document.
      add_row("reflect DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{doc->root().size()};
              }));
      add_row("simdjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                simdjson::dom::element root;
                if (simd_state.dom_parser.parse(simd_state.padded).get(root) !=
                    simdjson::SUCCESS) {
                  return std::optional<std::uint64_t>{};
                }
                simdjson::dom::array array;
                if (root.get_array().get(array) != simdjson::SUCCESS) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{array.size()};
              }));
      add_row("glaze generic DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                glz::generic document;
                const auto error = glz::read_json(document, payload);
                if (error) {
                  return std::optional<std::uint64_t>{};
                }
                const auto* array = document.get_if<glz::generic::array_t>();
                if (array == nullptr) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{array->size()};
              }));

      // DOM parse plus recursive checksum over every key and value.
      add_row("reflect DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                if (!bench_cmp::hash_reflect_value(doc->root(), hash)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("simdjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                simdjson::dom::element root;
                if (simd_state.dom_parser.parse(simd_state.padded).get(root) !=
                    simdjson::SUCCESS) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                if (!bench_cmp::hash_simdjson_value(root, hash)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("glaze generic DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                glz::generic document;
                const auto error = glz::read_json(document, payload);
                if (error) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = 1469598103934665603ULL;
                if (!bench_cmp::hash_glaze_value(document, hash)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));

      // On-demand parse/index plus root array count (identical to dom_parse).
      add_row("reflect ondemand", "ondemand_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::ondemand::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                const auto root = doc->root();
                if (!root.is_array()) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{root.size()};
              }));
      add_row("simdjson ondemand", "ondemand_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::ondemand::document document =
                      simd_state.ondemand_parser.iterate(simd_state.padded);
                  std::size_t count = 0;
                  if (document.count_elements().get(count) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{count};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze lazy", "ondemand_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                if (glz::validate_json(payload)) {
                  return std::optional<std::uint64_t>{};
                }
                auto lazy = glz::lazy_json(payload);
                if (!lazy) {
                  return std::optional<std::uint64_t>{};
                }
                const auto root = lazy->root();
                if (!root.is_array()) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{root.size()};
              }));

      // On-demand recursive traversal: lazily visit and consume every value.
      add_row("reflect ondemand", "ondemand_traverse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::ondemand::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = bench_cmp::kHashSeed;
                if (!bench_cmp::hash_reflect_ondemand(doc->root(), hash)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("simdjson ondemand", "ondemand_traverse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::ondemand::document document =
                      simd_state.ondemand_parser.iterate(simd_state.padded);
                  simdjson::ondemand::value root = document.get_value();
                  std::uint64_t hash = bench_cmp::kHashSeed;
                  if (!bench_cmp::hash_simdjson_ondemand(root, hash)) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{hash};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze lazy", "ondemand_traverse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto lazy = glz::lazy_json(payload);
                if (!lazy) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = bench_cmp::kHashSeed;
                if (!bench_cmp::hash_glaze_lazy(lazy->root(), hash)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));

      // On-demand positional index lookup of the first three elements.
      add_row("reflect ondemand", "ondemand_index", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::ondemand::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                const auto root = doc->root();
                if (!root.is_array() || root.size() < 3) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = bench_cmp::kHashSeed;
                for (std::size_t i = 0; i < 3; ++i) {
                  if (!bench_cmp::hash_reflect_ondemand(root[i], hash)) {
                    return std::optional<std::uint64_t>{};
                  }
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("simdjson ondemand", "ondemand_index", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::ondemand::document document =
                      simd_state.ondemand_parser.iterate(simd_state.padded);
                  std::uint64_t hash = bench_cmp::kHashSeed;
                  for (std::size_t i = 0; i < 3; ++i) {
                    document.rewind();
                    simdjson::ondemand::value element = document.at(i);
                    if (!bench_cmp::hash_simdjson_ondemand(element, hash)) {
                      return std::optional<std::uint64_t>{};
                    }
                  }
                  return std::optional<std::uint64_t>{hash};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze lazy", "ondemand_index", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto lazy = glz::lazy_json(payload);
                if (!lazy) {
                  return std::optional<std::uint64_t>{};
                }
                const auto indexed = lazy->root().index();
                if (indexed.size() < 3) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t hash = bench_cmp::kHashSeed;
                for (std::size_t i = 0; i < 3; ++i) {
                  const auto element = indexed[i];
                  if (!bench_cmp::hash_glaze_lazy(element, hash)) {
                    return std::optional<std::uint64_t>{};
                  }
                }
                return std::optional<std::uint64_t>{hash};
              }));

      // On-demand key lookup by field name for object payloads.
      if (payload_name != "numbers") {
        add_row("reflect ondemand", "ondemand_key_lookup", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  return bench_cmp::lookup_reflect_ondemand(payload_name,
                                                            payload);
                }));
        add_row("simdjson ondemand", "ondemand_key_lookup", payload_name,
                bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  return bench_cmp::lookup_simdjson_ondemand(
                      simd_state.ondemand_parser, simd_state.padded,
                      payload_name);
                }));
        add_row("glaze lazy", "ondemand_key_lookup", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  return bench_cmp::lookup_glaze_lazy(payload_name, payload);
                }));
      }

      if (payload_name == "records") {
        // Reflect's DOM-backed typed path (parse into document, then extract)
        // alongside the documented on-demand typed path.
        add_row("reflect DOM typed", "typed_records", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  auto parsed = reflect::json::parse<
                      std::vector<bench_cmp::record>>(payload);
                  if (!parsed) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t hash = 1469598103934665603ULL;
                  bench_cmp::hash_records(*parsed, hash);
                  return std::optional<std::uint64_t>{hash};
                }));
        add_row("reflect ondemand typed", "typed_records", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  auto parsed = reflect::json::ondemand::parse<
                      std::vector<bench_cmp::record>>(payload);
                  if (!parsed) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t hash = 1469598103934665603ULL;
                  bench_cmp::hash_records(*parsed, hash);
                  return std::optional<std::uint64_t>{hash};
                }));
        add_row("simdjson ondemand typed", "typed_records", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  try {
                    simdjson::ondemand::document document =
                        simd_state.ondemand_parser.iterate(simd_state.padded);
                    simdjson::ondemand::array array = document.get_array();
                    std::vector<bench_cmp::record> records;
                    for (auto element : array) {
                      simdjson::ondemand::object object = element.get_object();
                      bench_cmp::record item;
                      item.id = object["id"].get_int64();
                      const std::string_view name = object["name"].get_string();
                      item.name.assign(name);
                      item.active = object["active"].get_bool();
                      item.score = object["score"].get_double();
                      records.push_back(std::move(item));
                    }
                    std::uint64_t hash = 1469598103934665603ULL;
                    bench_cmp::hash_records(records, hash);
                    return std::optional<std::uint64_t>{hash};
                  } catch (...) {
                    return std::optional<std::uint64_t>{};
                  }
                }));
        add_row("glaze typed", "typed_records", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  auto parsed =
                      glz::read_json<std::vector<bench_cmp::record>>(payload);
                  if (!parsed) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t hash = 1469598103934665603ULL;
                  bench_cmp::hash_records(*parsed, hash);
                  return std::optional<std::uint64_t>{hash};
                }));

        // Stringify benchmarks on the same pre-parsed records document/values.
        // simdjson has no serializer, so only Reflect and Glaze are compared.
        auto reflect_doc = reflect::json::parse(payload);
        glz::generic glaze_doc;
        const auto glaze_doc_error = glz::read_json(glaze_doc, payload);
        auto reflect_rows = reflect::json::parse<
            std::vector<bench_cmp::record>>(payload);
        auto glaze_rows =
            glz::read_json<std::vector<bench_cmp::record>>(payload);
        if (!reflect_doc || glaze_doc_error || !reflect_rows || !glaze_rows) {
          std::fprintf(stderr, "failed to prepare stringify inputs for records\n");
          return 1;
        }

        add_row("reflect DOM", "dom_stringify", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  const std::string out = reflect::json::stringify(*reflect_doc);
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(out)};
                }));
        add_row("glaze generic DOM", "dom_stringify", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  auto out = glz::write_json(glaze_doc);
                  if (!out) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(*out)};
                }));

        std::string reflect_out;
        std::string glaze_out;
        add_row("reflect DOM", "dom_stringify_to", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  reflect::json::stringify_to(reflect_out, *reflect_doc);
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(reflect_out)};
                }));
        add_row("glaze generic DOM", "dom_stringify_to", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  const auto error = glz::write_json(glaze_doc, glaze_out);
                  if (error) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(glaze_out)};
                }));

        add_row("reflect typed", "typed_stringify", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  const std::string out =
                      reflect::json::stringify(*reflect_rows);
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(out)};
                }));
        add_row("glaze typed", "typed_stringify", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  auto out = glz::write_json(*glaze_rows);
                  if (!out) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(*out)};
                }));

        std::string reflect_typed_out;
        std::string glaze_typed_out;
        add_row("reflect typed", "typed_stringify_to", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  reflect::json::stringify_to(reflect_typed_out, *reflect_rows);
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(reflect_typed_out)};
                }));
        add_row("glaze typed", "typed_stringify_to", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  const auto error =
                      glz::write_json(*glaze_rows, glaze_typed_out);
                  if (error) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{
                      bench_cmp::hash_output(glaze_typed_out)};
                }));
      }
    }
  }

  if (json_output) {
    for (const auto& entry : rows) {
      std::printf(
          "{\"benchmark\":\"reflect_bench_against_libs\",\"library\":\"%s\","
          "\"label\":\"external_compare\",\"mode\":\"%s\",\"payload\":\"%s\","
          "\"isa\":\"auto\",\"requested_isa\":\"auto\","
          "\"compiler\":\"%s\",\"build_type\":\"%s\","
          "\"bytes\":%zu,\"iterations\":%d,\"warmup\":%d,"
          "\"min_mib_per_s\":%.3f,\"median_mib_per_s\":%.3f,"
          "\"p95_mib_per_s\":%.3f,\"mean_mib_per_s\":%.3f,"
          "\"min_ns_per_op\":%.3f,\"median_ns_per_op\":%.3f,"
          "\"p95_ns_per_op\":%.3f,\"mean_ns_per_op\":%.3f,"
          "\"checksum\":%llu,\"checksum_stable\":%s}\n",
          bench_cmp::json_escape(entry.library).c_str(),
          bench_cmp::json_escape(entry.mode).c_str(),
          bench_cmp::json_escape(entry.payload).c_str(),
          bench_cmp::json_escape(bench::compiler_info()).c_str(),
          bench_cmp::json_escape(bench::build_type()).c_str(), entry.bytes,
          opts.iterations, opts.warmup, entry.timing.min_mib_per_s,
          entry.timing.median_mib_per_s, entry.timing.p95_mib_per_s,
          entry.timing.mean_mib_per_s, entry.timing.min_ns_per_op,
          entry.timing.median_ns_per_op, entry.timing.p95_ns_per_op,
          entry.timing.mean_ns_per_op,
          static_cast<unsigned long long>(entry.timing.checksum),
          entry.timing.checksum_stable ? "true" : "false");
    }
  } else {
    std::printf(
        "\n| Bytes | Library | Mode | Payload | Min MiB/s | Median MiB/s | "
        "P95 MiB/s | Min ns/op | Median ns/op | P95 ns/op | Checksum | Stable |\n");
    std::printf("| ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- |\n");
    for (const auto& entry : rows) {
      std::printf(
          "| %zu | %s | %s | %s | %.2f | %.2f | %.2f | %.1f | %.1f | %.1f | %llu | %s |\n",
          entry.bytes, entry.library.c_str(), entry.mode.c_str(),
          entry.payload.c_str(), entry.timing.min_mib_per_s,
          entry.timing.median_mib_per_s, entry.timing.p95_mib_per_s,
          entry.timing.min_ns_per_op, entry.timing.median_ns_per_op,
          entry.timing.p95_ns_per_op,
          static_cast<unsigned long long>(entry.timing.checksum),
          entry.timing.checksum_stable ? "yes" : "no");
    }
  }
  return all_ok ? 0 : 1;
}
