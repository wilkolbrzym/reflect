#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

import reflect;

namespace json = reflect::json;

namespace {

struct fuzz_address_t {
  std::string city;
  int zip = 0;
};

auto reflect_fields(const fuzz_address_t&) {
  return std::tuple{
      reflect::engine::field{"city", &fuzz_address_t::city},
      reflect::engine::field{"zip", &fuzz_address_t::zip},
  };
}

struct fuzz_person_t {
  std::string name;
  int age = 0;
  double score = 0.0;
  bool active = false;
  std::vector<int> scores;
  std::optional<std::string> nickname;
  fuzz_address_t address;
};

auto reflect_fields(const fuzz_person_t&) {
  return std::tuple{
      reflect::engine::field{"name", &fuzz_person_t::name},
      reflect::engine::field{"age", &fuzz_person_t::age},
      reflect::engine::field{"score", &fuzz_person_t::score},
      reflect::engine::field{"active", &fuzz_person_t::active},
      reflect::engine::field{"scores", &fuzz_person_t::scores},
      reflect::engine::field{"nickname", &fuzz_person_t::nickname},
      reflect::engine::field{"address", &fuzz_person_t::address},
  };
}

enum class fuzz_mode_t { none, fast, slow };

auto reflect_enum(const fuzz_mode_t&) {
  return std::tuple{
      reflect::engine::enum_entry{fuzz_mode_t::none, "none"},
      reflect::engine::enum_entry{fuzz_mode_t::fast, "fast"},
      reflect::engine::enum_entry{fuzz_mode_t::slow, "slow"},
  };
}

struct fuzz_base_t {
  int base_id = 0;
  std::string base_name;
};

constexpr auto reflect_fields(const fuzz_base_t&) {
  return std::tuple{
      reflect::engine::field{"base_id", &fuzz_base_t::base_id},
      reflect::engine::field{"base_name", &fuzz_base_t::base_name},
  };
}

struct fuzz_derived_t : fuzz_base_t {
  double derived_score = 0.0;
};

constexpr auto reflect_fields(const fuzz_derived_t&) {
  return std::tuple{
      reflect::engine::field{"derived_score", &fuzz_derived_t::derived_score},
  };
}

constexpr auto reflect_bases(const fuzz_derived_t&) {
  return std::tuple{reflect::engine::base<fuzz_base_t>{}};
}

struct fuzz_record_t {
  fuzz_person_t person;
  std::array<int, 2> pair_value{};
  std::map<std::string, int> tags;
  fuzz_mode_t mode = fuzz_mode_t::none;
};

auto reflect_fields(const fuzz_record_t&) {
  return std::tuple{
      reflect::engine::field{"person", &fuzz_record_t::person},
      reflect::engine::field{"pair_value", &fuzz_record_t::pair_value},
      reflect::engine::field{"tags", &fuzz_record_t::tags},
      reflect::engine::field{"mode", &fuzz_record_t::mode},
  };
}

std::string_view as_view(const std::uint8_t* data, std::size_t size) noexcept {
  return {reinterpret_cast<const char*>(data), size};
}

template <class Result>
void check_error(std::string_view input, const Result& result) {
  if (!result) {
    (void)reflect::engine::format_error(input, result.error());
  }
}

void inspect_builder(std::string_view input,
                     const std::uint8_t* data,
                     std::size_t size) {
  json::write_options options;
  options.pretty = (size > 0 && (data[0] & 1U) != 0U);
  options.sort_keys = (size > 1 && (data[1] & 1U) != 0U);
  options.escape_non_ascii = true;

  json::builder object_builder;
  object_builder.begin_object();
  object_builder.key("bytes");
  object_builder.string(input);
  object_builder.key("n");
  object_builder.integer(static_cast<std::int64_t>(size));
  object_builder.key("flag");
  object_builder.boolean(size > 0 && (data[0] & 2U) != 0U);
  object_builder.key("nothing");
  object_builder.null();
  object_builder.key("nested");
  object_builder.begin_array();
  object_builder.number(1.5);
  object_builder.string("");
  object_builder.end_array();
  object_builder.end_object();
  const auto object_text = object_builder.str(options);
  if (object_text) {
    check_error(*object_text, json::parse(*object_text));
  } else {
    (void)reflect::engine::format_error(input, object_builder.error());
  }

  const auto policy_index = size == 0 ? 0U : static_cast<unsigned>(data[0] % 3U);
  json::builder_options duplicate_options;
  duplicate_options.max_depth = 32;
  if (policy_index == 0U) {
    duplicate_options.duplicates =
        reflect::engine::format::duplicate_keys::reject;
  } else if (policy_index == 1U) {
    duplicate_options.duplicates =
        reflect::engine::format::duplicate_keys::first_wins;
  } else {
    duplicate_options.duplicates =
        reflect::engine::format::duplicate_keys::last_wins;
  }
  json::builder duplicate_builder(duplicate_options);
  duplicate_builder.begin_object();
  duplicate_builder.key("k");
  duplicate_builder.string(input);
  duplicate_builder.key("k");
  duplicate_builder.integer(7);
  duplicate_builder.end_object();
  const auto duplicate_text = duplicate_builder.str(options);
  if (duplicate_text) {
    check_error(*duplicate_text, json::parse(*duplicate_text));
  } else {
    (void)reflect::engine::format_error(input, duplicate_builder.error());
  }
}

void inspect_typed(std::string_view input) {
  const auto person = json::parse<fuzz_person_t>(input);
  check_error(input, person);
  if (person) {
    json::write_options options;
    options.escape_non_ascii = true;
    const std::string text = json::stringify(*person, options);
    check_error(text, json::parse<fuzz_person_t>(text));
    const auto document = json::to_document(*person);
    const auto round = json::from_document<fuzz_person_t>(document);
    if (!round) {
      __builtin_trap();
    }
    json::builder builder;
    builder.value(*person);
    const auto built = builder.str(options);
    if (!built) {
      __builtin_trap();
    }
    check_error(*built, json::parse<fuzz_person_t>(*built));
  }

  const auto ondemand = json::ondemand::parse<fuzz_person_t>(input);
  check_error(input, ondemand);
  if (ondemand) {
    const std::string text = json::stringify(*ondemand);
    (void)json::parse(text);
  }

  const auto derived = json::parse<fuzz_derived_t>(input);
  check_error(input, derived);
  if (derived) {
    const std::string text = json::stringify(*derived);
    check_error(text, json::parse<fuzz_derived_t>(text));
    json::builder builder;
    builder.value(*derived);
    const auto built = builder.str();
    if (!built) {
      __builtin_trap();
    }
    check_error(*built, json::parse<fuzz_derived_t>(*built));
  }
  const auto derived_ondemand =
      json::ondemand::parse<fuzz_derived_t>(input);
  check_error(input, derived_ondemand);

  const auto record = json::parse<fuzz_record_t>(input);
  check_error(input, record);
  if (record) {
    const std::string text = json::stringify(*record);
    check_error(text, json::parse<fuzz_record_t>(text));
  }

  for (const json::stream::stream_format format : {
           json::stream::stream_format::whitespace_delimited,
           json::stream::stream_format::newline_delimited,
           json::stream::stream_format::comma_delimited,
           json::stream::stream_format::comma_delimited_array,
           json::stream::stream_format::json_sequence,
       }) {
    check_error(input,
                json::stream::parse_many_typed<fuzz_person_t>(input, format));
    check_error(input,
                json::stream::parse_many_typed<fuzz_derived_t>(input, format));
    check_error(input, json::stream::parse_many_typed<int>(input, format));
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  const std::string_view input = as_view(data, size);
  inspect_builder(input, data, size);
  inspect_typed(input);
  return 0;
}
