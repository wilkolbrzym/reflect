#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

import reflect;

namespace json = reflect::json;

namespace {

std::string_view as_view(const std::uint8_t* data, std::size_t size) noexcept {
  return {reinterpret_cast<const char*>(data), size};
}

template <class Result>
void check_error(std::string_view input, const Result& result) {
  if (!result) {
    (void)reflect::engine::format_error(input, result.error());
  }
}

void inspect(const json::ondemand::value& value, std::size_t depth,
             std::size_t& budget) {
  if (budget == 0 || depth > 64 || !value.valid() || value.failed()) {
    return;
  }
  --budget;
  (void)value.type();
  (void)value.is_null();
  (void)value.is_bool();
  (void)value.is_number();
  (void)value.is_string();
  (void)value.is_array();
  (void)value.is_object();
  (void)value.is_scalar();
  (void)value.is_integer();
  (void)value.is_negative();
  (void)value.number_type();
  (void)value.count_elements();
  (void)value.current_depth();
  (void)value.offset();
  (void)value.source();
  (void)value.raw();
  (void)value.to_debug_string();
  (void)value.as_bool();
  (void)value.as_int64();
  (void)value.as_double();
  (void)value.as_string();
  (void)value.get_array();
  (void)value.get_object();
  (void)value.get_raw_json_string();

  if (value.is_bool()) {
    (void)value.get_bool();
  } else if (value.is_number()) {
    (void)value.get_int64();
    (void)value.get_int32();
    (void)value.get_int16();
    (void)value.get_int8();
    (void)value.get_uint64();
    (void)value.get_uint32();
    (void)value.get_uint16();
    (void)value.get_uint8();
    (void)value.get_double();
  } else if (value.is_string()) {
    (void)value.get_string();
    (void)value.raw_string();
    const auto raw = value.get_raw_json_string();
    if (raw) {
      (void)raw->is_escaped();
      (void)raw->raw();
      (void)raw->value();
    }
  } else if (value.is_array()) {
    (void)value.size();
    (void)value.empty();
    (void)value.at("/");
    (void)value.at("/0");
    (void)value.at_pointer("/0/0");
    for (json::ondemand::value element : value.elements()) {
      inspect(element, depth + 1, budget);
    }
  } else if (value.is_object()) {
    (void)value.size();
    (void)value.empty();
    (void)value.key_at(0);
    (void)value.at("/");
    (void)value.at_pointer("/a/0");
    std::size_t members = 0;
    for (auto [key, member] : value.items()) {
      if (members++ >= 256) {
        break;
      }
      (void)value.contains(key);
      (void)value.find(key);
      (void)value.find_field(key);
      (void)value.find_field_unordered(key);
      (void)value[key];
      const auto converted = value.get<int>(key);
      if (!converted) {
        (void)reflect::engine::format_error(value.source(),
                                            converted.error());
      }
      inspect(member, depth + 1, budget);
    }
  }
  (void)value.get<int>();
  (void)value.get<std::string>();
  (void)value.get<double>();
  (void)value.get<bool>();
}

void inspect_document(const json::ondemand::document& doc,
                      std::size_t& budget) {
  (void)doc.type();
  (void)doc.raw();
  (void)doc.to_debug_string();
  (void)doc.count_elements();
  (void)doc.current_depth();
  (void)doc.current_location();
  (void)doc.contains("a");
  (void)doc.find_field("a");
  (void)doc.find_field_unordered("a");
  (void)doc.get_array();
  (void)doc.get_object();
  (void)doc.get_raw_json_string();
  (void)doc.at("");
  (void)doc.at("/a");
  (void)doc.at_pointer("/a/0");
  (void)doc.get<int>();
  (void)doc.get<std::string>();
  (void)doc.get<double>();
  (void)doc.get<bool>();
  inspect(doc.root(), 0, budget);
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  const std::string_view input = as_view(data, size);
  auto parsed = json::ondemand::document::parse(input);
  check_error(input, parsed);
  if (parsed) {
    std::size_t budget = 8192;
    inspect_document(*parsed, budget);
    (void)parsed->root().at(input);
    (void)parsed->root().get<int>(input);
    (void)parsed->get<int>(input);
  }

  json::parse_options first_wins = json::parse_options{};
  first_wins.duplicates =
      reflect::engine::format::duplicate_keys::first_wins;
  const auto parsed_first = json::ondemand::document::parse(input, first_wins);
  check_error(input, parsed_first);

  json::parse_options reject = json::parse_options{};
  reject.duplicates = reflect::engine::format::duplicate_keys::reject;
  const auto parsed_reject = json::ondemand::document::parse(input, reject);
  check_error(input, parsed_reject);

  json::parse_options shallow = json::parse_options{};
  shallow.max_depth = 16;
  shallow.validate_utf8 = false;
  shallow.allow_trailing = true;
  const auto parsed_shallow =
      json::ondemand::document::parse(input, shallow);
  check_error(input, parsed_shallow);
  if (parsed_shallow) {
    std::size_t budget = 4096;
    inspect(parsed_shallow->root(), 0, budget);
  }

  auto owning = json::ondemand::parse_owning(std::string{input});
  check_error(input, owning);
  if (owning) {
    std::size_t budget = 4096;
    inspect(owning->root(), 0, budget);
    (void)owning->get<int>();
    (void)owning->get<std::string>();
  }
  const auto typed = json::ondemand::parse<int>(input);
  check_error(input, typed);
  const auto typed_string = json::ondemand::parse<std::string>(input);
  check_error(input, typed_string);
  const auto typed_double = json::ondemand::parse<double>(input);
  check_error(input, typed_double);
  return 0;
}
