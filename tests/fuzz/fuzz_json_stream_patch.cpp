#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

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

void inspect_stream(std::string_view input,
                    json::stream::stream_format format) {
  auto stream = json::stream::parse_many(input, format);
  for (const auto& item : stream) {
    (void)item.index();
    (void)item.offset();
    (void)item.absolute_offset(0);
    (void)item.source();
    (void)item.type();
    (void)item.root().to_debug_string();
    (void)item.get<int>();
    (void)item.get<std::string>();
    (void)item.get<double>();
    (void)item.get<bool>();
    (void)item.get<int>("a");
    (void)item.get_path<int>("/a/0");
  }
  if (stream.failed() && stream.error() != nullptr) {
    (void)reflect::engine::format_error(input, *stream.error());
  }

  check_error(input, json::validate_many(input, format));
  (void)json::is_valid_many(input, format);

  auto owning = json::stream::parse_many_owning(std::string{input}, format);
  for (const auto& item : owning) {
    (void)item.source();
    (void)item.root().to_debug_string();
    (void)item.get<int>();
  }
  if (owning.failed() && owning.error() != nullptr) {
    (void)reflect::engine::format_error(input, *owning.error());
  }

  check_error(input, json::stream::parse_many_typed<int>(input, format));
  check_error(input,
              json::stream::parse_many_typed<std::string>(input, format));
}

void inspect_patch(std::string_view input) {
  const auto applied = json::patch::apply_patch(input, input);
  check_error(input, applied);
  if (applied) {
    const std::string text = json::stringify(*applied);
    check_error(text, json::parse(text));
  }

  const auto parsed = json::parse(input);
  check_error(input, parsed);
  const auto diff = json::patch::diff_json(input, input);
  check_error(input, diff);
  if (diff) {
    const std::string patch_text = json::stringify(*diff);
    check_error(patch_text, json::parse(patch_text));
    if (parsed) {
      const auto replayed = json::patch::apply_patch(*parsed, *diff);
      if (!replayed) {
        __builtin_trap();
      }
      const std::string replay_text = json::stringify(*replayed);
      check_error(replay_text, json::parse(replay_text));
    }
    if (parsed) {
      const auto reverse = json::patch::diff(*diff, *parsed);
      check_error(input, reverse);
      if (reverse) {
        const std::string reverse_text = json::stringify(*reverse);
        (void)json::parse(reverse_text);
      }
    }
  }
}

}  // namespace

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data,
                                       std::size_t size) {
  const std::string_view input = as_view(data, size);
  inspect_stream(input,
                 json::stream::stream_format::whitespace_delimited);
  inspect_stream(input, json::stream::stream_format::newline_delimited);
  inspect_stream(input, json::stream::stream_format::comma_delimited);
  inspect_stream(input,
                 json::stream::stream_format::comma_delimited_array);
  inspect_stream(input, json::stream::stream_format::json_sequence);
  inspect_patch(input);

  const auto built = json::scanner::structural_index::build(input);
  check_error(input, built);
  if (built) {
    for (std::size_t index = 0; index < built->size(); ++index) {
      const auto& token = built->at(index);
      (void)token.kind;
      (void)token.begin;
      (void)token.end;
      (void)token.subtree_end;
      (void)token.count;
      (void)token.is_container();
      (void)token.is_string();
    }
  }
  std::string decoded;
  reflect::engine::error problem;
  (void)json::scanner::decode_string(input, 0, decoded, problem, true);
  (void)json::scanner::validate_string(input, 0, problem, true);
  return 0;
}
