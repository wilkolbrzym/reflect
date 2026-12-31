#include "bench_common.hpp"

#include <glaze/glaze.hpp>
#include <simdjson.h>

#ifdef REFLECT_BENCH_EXT_LIBS
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wtemplate-body"
#endif
#include <nlohmann/json.hpp>
#include <rapidjson/document.h>
#include <rapidjson/stringbuffer.h>
#include <rapidjson/writer.h>
#include <yyjson.h>
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
#endif

#ifdef REFLECT_BENCH_JSONIFIER
#include <jsonifier>
#endif

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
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

}  // namespace bench_cmp

#ifdef REFLECT_BENCH_JSONIFIER
template <> struct jsonifier::core<bench_cmp::record> {
  using value_type = bench_cmp::record;
  static constexpr auto parseValue = jsonifier::createValue<
      &value_type::id, &value_type::name, &value_type::active,
      &value_type::score>();
};
#endif

namespace bench_cmp {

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

// Canonical semantic checksum over a generic DOM: objects are hashed in
// sorted key order so byte-different serializers still compare equal.
bool hash_canonical_glaze_value(const glz::generic& value,
                                std::uint64_t& hash) {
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
      if (!hash_canonical_glaze_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  if (const auto* object = value.get_if<glz::generic::object_t>()) {
    hash_tag(hash, 5);
    hash_u64(hash, object->size());
    std::vector<std::pair<std::string_view, const glz::generic*>> entries;
    entries.reserve(object->size());
    for (const auto& [key, child] : *object) {
      entries.emplace_back(std::string_view{key}, &child);
    }
    std::sort(entries.begin(), entries.end(),
              [](const auto& lhs, const auto& rhs) {
                return lhs.first < rhs.first;
              });
    for (const auto& [key, child] : entries) {
      hash_bytes(hash, key);
      if (!hash_canonical_glaze_value(*child, hash)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

template <class Fn>
bool for_each_ndjson_line(std::string_view payload, Fn&& fn) {
  std::size_t start = 0;
  while (start < payload.size()) {
    const std::size_t newline = payload.find('\n', start);
    const std::size_t end =
        newline == std::string_view::npos ? payload.size() : newline;
    if (end > start && !fn(payload.substr(start, end - start))) {
      return false;
    }
    if (newline == std::string_view::npos) {
      break;
    }
    start = newline + 1;
  }
  return true;
}

std::optional<std::uint64_t> semantic_hash_json(std::string_view output) {
  try {
    glz::generic document;
    if (glz::read_json(document, output)) {
      return std::nullopt;
    }
    std::uint64_t hash = 1469598103934665603ULL;
    if (!hash_canonical_glaze_value(document, hash)) {
      return std::nullopt;
    }
    return hash;
  } catch (...) {
    return std::nullopt;
  }
}

#ifdef REFLECT_BENCH_EXT_LIBS
constexpr unsigned kRapidJsonParseFlags =
    static_cast<unsigned>(rapidjson::kParseFullPrecisionFlag) |
    static_cast<unsigned>(rapidjson::kParseValidateEncodingFlag);

struct yyjson_doc_deleter {
  void operator()(yyjson_doc* doc) const noexcept { yyjson_doc_free(doc); }
};
using yyjson_doc_ptr = std::unique_ptr<yyjson_doc, yyjson_doc_deleter>;

yyjson_doc_ptr parse_yyjson(std::string_view payload) {
  return yyjson_doc_ptr{
      yyjson_read(payload.data(), payload.size(), YYJSON_READ_NOFLAG)};
}

bool parse_rapidjson(rapidjson::Document& document, std::string_view payload) {
  document.Parse<kRapidJsonParseFlags>(payload.data(), payload.size());
  return !document.HasParseError();
}

template <class Json>
Json parse_nlohmann(std::string_view payload) {
  return Json::parse(payload.data(), payload.data() + payload.size());
}

std::size_t yyjson_root_size(const yyjson_val* root) {
  if (yyjson_is_arr(root)) {
    return yyjson_arr_size(root);
  }
  if (yyjson_is_obj(root)) {
    return yyjson_obj_size(root);
  }
  return 0;
}

template <class Json>
std::size_t nlohmann_root_size(const Json& document) {
  return document.is_array() || document.is_object() ? document.size() : 0;
}

std::size_t rapidjson_root_size(const rapidjson::Document& document) {
  if (document.IsArray()) {
    return static_cast<std::size_t>(document.Size());
  }
  if (document.IsObject()) {
    return static_cast<std::size_t>(document.MemberCount());
  }
  return 0;
}

bool hash_yyjson_value(const yyjson_val* value, std::uint64_t& hash) {
  if (value == nullptr) {
    return false;
  }
  switch (yyjson_get_type(value)) {
    case YYJSON_TYPE_NULL:
      hash_tag(hash, 0);
      return true;
    case YYJSON_TYPE_BOOL:
      hash_tag(hash, 1);
      hash_tag(hash, yyjson_get_bool(value) ? 1 : 0);
      return true;
    case YYJSON_TYPE_NUM:
      hash_tag(hash, 2);
      if (yyjson_is_uint(value)) {
        hash_double(hash, static_cast<double>(yyjson_get_uint(value)));
      } else if (yyjson_is_sint(value)) {
        hash_double(hash, static_cast<double>(yyjson_get_sint(value)));
      } else {
        hash_double(hash, yyjson_get_real(value));
      }
      return true;
    case YYJSON_TYPE_STR:
      hash_tag(hash, 3);
      hash_bytes(hash, std::string_view{yyjson_get_str(value),
                                       yyjson_get_len(value)});
      return true;
    case YYJSON_TYPE_ARR: {
      hash_tag(hash, 4);
      hash_u64(hash, static_cast<std::uint64_t>(yyjson_arr_size(value)));
      std::size_t index = 0;
      std::size_t max = 0;
      yyjson_val* child = nullptr;
      yyjson_arr_foreach(value, index, max, child) {
        if (!hash_yyjson_value(child, hash)) {
          return false;
        }
      }
      return true;
    }
    case YYJSON_TYPE_OBJ: {
      hash_tag(hash, 5);
      hash_u64(hash, static_cast<std::uint64_t>(yyjson_obj_size(value)));
      std::size_t index = 0;
      std::size_t max = 0;
      yyjson_val* key = nullptr;
      yyjson_val* child = nullptr;
      yyjson_obj_foreach(value, index, max, key, child) {
        hash_bytes(hash, std::string_view{yyjson_get_str(key),
                                          yyjson_get_len(key)});
        if (!hash_yyjson_value(child, hash)) {
          return false;
        }
      }
      return true;
    }
    default:
      return false;
  }
}

template <class Json>
bool hash_nlohmann_value(const Json& value, std::uint64_t& hash) {
  if (value.is_null()) {
    hash_tag(hash, 0);
    return true;
  }
  if (value.is_boolean()) {
    hash_tag(hash, 1);
    hash_tag(hash, value.template get<bool>() ? 1 : 0);
    return true;
  }
  if (value.is_number_unsigned()) {
    hash_tag(hash, 2);
    hash_double(hash,
                static_cast<double>(value.template get<std::uint64_t>()));
    return true;
  }
  if (value.is_number_integer()) {
    hash_tag(hash, 2);
    hash_double(hash,
                static_cast<double>(value.template get<std::int64_t>()));
    return true;
  }
  if (value.is_number_float()) {
    hash_tag(hash, 2);
    hash_double(hash, value.template get<double>());
    return true;
  }
  if (value.is_string()) {
    hash_tag(hash, 3);
    hash_bytes(hash, value.template get_ref<const std::string&>());
    return true;
  }
  if (value.is_array()) {
    hash_tag(hash, 4);
    hash_u64(hash, static_cast<std::uint64_t>(value.size()));
    for (const auto& child : value) {
      if (!hash_nlohmann_value(child, hash)) {
        return false;
      }
    }
    return true;
  }
  if (value.is_object()) {
    hash_tag(hash, 5);
    hash_u64(hash, static_cast<std::uint64_t>(value.size()));
    for (auto it = value.begin(); it != value.end(); ++it) {
      hash_bytes(hash, it.key());
      if (!hash_nlohmann_value(it.value(), hash)) {
        return false;
      }
    }
    return true;
  }
  return false;
}

bool hash_rapidjson_value(const rapidjson::Value& value,
                          std::uint64_t& hash) {
  if (value.IsNull()) {
    hash_tag(hash, 0);
    return true;
  }
  if (value.IsBool()) {
    hash_tag(hash, 1);
    hash_tag(hash, value.GetBool() ? 1 : 0);
    return true;
  }
  if (value.IsNumber()) {
    hash_tag(hash, 2);
    hash_double(hash, value.GetDouble());
    return true;
  }
  if (value.IsString()) {
    hash_tag(hash, 3);
    hash_bytes(hash, std::string_view{value.GetString(),
                                      value.GetStringLength()});
    return true;
  }
  if (value.IsArray()) {
    hash_tag(hash, 4);
    hash_u64(hash, static_cast<std::uint64_t>(value.Size()));
    for (rapidjson::Value::ConstValueIterator it = value.Begin();
         it != value.End(); ++it) {
      if (!hash_rapidjson_value(*it, hash)) {
        return false;
      }
    }
    return true;
  }
  if (value.IsObject()) {
    hash_tag(hash, 5);
    hash_u64(hash, static_cast<std::uint64_t>(value.MemberCount()));
    for (rapidjson::Value::ConstMemberIterator it = value.MemberBegin();
         it != value.MemberEnd(); ++it) {
      hash_bytes(hash, std::string_view{it->name.GetString(),
                                        it->name.GetStringLength()});
      if (!hash_rapidjson_value(it->value, hash)) {
        return false;
      }
    }
    return true;
  }
  return false;
}
#endif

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
bool glaze_lazy_string_has_escape(const View& view) {
  const std::string_view raw = view.raw_json();
  return raw.find('\\') != std::string_view::npos;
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
    if (glaze_lazy_string_has_escape(view)) {
      const auto parsed = view.template get<std::string>();
      if (!parsed) {
        return false;
      }
      hash_lookup_string(hash, *parsed);
    } else {
      const auto parsed = view.template get<std::string_view>();
      if (!parsed) {
        return false;
      }
      hash_lookup_string(hash, *parsed);
    }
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
    auto lookup = element.lookup();
    if (payload_name == "records") {
      const auto id = lookup.find_field("id");
      const auto name = lookup.find_field("name");
      const auto active = lookup.find_field("active");
      const auto score = lookup.find_field("score");
      if (!id || !name || !active || !score || !id->is_int64() ||
          !name->is_string() || !active->is_bool() ||
          !score->is_number()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, id->as_int64());
      hash_lookup_string(hash, name->as_string());
      hash_lookup_bool(hash, active->as_bool());
      hash_lookup_number(hash, score->as_double());
    } else if (payload_name == "strings") {
      const auto key = lookup.find_field("key");
      const auto value = lookup.find_field("value");
      const auto repeat = lookup.find_field("repeat");
      if (!key || !value || !repeat || !key->is_string() ||
          !value->is_string() || !repeat->is_string()) {
        return std::nullopt;
      }
      hash_lookup_string(hash, key->as_string());
      hash_lookup_string(hash, value->as_string());
      hash_lookup_string(hash, repeat->as_string());
    } else if (payload_name == "nested") {
      const auto id = lookup.find_field("id");
      const auto tags = lookup.find_field("tags");
      const auto meta = lookup.find_field("meta");
      if (!id || !tags || !meta || !id->is_int64() || !tags->is_array() ||
          !meta->is_object()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, id->as_int64());
      for (const auto tag : tags->elements()) {
        if (!tag.is_string()) {
          return std::nullopt;
        }
        hash_lookup_string(hash, tag.as_string());
      }
      auto meta_lookup = meta->lookup();
      const auto active = meta_lookup.find_field("active");
      const auto scores = meta_lookup.find_field("scores");
      const auto info = meta_lookup.find_field("info");
      if (!active || !scores || !info || !active->is_bool() ||
          !scores->is_array() || !info->is_object()) {
        return std::nullopt;
      }
      hash_lookup_bool(hash, active->as_bool());
      for (const auto score : scores->elements()) {
        if (!score.is_number()) {
          return std::nullopt;
        }
        hash_lookup_number(hash, score.as_double());
      }
      auto info_lookup = info->lookup();
      const auto level = info_lookup.find_field("level");
      const auto label = info_lookup.find_field("label");
      if (!level || !label || !level->is_int64() || !label->is_string()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, level->as_int64());
      hash_lookup_string(hash, label->as_string());
    } else if (payload_name == "wide_objects") {
      const auto id = lookup.find_field("id");
      const auto name = lookup.find_field("name");
      const auto score = lookup.find_field("score");
      const auto email = lookup.find_field("email");
      const auto status = lookup.find_field("status");
      const auto updated_at = lookup.find_field("updated_at");
      if (!id || !name || !score || !email || !status || !updated_at ||
          !id->is_int64() || !name->is_string() || !score->is_number() ||
          !email->is_string() || !status->is_string() ||
          !updated_at->is_int64()) {
        return std::nullopt;
      }
      hash_lookup_int(hash, id->as_int64());
      hash_lookup_string(hash, name->as_string());
      hash_lookup_number(hash, score->as_double());
      hash_lookup_string(hash, email->as_string());
      hash_lookup_string(hash, status->as_string());
      hash_lookup_int(hash, updated_at->as_int64());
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
      } else if (payload_name == "wide_objects") {
        const std::int64_t id = object.find_field("id").get_int64();
        const std::string_view name =
            object.find_field("name").get_string();
        const double score = object.find_field("score").get_double();
        const std::string_view email =
            object.find_field("email").get_string();
        const std::string_view status =
            object.find_field("status").get_string();
        const std::int64_t updated_at =
            object.find_field("updated_at").get_int64();
        hash_lookup_int(hash, id);
        hash_lookup_string(hash, name);
        hash_lookup_number(hash, score);
        hash_lookup_string(hash, email);
        hash_lookup_string(hash, status);
        hash_lookup_int(hash, updated_at);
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
  auto read_string = [](const auto& view, std::string& storage)
      -> std::optional<std::string_view> {
    if (view.has_error() || !view.is_string()) {
      return std::nullopt;
    }
    if (glaze_lazy_string_has_escape(view)) {
      const auto parsed = view.template get<std::string>();
      if (!parsed) {
        return std::nullopt;
      }
      storage = std::move(*parsed);
      return std::string_view{storage};
    }
    const auto parsed = view.template get<std::string_view>();
    if (!parsed) {
      return std::nullopt;
    }
    return *parsed;
  };
  std::uint64_t hash = kHashSeed;
  std::size_t count = 0;
  for (const auto element : root) {
    std::string storage;
    if (payload_name == "records") {
      const auto id = element["id"].template get<std::int64_t>();
      const auto name = read_string(element["name"], storage);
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
      const auto key = read_string(element["key"], storage);
      if (!key) {
        return std::nullopt;
      }
      hash_lookup_string(hash, *key);
      const auto value = read_string(element["value"], storage);
      if (!value) {
        return std::nullopt;
      }
      hash_lookup_string(hash, *value);
      const auto repeat = read_string(element["repeat"], storage);
      if (!repeat) {
        return std::nullopt;
      }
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
        const auto text = read_string(tag, storage);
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
      const auto label = read_string(info["label"], storage);
      if (!level || !label) {
        return std::nullopt;
      }
      hash_lookup_int(hash, *level);
      hash_lookup_string(hash, *label);
    } else if (payload_name == "wide_objects") {
      const auto id = element["id"].template get<std::int64_t>();
      const auto name = read_string(element["name"], storage);
      const auto score = element["score"].template get<double>();
      const auto email = read_string(element["email"], storage);
      const auto status = read_string(element["status"], storage);
      const auto updated_at =
          element["updated_at"].template get<std::int64_t>();
      if (!id || !name || !score || !email || !status || !updated_at) {
        return std::nullopt;
      }
      hash_lookup_int(hash, *id);
      hash_lookup_string(hash, *name);
      hash_lookup_number(hash, *score);
      hash_lookup_string(hash, *email);
      hash_lookup_string(hash, *status);
      hash_lookup_int(hash, *updated_at);
    } else {
      return std::nullopt;
    }
    ++count;
  }
  hash_u64(hash, count);
  return hash;
}

std::optional<std::uint64_t> simdjson_ondemand_root_size(
    simdjson::ondemand::parser& parser,
    const simdjson::padded_string& padded) {
  try {
    simdjson::ondemand::document document = parser.iterate(padded);
    simdjson::ondemand::json_type type;
    if (document.type().get(type) != simdjson::SUCCESS) {
      return std::nullopt;
    }
    if (type == simdjson::ondemand::json_type::array) {
      std::size_t count = 0;
      if (document.count_elements().get(count) != simdjson::SUCCESS) {
        return std::nullopt;
      }
      return static_cast<std::uint64_t>(count);
    }
    if (type == simdjson::ondemand::json_type::object) {
      simdjson::ondemand::object object;
      if (document.get_object().get(object) != simdjson::SUCCESS) {
        return std::nullopt;
      }
      std::size_t count = 0;
      for (auto field : object) {
        std::string_view key;
        if (field.unescaped_key().get(key) != simdjson::SUCCESS) {
          return std::nullopt;
        }
        ++count;
      }
      return static_cast<std::uint64_t>(count);
    }
    return std::uint64_t{0};
  } catch (...) {
    return std::nullopt;
  }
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
  std::string tier;
  std::string mode;
  std::string payload;
  std::size_t bytes = 0;
  int iterations = 0;
  int rounds = 0;
  std::uint64_t rss_peak_bytes = 0;
  std::uint64_t semantic_checksum = 0;
  bool byte_identical = true;
  bench::timing timing;
};

bool is_stringify_mode(std::string_view mode) {
  return mode.find("stringify") != std::string_view::npos;
}

bool supports_key_lookup(std::string_view payload_name) {
  return payload_name == "records" || payload_name == "strings" ||
         payload_name == "nested" || payload_name == "wide_objects";
}

bool supports_array_index(std::string_view payload_name) {
  return payload_name == "records" || payload_name == "strings" ||
         payload_name == "numbers" || payload_name == "nested" ||
         payload_name == "telemetry" || payload_name == "products" ||
         payload_name == "events" || payload_name == "unicode_escaped" ||
         payload_name == "long_strings" || payload_name == "deep_nesting" ||
         payload_name == "wide_objects" || payload_name == "numeric_stress";
}

struct outcome {
  bool ok = false;
  bool skipped = false;
  bench::timing timing;
};

template <class Fn>
outcome measure(const bench::options& opts, std::size_t bytes, Fn&& fn) {
  bench::gc_release_memory();
  bench::reset_peak_rss();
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
      opts.iterations > 0 ? opts.iterations : 50, opts.warmup, bytes,
      opts.rounds);
  result.ok = ok;
  return result;
}

bool memory_guard_skips(std::string_view library, std::size_t bytes) {
  constexpr std::uint64_t kMiB = 1024ULL * 1024ULL;
  if (bytes < 128ULL * kMiB) {
    return false;
  }
  const bool nlohmann =
      library.find("nlohmann") != std::string_view::npos;
  const std::uint64_t multiplier = nlohmann ? 28ULL : 20ULL;
  const std::uint64_t needed =
      static_cast<std::uint64_t>(bytes) * multiplier + 1024ULL * kMiB;
  return bench::read_memory_status().available_bytes < needed;
}

template <class Fn>
outcome measure_guarded(const bench::options& opts, std::size_t bytes,
                        std::string_view library, Fn&& fn) {
  if (memory_guard_skips(library, bytes)) {
    outcome skipped;
    skipped.ok = true;
    skipped.skipped = true;
    return skipped;
  }
  return measure(opts, bytes, std::forward<Fn>(fn));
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


}  // namespace bench_cmp

int main(int argc, char** argv) {
  bench::options opts;
  opts.warmup = 5;
  opts.bytes = 262144;
  const int status = bench::parse_common_args(argc, argv, opts);
  if (status >= 0) {
    return status;
  }
  if (opts.warmup < 0) {
    opts.warmup = 0;
  }

  const std::vector<std::string> all_payloads = {
      "records",         "strings",        "numbers",
      "nested",          "telemetry",      "config",
      "geojson",         "products",       "events",
      "ndjson",          "unicode_escaped", "numeric_arrays",
      "wide_objects",    "long_strings",   "deep_nesting",
      "whitespace_stress", "numeric_stress", "patch_target"};
  std::vector<std::string> standard_payloads;
  if (opts.payload_set) {
    if (opts.payload == "all") {
      standard_payloads = all_payloads;
    } else {
      standard_payloads.push_back(opts.payload);
    }
  } else {
    standard_payloads = {"records", "strings", "numbers", "nested"};
  }
  const std::vector<std::string> hard_payloads = bench::hard_payload_names();
  const std::vector<bench::run_case> plan =
      bench::build_run_plan(opts, standard_payloads, 50, hard_payloads);
  if (plan.empty()) {
    std::fprintf(stderr, "error: no benchmark cases selected\n");
    return 1;
  }

  if (!opts.json) {
#ifdef REFLECT_BENCH_JSONIFIER
    std::printf(
        "Reflect vs Glaze v9.1.0 vs simdjson v5.5.0 vs yyjson 0.13.0 vs "
        "nlohmann/json v3.12.0 vs RapidJSON v1.1.0 vs Jsonifier v1.1.0\n");
#else
    std::printf(
        "Reflect vs Glaze v9.1.0 vs simdjson v5.5.0 vs yyjson 0.13.0 vs "
        "nlohmann/json v3.12.0 vs RapidJSON v1.1.0\n");
#endif
    std::printf("Compiler: %s | flags: -O3 -DNDEBUG -march=native | "
                "tier=%s warmup=%d rounds=%d pinned_cpu=%d\n",
                bench::compiler_info().c_str(), opts.tier.c_str(),
                opts.warmup, opts.rounds, opts.pinned_cpu);
  }

  std::vector<bench_cmp::row> rows;
  std::map<std::tuple<std::string, std::string, std::string, std::size_t>,
           std::uint64_t>
      expected;
  bool all_ok = true;
  std::string current_tier;

  const auto add_row = [&](const std::string& library,
                           const std::string& mode,
                           const std::string& payload,
                           std::size_t bytes,
                           const bench_cmp::outcome& result,
                           std::optional<std::uint64_t> semantic_checksum =
                               std::nullopt) {
    if (result.skipped) {
      const auto memory = bench::read_memory_status();
      std::fprintf(stderr,
                   "SKIPPED (memory guard): %s / %s / %s / %s / %zu "
                   "(available %llu MiB)\n",
                   library.c_str(), current_tier.c_str(), mode.c_str(),
                   payload.c_str(), bytes,
                   static_cast<unsigned long long>(
                       memory.available_bytes / (1024ULL * 1024ULL)));
      return;
    }
    if (!result.ok) {
      std::fprintf(stderr, "FAILED: %s / %s / %s / %s / %zu\n",
                   library.c_str(), current_tier.c_str(), mode.c_str(),
                   payload.c_str(), bytes);
      all_ok = false;
      return;
    }
    if (!result.timing.checksum_stable) {
      std::fprintf(stderr,
                   "UNSTABLE CHECKSUM: %s / %s / %s / %s / %zu\n",
                   library.c_str(), current_tier.c_str(), mode.c_str(),
                   payload.c_str(), bytes);
      all_ok = false;
    }
    bench_cmp::row entry;
    entry.library = library;
    entry.tier = current_tier;
    entry.mode = mode;
    entry.payload = payload;
    entry.bytes = bytes;
    entry.iterations = opts.iterations;
    entry.rounds = opts.rounds;
    entry.rss_peak_bytes = bench::read_memory_status().peak_rss_bytes;
    entry.timing = result.timing;
    entry.semantic_checksum =
        semantic_checksum.value_or(result.timing.checksum);
    rows.push_back(std::move(entry));
    const auto key = std::make_tuple(current_tier, mode, payload, bytes);
    const auto found = expected.find(key);
    if (found == expected.end()) {
      expected.emplace(key, entry.semantic_checksum);
    } else if (found->second != entry.semantic_checksum) {
      std::fprintf(stderr,
                   "CHECKSUM MISMATCH: %s / %s / %s / %s / %zu: got %llu expected %llu\n",
                   library.c_str(), current_tier.c_str(), mode.c_str(),
                   payload.c_str(), bytes,
                   static_cast<unsigned long long>(entry.semantic_checksum),
                   static_cast<unsigned long long>(found->second));
      all_ok = false;
    }
  };

  const auto add_semantic_row = [&](const std::string& library,
                                    const std::string& mode,
                                    const std::string& payload,
                                    std::size_t bytes,
                                    const bench_cmp::outcome& result,
                                    std::optional<std::uint64_t> semantic) {
    if (!semantic) {
      std::fprintf(stderr,
                   "SEMANTIC CHECKSUM FAILED: %s / %s / %s / %s / %zu\n",
                   library.c_str(), current_tier.c_str(), mode.c_str(),
                   payload.c_str(), bytes);
      all_ok = false;
      return;
    }
    add_row(library, mode, payload, bytes, result, semantic);
  };

  for (const bench::run_case& run : plan) {
    current_tier = run.tier;
    opts.iterations = run.iterations;
    const std::size_t target_size = run.bytes < 1024 ? 1024 : run.bytes;
    const std::string& payload_name = run.payload;
    bench::reset_peak_rss();
    const std::string payload =
        bench::generate_payload(payload_name, target_size);
    if (payload.empty()) {
      std::fprintf(stderr, "failed to generate payload %s\n",
                   payload_name.c_str());
      return 1;
    }
    const std::size_t bytes = payload.size();
    const bool run_all_modes = run.tier != "large";
    bench_cmp::simdjson_ondemand_state simd_state(payload);
#ifdef REFLECT_BENCH_JSONIFIER
    jsonifier::jsonifier_core<> jsonifier_parser;
#endif

    if (payload_name == "ndjson") {
      // JSON Lines: parse every delimited document into the library's DOM.
      add_row("reflect DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                std::uint64_t count = 0;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      auto doc = reflect::json::parse(line);
                      if (!doc) {
                        return false;
                      }
                      ++count;
                      return true;
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{count};
              }));
      add_row("simdjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::dom::document_stream stream;
                  if (simd_state.dom_parser.parse_many(simd_state.padded)
                          .get(stream) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t count = 0;
                  for (auto result : stream) {
                    simdjson::dom::element element;
                    if (result.get(element) != simdjson::SUCCESS) {
                      return std::optional<std::uint64_t>{};
                    }
                    ++count;
                  }
                  if (stream.truncated_bytes() != 0) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{count};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze generic DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                std::uint64_t count = 0;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      glz::generic document;
                      if (glz::read_json(document, line)) {
                        return false;
                      }
                      ++count;
                      return true;
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{count};
              }));
#ifdef REFLECT_BENCH_EXT_LIBS
      add_row("yyjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(opts, bytes, "yyjson DOM", [&]() {
                std::uint64_t count = 0;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      const auto doc = bench_cmp::parse_yyjson(line);
                      if (!doc) {
                        return false;
                      }
                      ++count;
                      return true;
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{count};
              }));
      add_row("nlohmann ordered_json", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "nlohmann ordered_json", [&]() {
                    std::uint64_t count = 0;
                    bool ok = true;
                    try {
                      ok = bench_cmp::for_each_ndjson_line(
                          payload, [&](std::string_view line) {
                            const auto document =
                                bench_cmp::parse_nlohmann<nlohmann::ordered_json>(
                                    line);
                            ++count;
                            (void)document;
                            return true;
                          });
                    } catch (...) {
                      ok = false;
                    }
                    if (!ok) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{count};
                  }));
      add_row("rapidjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(opts, bytes, "rapidjson DOM", [&]() {
                std::uint64_t count = 0;
                rapidjson::Document document;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      if (!bench_cmp::parse_rapidjson(document, line)) {
                        return false;
                      }
                      ++count;
                      return true;
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{count};
              }));
#endif

      // Stream validation-only rows: validate every line-delimited document.
      add_row("reflect ondemand", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                const auto count = reflect::json::validate_many(
                    payload, reflect::json::stream_format::newline_delimited);
                if (!count) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                     bytes};
              }));
      add_row("simdjson ondemand", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::dom::document_stream stream;
                  if (simd_state.dom_parser.parse_many(simd_state.padded)
                          .get(stream) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  for (auto result : stream) {
                    simdjson::dom::element element;
                    if (result.get(element) != simdjson::SUCCESS) {
                      return std::optional<std::uint64_t>{};
                    }
                  }
                  if (stream.truncated_bytes() != 0) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                       bytes};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze lazy", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                bool ok = true;
                bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      if (glz::validate_json(line)) {
                        ok = false;
                        return false;
                      }
                      return true;
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                     bytes};
              }));
#ifdef REFLECT_BENCH_JSONIFIER
      add_row("jsonifier", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "jsonifier", [&]() {
                    bool ok = true;
                    bench_cmp::for_each_ndjson_line(
                        payload, [&](std::string_view line) {
                          if (!jsonifier_parser.validateJson(line)) {
                            ok = false;
                            return false;
                          }
                          return true;
                        });
                    if (!ok) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{
                        bench_cmp::kHashSeed ^ bytes};
                  }));
#endif

      add_row("reflect DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                std::uint64_t hash = bench_cmp::kHashSeed;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      auto doc = reflect::json::parse(line);
                      if (!doc) {
                        return false;
                      }
                      return bench_cmp::hash_reflect_value(doc->root(), hash);
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("simdjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                try {
                  simdjson::dom::document_stream stream;
                  if (simd_state.dom_parser.parse_many(simd_state.padded)
                          .get(stream) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t hash = bench_cmp::kHashSeed;
                  for (auto result : stream) {
                    simdjson::dom::element element;
                    if (result.get(element) != simdjson::SUCCESS) {
                      return std::optional<std::uint64_t>{};
                    }
                    if (!bench_cmp::hash_simdjson_value(element, hash)) {
                      return std::optional<std::uint64_t>{};
                    }
                  }
                  if (stream.truncated_bytes() != 0) {
                    return std::optional<std::uint64_t>{};
                  }
                  return std::optional<std::uint64_t>{hash};
                } catch (...) {
                  return std::optional<std::uint64_t>{};
                }
              }));
      add_row("glaze generic DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                std::uint64_t hash = bench_cmp::kHashSeed;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      glz::generic document;
                      if (glz::read_json(document, line)) {
                        return false;
                      }
                      return bench_cmp::hash_glaze_value(document, hash);
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
#ifdef REFLECT_BENCH_EXT_LIBS
      add_row("yyjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure_guarded(opts, bytes, "yyjson DOM", [&]() {
                std::uint64_t hash = bench_cmp::kHashSeed;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      const auto doc = bench_cmp::parse_yyjson(line);
                      if (!doc) {
                        return false;
                      }
                      return bench_cmp::hash_yyjson_value(
                          yyjson_doc_get_root(doc.get()), hash);
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
      add_row("nlohmann ordered_json", "dom_parse_checksum", payload_name,
              bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "nlohmann ordered_json", [&]() {
                    std::uint64_t hash = bench_cmp::kHashSeed;
                    bool ok = true;
                    try {
                      ok = bench_cmp::for_each_ndjson_line(
                          payload, [&](std::string_view line) {
                            const auto document =
                                bench_cmp::parse_nlohmann<nlohmann::ordered_json>(
                                    line);
                            return bench_cmp::hash_nlohmann_value(document,
                                                                   hash);
                          });
                    } catch (...) {
                      ok = false;
                    }
                    if (!ok) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{hash};
                  }));
      add_row("rapidjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure_guarded(opts, bytes, "rapidjson DOM", [&]() {
                std::uint64_t hash = bench_cmp::kHashSeed;
                rapidjson::Document document;
                const bool ok = bench_cmp::for_each_ndjson_line(
                    payload, [&](std::string_view line) {
                      if (!bench_cmp::parse_rapidjson(document, line)) {
                        return false;
                      }
                      return bench_cmp::hash_rapidjson_value(document, hash);
                    });
                if (!ok) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{hash};
              }));
#endif
      bench::gc_release_memory();
      continue;
    }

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
                std::uint64_t count = 0;
                if (root.is_array()) {
                  simdjson::dom::array array;
                  if (root.get_array().get(array) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  count = static_cast<std::uint64_t>(array.size());
                } else if (root.is_object()) {
                  simdjson::dom::object object;
                  if (root.get_object().get(object) != simdjson::SUCCESS) {
                    return std::optional<std::uint64_t>{};
                  }
                  count = static_cast<std::uint64_t>(object.size());
                }
                return std::optional<std::uint64_t>{count};
              }));
      add_row("glaze generic DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                glz::generic document;
                const auto error = glz::read_json(document, payload);
                if (error) {
                  return std::optional<std::uint64_t>{};
                }
                std::uint64_t count = 0;
                if (const auto* array =
                        document.get_if<glz::generic::array_t>()) {
                  count = static_cast<std::uint64_t>(array->size());
                } else if (const auto* object =
                               document.get_if<glz::generic::object_t>()) {
                  count = static_cast<std::uint64_t>(object->size());
                }
                return std::optional<std::uint64_t>{count};
              }));
#ifdef REFLECT_BENCH_EXT_LIBS
      add_row("yyjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "yyjson DOM", [&]() {
                    const auto doc = bench_cmp::parse_yyjson(payload);
                    if (!doc) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{
                        bench_cmp::yyjson_root_size(
                            yyjson_doc_get_root(doc.get()))};
                  }));
      add_row("nlohmann ordered_json", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "nlohmann ordered_json", [&]() {
                    try {
                      const auto document =
                          bench_cmp::parse_nlohmann<nlohmann::ordered_json>(
                              payload);
                      return std::optional<std::uint64_t>{
                          bench_cmp::nlohmann_root_size(document)};
                    } catch (...) {
                      return std::optional<std::uint64_t>{};
                    }
                  }));
      add_row("rapidjson DOM", "dom_parse", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "rapidjson DOM", [&]() {
                    rapidjson::Document document;
                    if (!bench_cmp::parse_rapidjson(document, payload)) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{
                        bench_cmp::rapidjson_root_size(document)};
                  }));
#endif
      // Jsonifier rows in this harness use the typed reflection API. The
      // harness has no owning order-preserving generic DOM path for Jsonifier,
      // so generic DOM modes are N/A.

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
#ifdef REFLECT_BENCH_EXT_LIBS
      add_row("yyjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "yyjson DOM", [&]() {
                    const auto doc = bench_cmp::parse_yyjson(payload);
                    if (!doc) {
                      return std::optional<std::uint64_t>{};
                    }
                    std::uint64_t hash = 1469598103934665603ULL;
                    if (!bench_cmp::hash_yyjson_value(
                            yyjson_doc_get_root(doc.get()), hash)) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{hash};
                  }));
      add_row("nlohmann ordered_json", "dom_parse_checksum", payload_name,
              bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "nlohmann ordered_json", [&]() {
                    try {
                      const auto document =
                          bench_cmp::parse_nlohmann<nlohmann::ordered_json>(
                              payload);
                      std::uint64_t hash = 1469598103934665603ULL;
                      if (!bench_cmp::hash_nlohmann_value(document, hash)) {
                        return std::optional<std::uint64_t>{};
                      }
                      return std::optional<std::uint64_t>{hash};
                    } catch (...) {
                      return std::optional<std::uint64_t>{};
                    }
                  }));
      add_row("rapidjson DOM", "dom_parse_checksum", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "rapidjson DOM", [&]() {
                    rapidjson::Document document;
                    if (!bench_cmp::parse_rapidjson(document, payload)) {
                      return std::optional<std::uint64_t>{};
                    }
                    std::uint64_t hash = 1469598103934665603ULL;
                    if (!bench_cmp::hash_rapidjson_value(document, hash)) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{hash};
                  }));
#endif

      // Validation-only row: every library validates the complete input.
      add_row("reflect ondemand", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                if (!reflect::json::validate(payload)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                     bytes};
              }));
      add_row("simdjson ondemand", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                simdjson::dom::element root;
                if (simd_state.dom_parser.parse(simd_state.padded).get(root) !=
                    simdjson::SUCCESS) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                     bytes};
              }));
      add_row("glaze lazy", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                if (glz::validate_json(payload)) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{bench_cmp::kHashSeed ^
                                                     bytes};
              }));
#ifdef REFLECT_BENCH_JSONIFIER
      add_row("jsonifier", "ondemand_validate", payload_name, bytes,
              bench_cmp::measure_guarded(
                  opts, bytes, "jsonifier", [&]() {
                    if (!jsonifier_parser.validateJson(payload)) {
                      return std::optional<std::uint64_t>{};
                    }
                    return std::optional<std::uint64_t>{
                        bench_cmp::kHashSeed ^ bytes};
                  }));
#endif

      // On-demand parse/index: Reflect validates and builds its structural
      // tape up front; simdjson scans lazily on count_elements; Glaze is
      // pre-validated so all three do full validation plus a root count.
      add_row("reflect ondemand", "ondemand_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::ondemand::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{doc->root().size()};
              }));
      add_row("simdjson ondemand", "ondemand_parse", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                return bench_cmp::simdjson_ondemand_root_size(
                    simd_state.ondemand_parser, simd_state.padded);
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
                return std::optional<std::uint64_t>{lazy->root().size()};
              }));

      // Pure lazy parse/index split: Glaze skips whole-document validation;
      // Reflect's API always validates up front, simdjson scans lazily.
      add_row("reflect ondemand", "ondemand_parse_lazy", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto doc = reflect::json::ondemand::parse(payload);
                if (!doc) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{doc->root().size()};
              }));
      add_row("simdjson ondemand", "ondemand_parse_lazy", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                return bench_cmp::simdjson_ondemand_root_size(
                    simd_state.ondemand_parser, simd_state.padded);
              }));
      add_row("glaze lazy", "ondemand_parse_lazy", payload_name, bytes,
              bench_cmp::measure(opts, bytes, [&]() {
                auto lazy = glz::lazy_json(payload);
                if (!lazy) {
                  return std::optional<std::uint64_t>{};
                }
                return std::optional<std::uint64_t>{lazy->root().size()};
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
      if (run_all_modes && bench_cmp::supports_array_index(payload_name)) {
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
      }

      // On-demand key lookup by field name for object payloads.
      if (run_all_modes && bench_cmp::supports_key_lookup(payload_name)) {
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

      if (run_all_modes && payload_name == "records") {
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
#ifdef REFLECT_BENCH_JSONIFIER
        add_row("jsonifier typed", "typed_records", payload_name, bytes,
                bench_cmp::measure(opts, bytes, [&]() {
                  std::vector<bench_cmp::record> parsed;
                  if (!jsonifier_parser.parseJson(parsed, payload)) {
                    return std::optional<std::uint64_t>{};
                  }
                  std::uint64_t hash = 1469598103934665603ULL;
                  bench_cmp::hash_records(parsed, hash);
                  return std::optional<std::uint64_t>{hash};
                }));
#endif

        // Typed stringify benchmarks on the same pre-parsed records values.
        // simdjson has no serializer, so only Reflect, Glaze, and Jsonifier are
        // compared.
        auto reflect_rows = reflect::json::parse<
            std::vector<bench_cmp::record>>(payload);
        auto glaze_rows =
            glz::read_json<std::vector<bench_cmp::record>>(payload);
        if (!reflect_rows || !glaze_rows) {
          std::fprintf(stderr, "failed to prepare stringify inputs for records\n");
          return 1;
        }
#ifdef REFLECT_BENCH_JSONIFIER
        std::vector<bench_cmp::record> jsonifier_rows;
        if (!jsonifier_parser.parseJson(jsonifier_rows, payload)) {
          std::fprintf(stderr,
                       "failed to prepare jsonifier stringify inputs for records\n");
          return 1;
        }
#endif

        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            const std::string out =
                reflect::json::stringify(*reflect_rows);
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(out)};
          });
          const std::string sample =
              reflect::json::stringify(*reflect_rows);
          add_semantic_row("reflect typed", "typed_stringify", payload_name,
                           bytes, result,
                           bench_cmp::semantic_hash_json(sample));
        }
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            auto out = glz::write_json(*glaze_rows);
            if (!out) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(*out)};
          });
          auto sample = glz::write_json(*glaze_rows);
          std::optional<std::uint64_t> semantic;
          if (sample) {
            semantic = bench_cmp::semantic_hash_json(*sample);
          }
          add_semantic_row("glaze typed", "typed_stringify", payload_name,
                           bytes, result, semantic);
        }
#ifdef REFLECT_BENCH_JSONIFIER
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            std::string out;
            if (!jsonifier_parser.serializeJson(jsonifier_rows, out)) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(out)};
          });
          std::string sample;
          std::optional<std::uint64_t> semantic;
          if (jsonifier_parser.serializeJson(jsonifier_rows, sample)) {
            semantic = bench_cmp::semantic_hash_json(sample);
          }
          add_semantic_row("jsonifier typed", "typed_stringify", payload_name,
                           bytes, result, semantic);
        }
#endif

        std::string reflect_typed_out;
        std::string glaze_typed_out;
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            reflect::json::stringify_to(reflect_typed_out, *reflect_rows);
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(reflect_typed_out)};
          });
          add_semantic_row(
              "reflect typed", "typed_stringify_to", payload_name, bytes,
              result,
              result.ok ? bench_cmp::semantic_hash_json(reflect_typed_out)
                        : std::nullopt);
        }
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            const auto error =
                glz::write_json(*glaze_rows, glaze_typed_out);
            if (error) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(glaze_typed_out)};
          });
          add_semantic_row(
              "glaze typed", "typed_stringify_to", payload_name, bytes, result,
              result.ok ? bench_cmp::semantic_hash_json(glaze_typed_out)
                        : std::nullopt);
        }
#ifdef REFLECT_BENCH_JSONIFIER
        std::string jsonifier_typed_out;
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            if (!jsonifier_parser.serializeJson(jsonifier_rows,
                                                 jsonifier_typed_out)) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(jsonifier_typed_out)};
          });
          add_semantic_row(
              "jsonifier typed", "typed_stringify_to", payload_name, bytes,
              result,
              result.ok ? bench_cmp::semantic_hash_json(jsonifier_typed_out)
                        : std::nullopt);
        }
#endif
      }

      if (run_all_modes) {
        // DOM stringify on the same pre-parsed generic document. The measured
        // checksum is the serialized output hash; exact byte identity across
        // libraries is reported separately and a canonical semantic checksum
        // (re-parsed and hashed with sorted object keys) is verified.
        auto reflect_doc = reflect::json::parse(payload);
        glz::generic glaze_doc;
        const auto glaze_doc_error = glz::read_json(glaze_doc, payload);
        if (!reflect_doc || glaze_doc_error) {
          std::fprintf(stderr,
                       "failed to prepare DOM stringify inputs for %s\n",
                       payload_name.c_str());
          return 1;
        }
        const auto add_serialized_row =
            [&](const std::string& library, const std::string& mode,
                const bench_cmp::outcome& result,
                std::optional<std::uint64_t> semantic) {
              if (!semantic) {
                std::fprintf(
                    stderr,
                    "SEMANTIC CHECKSUM FAILED: %s / %s / %s / %s / %zu\n",
                    library.c_str(), current_tier.c_str(), mode.c_str(),
                    payload_name.c_str(), bytes);
                all_ok = false;
                return;
              }
              add_row(library, mode, payload_name, bytes, result, semantic);
            };

        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            const std::string out = reflect::json::stringify(*reflect_doc);
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(out)};
          });
          const std::string sample =
              reflect::json::stringify(*reflect_doc);
          add_serialized_row("reflect DOM", "dom_stringify", result,
                             bench_cmp::semantic_hash_json(sample));
        }
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            auto out = glz::write_json(glaze_doc);
            if (!out) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(*out)};
          });
          auto sample = glz::write_json(glaze_doc);
          std::optional<std::uint64_t> semantic;
          if (sample) {
            semantic = bench_cmp::semantic_hash_json(*sample);
          }
          add_serialized_row("glaze generic DOM", "dom_stringify", result,
                             semantic);
        }
#ifdef REFLECT_BENCH_EXT_LIBS
        {
          const auto yyjson_document = bench_cmp::parse_yyjson(payload);
          if (!yyjson_document) {
            std::fprintf(stderr,
                         "failed to prepare yyjson DOM for %s\n",
                         payload_name.c_str());
            return 1;
          }
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            std::size_t length = 0;
            char* const out =
                yyjson_write(yyjson_document.get(), YYJSON_WRITE_NOFLAG, &length);
            if (out == nullptr) {
              return std::optional<std::uint64_t>{};
            }
            const std::uint64_t hash = bench_cmp::hash_output(
                std::string_view{out, length});
            std::free(out);
            return std::optional<std::uint64_t>{hash};
          });
          std::size_t length = 0;
          char* const sample =
              yyjson_write(yyjson_document.get(), YYJSON_WRITE_NOFLAG, &length);
          std::optional<std::uint64_t> semantic;
          if (sample != nullptr) {
            semantic = bench_cmp::semantic_hash_json(
                std::string_view{sample, length});
            std::free(sample);
          }
          add_serialized_row("yyjson DOM", "dom_stringify", result, semantic);
        }
        {
          std::optional<nlohmann::ordered_json> document;
          try {
            document = bench_cmp::parse_nlohmann<nlohmann::ordered_json>(
                payload);
          } catch (...) {
            document.reset();
          }
          if (!document) {
            std::fprintf(stderr,
                         "failed to prepare nlohmann DOM for %s\n",
                         payload_name.c_str());
            return 1;
          }
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            const std::string out = document->dump();
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(out)};
          });
          const std::string sample = document->dump();
          add_serialized_row("nlohmann ordered_json", "dom_stringify", result,
                             bench_cmp::semantic_hash_json(sample));
        }
        {
          rapidjson::Document document;
          if (!bench_cmp::parse_rapidjson(document, payload)) {
            std::fprintf(stderr,
                         "failed to prepare rapidjson DOM for %s\n",
                         payload_name.c_str());
            return 1;
          }
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            rapidjson::StringBuffer buffer;
            rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
            if (!document.Accept(writer)) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{bench_cmp::hash_output(
                std::string_view{buffer.GetString(), buffer.GetSize()})};
          });
          rapidjson::StringBuffer sample_buffer;
          rapidjson::Writer<rapidjson::StringBuffer> sample_writer(
              sample_buffer);
          std::optional<std::uint64_t> semantic;
          if (document.Accept(sample_writer)) {
            semantic = bench_cmp::semantic_hash_json(std::string_view{
                sample_buffer.GetString(), sample_buffer.GetSize()});
          }
          add_serialized_row("rapidjson DOM", "dom_stringify", result,
                             semantic);
        }
#endif

        std::string reflect_out;
        std::string glaze_out;
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            reflect::json::stringify_to(reflect_out, *reflect_doc);
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(reflect_out)};
          });
          add_serialized_row(
              "reflect DOM", "dom_stringify_to", result,
              result.ok ? bench_cmp::semantic_hash_json(reflect_out)
                        : std::nullopt);
        }
        {
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            const auto error = glz::write_json(glaze_doc, glaze_out);
            if (error) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{
                bench_cmp::hash_output(glaze_out)};
          });
          add_serialized_row(
              "glaze generic DOM", "dom_stringify_to", result,
              result.ok ? bench_cmp::semantic_hash_json(glaze_out)
                        : std::nullopt);
        }
#ifdef REFLECT_BENCH_EXT_LIBS
        {
          const auto yyjson_document = bench_cmp::parse_yyjson(payload);
          if (!yyjson_document) {
            std::fprintf(stderr,
                         "failed to prepare yyjson DOM for %s\n",
                         payload_name.c_str());
            return 1;
          }
          std::vector<char> output(payload.size() * 8 + 65536, '\0');
          std::size_t output_length = 0;
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            yyjson_write_err error{};
            const std::size_t length = yyjson_write_buf(
                output.data(), output.size(), yyjson_document.get(),
                YYJSON_WRITE_NOFLAG, &error);
            if (length == 0) {
              return std::optional<std::uint64_t>{};
            }
            output_length = length;
            return std::optional<std::uint64_t>{bench_cmp::hash_output(
                std::string_view{output.data(), length})};
          });
          std::optional<std::uint64_t> semantic;
          if (result.ok && output_length != 0) {
            semantic = bench_cmp::semantic_hash_json(
                std::string_view{output.data(), output_length});
          }
          add_serialized_row("yyjson DOM", "dom_stringify_to", result,
                             semantic);
        }
        {
          rapidjson::Document document;
          if (!bench_cmp::parse_rapidjson(document, payload)) {
            std::fprintf(stderr,
                         "failed to prepare rapidjson DOM for %s\n",
                         payload_name.c_str());
            return 1;
          }
          rapidjson::StringBuffer buffer;
          rapidjson::Writer<rapidjson::StringBuffer> writer(buffer);
          const auto result = bench_cmp::measure(opts, bytes, [&]() {
            buffer.Clear();
            writer.Reset(buffer);
            if (!document.Accept(writer)) {
              return std::optional<std::uint64_t>{};
            }
            return std::optional<std::uint64_t>{bench_cmp::hash_output(
                std::string_view{buffer.GetString(), buffer.GetSize()})};
          });
          std::optional<std::uint64_t> semantic;
          if (result.ok) {
            semantic = bench_cmp::semantic_hash_json(std::string_view{
                buffer.GetString(), buffer.GetSize()});
          }
          add_serialized_row("rapidjson DOM", "dom_stringify_to", result,
                             semantic);
        }
#endif
        // Standalone string transforms are covered by the Reflect-only clean
        // benchmark; this cross-library harness does not add a Jsonifier row.
      }
    bench::gc_release_memory();
  }

  {
    std::map<std::tuple<std::string, std::string, std::string, std::size_t>,
             std::uint64_t>
        first_output;
    std::map<std::tuple<std::string, std::string, std::string, std::size_t>,
             bool>
        bytes_differ;
    for (const auto& entry : rows) {
      if (!bench_cmp::is_stringify_mode(entry.mode)) {
        continue;
      }
      const auto key =
          std::make_tuple(entry.tier, entry.mode, entry.payload, entry.bytes);
      const auto inserted =
          first_output.emplace(key, entry.timing.checksum);
      if (!inserted.second &&
          inserted.first->second != entry.timing.checksum) {
        bytes_differ[key] = true;
      }
    }
    for (auto& entry : rows) {
      if (!bench_cmp::is_stringify_mode(entry.mode)) {
        continue;
      }
      const auto key =
          std::make_tuple(entry.tier, entry.mode, entry.payload, entry.bytes);
      entry.byte_identical = bytes_differ.find(key) == bytes_differ.end();
    }
  }

  if (opts.json) {
    const std::string active_isa = bench::active_isa_name();
    const std::string requested_isa =
        opts.isa.empty() ? std::string{"auto"} : opts.isa;
    for (const auto& entry : rows) {
      std::printf(
          "{\"benchmark\":\"reflect_bench_against_libs\",\"library\":\"%s\","
          "\"tier\":\"%s\",\"label\":\"external_compare\",\"mode\":\"%s\","
          "\"payload\":\"%s\",\"isa\":\"%s\",\"requested_isa\":\"%s\","
          "\"compiler\":\"%s\",\"build_type\":\"%s\",\"arch\":\"%s\","
          "\"bytes\":%zu,\"iterations\":%d,\"warmup\":%d,\"rounds\":%d,"
          "\"pinned_cpu\":%d,\"rss_peak_bytes\":%llu,"
          "\"min_mib_per_s\":%.3f,\"median_mib_per_s\":%.3f,"
          "\"p95_mib_per_s\":%.3f,\"mean_mib_per_s\":%.3f,"
          "\"min_ns_per_op\":%.3f,\"median_ns_per_op\":%.3f,"
          "\"p95_ns_per_op\":%.3f,\"mean_ns_per_op\":%.3f,"
          "\"min_cpu_mib_per_s\":%.3f,\"median_cpu_mib_per_s\":%.3f,"
          "\"p95_cpu_mib_per_s\":%.3f,\"mean_cpu_mib_per_s\":%.3f,"
          "\"min_cpu_ns_per_op\":%.3f,\"median_cpu_ns_per_op\":%.3f,"
          "\"p95_cpu_ns_per_op\":%.3f,\"mean_cpu_ns_per_op\":%.3f,"
          "\"cv_percent\":%.3f,\"cpu_cv_percent\":%.3f,"
          "\"cpu_per_wall\":%.3f,\"stalled_iterations\":%zu,"
          "\"samples\":%d,\"checksum\":%llu,\"semantic_checksum\":%llu,"
          "\"byte_identical\":%s,\"checksum_stable\":%s}\n",
          bench_cmp::json_escape(entry.library).c_str(),
          bench_cmp::json_escape(entry.tier).c_str(),
          bench_cmp::json_escape(entry.mode).c_str(),
          bench_cmp::json_escape(entry.payload).c_str(),
          bench_cmp::json_escape(active_isa).c_str(),
          bench_cmp::json_escape(requested_isa).c_str(),
          bench_cmp::json_escape(bench::compiler_info()).c_str(),
          bench_cmp::json_escape(bench::build_type()).c_str(),
          bench_cmp::json_escape(bench::target_arch()).c_str(), entry.bytes,
          entry.iterations, opts.warmup, entry.rounds, opts.pinned_cpu,
          static_cast<unsigned long long>(entry.rss_peak_bytes),
          entry.timing.min_mib_per_s, entry.timing.median_mib_per_s,
          entry.timing.p95_mib_per_s, entry.timing.mean_mib_per_s,
          entry.timing.min_ns_per_op, entry.timing.median_ns_per_op,
          entry.timing.p95_ns_per_op, entry.timing.mean_ns_per_op,
          entry.timing.min_cpu_mib_per_s, entry.timing.median_cpu_mib_per_s,
          entry.timing.p95_cpu_mib_per_s, entry.timing.mean_cpu_mib_per_s,
          entry.timing.min_cpu_ns_per_op, entry.timing.median_cpu_ns_per_op,
          entry.timing.p95_cpu_ns_per_op, entry.timing.mean_cpu_ns_per_op,
          entry.timing.cv_percent, entry.timing.cpu_cv_percent,
          entry.timing.cpu_per_wall, entry.timing.stalled_iterations,
          entry.timing.samples,
          static_cast<unsigned long long>(entry.timing.checksum),
          static_cast<unsigned long long>(entry.semantic_checksum),
          entry.byte_identical ? "true" : "false",
          entry.timing.checksum_stable ? "true" : "false");
    }
  } else {
    std::printf(
        "\n| Tier | Bytes | Library | Mode | Payload | Median MiB/s | "
        "Median CPU MiB/s | Min ns/op | Median ns/op | P95 ns/op | CV%% | "
        "Checksum | Semantic | Bytes exact | Stable |\n");
    std::printf(
        "| --- | ---: | --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: | --- | --- |\n");
    for (const auto& entry : rows) {
      const char* bytes_exact = "-";
      if (bench_cmp::is_stringify_mode(entry.mode)) {
        bytes_exact = entry.byte_identical ? "yes" : "no";
      }
      std::printf(
          "| %s | %zu | %s | %s | %s | %.2f | %.2f | %.1f | %.1f | %.1f | %.2f | %llu | %llu | %s | %s |\n",
          entry.tier.c_str(), entry.bytes, entry.library.c_str(),
          entry.mode.c_str(), entry.payload.c_str(),
          entry.timing.median_mib_per_s, entry.timing.median_cpu_mib_per_s,
          entry.timing.min_ns_per_op, entry.timing.median_ns_per_op,
          entry.timing.p95_ns_per_op, entry.timing.cv_percent,
          static_cast<unsigned long long>(entry.timing.checksum),
          static_cast<unsigned long long>(entry.semantic_checksum),
          bytes_exact,
          entry.timing.checksum_stable ? "yes" : "no");
    }
  }
  return all_ok ? 0 : 1;
}
