#include <bit>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

import reflect;

namespace beve = reflect::beve;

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

void inspect_value(const reflect::engine::value& value, std::size_t depth,
                   std::size_t& budget) {
  if (budget == 0 || depth > 32) {
    return;
  }
  --budget;
  (void)value.valid();
  (void)value.type();
  (void)value.is_null();
  (void)value.is_bool();
  (void)value.is_number();
  (void)value.is_int64();
  (void)value.is_double();
  (void)value.is_string();
  (void)value.is_array();
  (void)value.is_object();
  (void)value.is_scalar();
  (void)value.is_negative();
  (void)value.number_type();
  (void)value.as_bool();
  (void)value.as_int64();
  (void)value.as_double();
  (void)value.as_string();
  (void)value.get_bool();
  (void)value.get_int64();
  (void)value.get_double();
  (void)value.get_string();
  (void)value.size();
  (void)value.empty();
  (void)value.contains("a");
  (void)value.contains("");
  (void)value.find("a");
  (void)value["a"];
  (void)value[std::size_t{0}];
  (void)value.key_at(0);
  if (value.is_array()) {
    const std::size_t count = value.size();
    const std::size_t limit = count < 8 ? count : 8;
    for (std::size_t index = 0; index < limit; ++index) {
      inspect_value(value[index], depth + 1, budget);
    }
    for (const reflect::engine::value element : value.elements()) {
      inspect_value(element, depth + 1, budget);
      if (budget == 0) {
        break;
      }
    }
  } else if (value.is_object()) {
    const std::size_t count = value.size();
    const std::size_t limit = count < 8 ? count : 8;
    for (std::size_t index = 0; index < limit; ++index) {
      const std::string_view key = value.key_at(index);
      (void)value.contains(key);
      (void)value.find(key);
      (void)value[key];
      inspect_value(value[index], depth + 1, budget);
    }
    for (const reflect::engine::member_view member : value.members()) {
      (void)member.key;
      inspect_value(member.value, depth + 1, budget);
      if (budget == 0) {
        break;
      }
    }
  }
}

struct byte_reader {
  const std::uint8_t* data = nullptr;
  std::size_t size = 0;
  std::size_t position = 0;

  std::uint8_t next() noexcept {
    if (position >= size) {
      return 0;
    }
    return data[position++];
  }

  std::uint64_t next_u64(std::size_t width) noexcept {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < width; ++index) {
      value |= static_cast<std::uint64_t>(next()) << (index * 8U);
    }
    return value;
  }
};

std::uint32_t build_value(reflect::engine::builder& out, byte_reader& reader,
                          std::size_t depth) {
  std::uint8_t selector = reader.next();
  if (depth >= 4) {
    selector %= 5U;
  }
  switch (selector % 7U) {
    case 0:
      return out.make_null();
    case 1:
      return out.make_bool((reader.next() & 1U) != 0U);
    case 2:
      return out.make_int64(
          static_cast<std::int64_t>(reader.next_u64(8)));
    case 3: {
      const std::uint64_t bits = reader.next_u64(8);
      return out.make_double(std::bit_cast<double>(bits));
    }
    case 4: {
      const std::size_t length = reader.next() % 16U;
      std::string text;
      text.reserve(length);
      for (std::size_t index = 0; index < length; ++index) {
        text.push_back(static_cast<char>(reader.next()));
      }
      return out.make_string(text);
    }
    case 5: {
      const std::size_t count = reader.next() % 4U;
      std::vector<std::uint32_t> elements;
      elements.reserve(count);
      for (std::size_t index = 0; index < count; ++index) {
        elements.push_back(build_value(out, reader, depth + 1));
      }
      return out.make_array(std::move(elements));
    }
    default: {
      const std::size_t count = reader.next() % 4U;
      std::vector<std::string> keys;
      keys.reserve(count);
      for (std::size_t index = 0; index < count; ++index) {
        keys.push_back("k" + std::to_string(index));
      }
      std::vector<reflect::engine::builder::object_entry> entries;
      entries.reserve(count);
      for (std::size_t index = 0; index < count; ++index) {
        entries.push_back(reflect::engine::builder::object_entry{
            keys[index], build_value(out, reader, depth + 1)});
      }
      return out.make_object(std::move(entries));
    }
  }
}

void fuzz_serializer(const std::uint8_t* data, std::size_t size) {
  byte_reader reader{data, size, 0};
  reflect::engine::builder out;
  const std::uint32_t root = build_value(out, reader, 0);
  const reflect::engine::document document = out.finish(root);
  const std::string canonical = beve::serializer::stringify(document);
  const std::string facade =
      reflect::format::stringify<beve::tag>(document);
  if (canonical != facade) {
    __builtin_trap();
  }
  reflect::engine::format::parse_options relaxed;
  relaxed.validate_utf8 = false;
  auto reparsed = beve::parser::parse(canonical, relaxed);
  if (!reparsed) {
    __builtin_trap();
  }
  if (beve::serializer::stringify(*reparsed) != canonical) {
    __builtin_trap();
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  const std::string_view input = as_view(data, size);

  auto parsed = beve::parser::parse(input);
  check_error(input, parsed);
  if (parsed) {
    std::size_t budget = 2048;
    inspect_value(parsed->root(), 0, budget);
    const std::string canonical = beve::serializer::stringify(*parsed);
    auto reparsed = beve::parser::parse(canonical);
    if (!reparsed) {
      __builtin_trap();
    }
    if (beve::serializer::stringify(*reparsed) != canonical) {
      __builtin_trap();
    }
    (void)reflect::format::stringify<beve::tag>(*parsed);
    (void)reflect::format::validate<beve::tag>(input);
    (void)reflect::json::stringify(*parsed);
  }

  reflect::engine::format::parse_options first_wins;
  first_wins.duplicates =
      reflect::engine::format::duplicate_keys::first_wins;
  auto parsed_first = beve::parser::parse(input, first_wins);
  check_error(input, parsed_first);
  if (parsed_first) {
    std::size_t budget = 1024;
    inspect_value(parsed_first->root(), 0, budget);
  }

  reflect::engine::format::parse_options reject;
  reject.duplicates = reflect::engine::format::duplicate_keys::reject;
  auto parsed_reject = beve::parser::parse(input, reject);
  check_error(input, parsed_reject);

  reflect::engine::format::parse_options relaxed;
  relaxed.max_depth = 16;
  relaxed.validate_utf8 = false;
  relaxed.allow_trailing = true;
  auto parsed_relaxed = beve::parser::parse(input, relaxed);
  check_error(input, parsed_relaxed);
  if (parsed_relaxed) {
    std::size_t budget = 1024;
    inspect_value(parsed_relaxed->root(), 0, budget);
    (void)beve::serializer::stringify(*parsed_relaxed);
  }

  auto via_format =
      reflect::format::parse<beve::tag>(input);
  check_error(input, via_format);
  if (via_format) {
    (void)beve::serializer::stringify(*via_format);
  }
  (void)reflect::format::is_valid<beve::tag>(input);

  fuzz_serializer(data, size);
  return 0;
}
