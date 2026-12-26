#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::parse_options;
using reflect::engine::format::duplicate_keys;
using reflect::engine::kind;
using reflect::engine::result;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::describe;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

struct not_a_format {};

struct record {
  std::string name;
  int count = 0;
};

auto reflect_fields(const record&) {
  return std::tuple{
      reflect::engine::field{"name", &record::name},
      reflect::engine::field{"count", &record::count},
  };
}

namespace probe {

struct tag {};

inline std::string_view format_name(const tag&) { return "probe"; }

inline result<document> format_parse(
    const tag&, std::string_view input,
    reflect::engine::format::parse_options options) {
  if (options.max_depth < 1) {
    return std::unexpected<error>{
        error{0, "depth limit exceeded", error_code::max_depth}};
  }
  if (input != "ok") {
    return std::unexpected<error>{
        error{0, "expected ok", error_code::syntax}};
  }
  reflect::engine::builder out;
  return out.finish(out.make_string("ok"));
}

inline std::string format_stringify(const tag&, const document& doc) {
  if (!doc.root().is_string()) {
    return {};
  }
  return std::string{doc.root().as_string()};
}

}  // namespace probe

namespace ondemand_probes {

struct declared_only_tag {};
struct hook_only_tag {};
struct bad_document_tag {};
struct good_tag {};

struct broken_document {};

struct lazy_document {
  std::string_view input_;
  bool valid_ = false;

  bool valid() const noexcept { return valid_; }
  std::string_view input() const noexcept { return input_; }
  kind type() const noexcept { return kind::string; }
};

template <class Tag>
inline std::string_view format_name(const Tag&) {
  return "ondemand_probe";
}

template <class Tag>
inline result<document> format_parse(
    const Tag&, std::string_view input,
    reflect::engine::format::parse_options) {
  if (input != "lazy") {
    return std::unexpected<error>{
        error{0, "expected lazy", error_code::syntax}};
  }
  reflect::engine::builder out;
  return out.finish(out.make_string("lazy"));
}

template <class Tag>
inline std::string format_stringify(const Tag&, const document& doc) {
  return std::string{doc.root().as_string()};
}

inline constexpr bool format_supports_ondemand(
    const declared_only_tag&) noexcept {
  return true;
}

inline constexpr bool format_supports_ondemand(
    const bad_document_tag&) noexcept {
  return true;
}

inline constexpr bool format_supports_ondemand(const good_tag&) noexcept {
  return true;
}

inline result<lazy_document> format_ondemand_parse(
    const hook_only_tag&, std::string_view input,
    reflect::engine::format::parse_options options) {
  if (options.max_depth < 1) {
    return std::unexpected<error>{
        error{0, "depth limit exceeded", error_code::max_depth}};
  }
  if (input != "lazy") {
    return std::unexpected<error>{
        error{0, "expected lazy", error_code::syntax}};
  }
  return lazy_document{input, true};
}

inline result<lazy_document> format_ondemand_parse(
    const good_tag&, std::string_view input,
    reflect::engine::format::parse_options options) {
  return format_ondemand_parse(hook_only_tag{}, input, options);
}

[[maybe_unused]] inline result<broken_document> format_ondemand_parse(
    const bad_document_tag&, std::string_view,
    reflect::engine::format::parse_options) {
  return broken_document{};
}

template <class T>
result<T> format_ondemand_parse_typed(
    const good_tag&, std::string_view input,
    reflect::engine::format::parse_options options) {
  if (options.max_depth < 1) {
    return std::unexpected<error>{
        error{4, "depth limit exceeded", error_code::max_depth}};
  }
  if (input != "lazy") {
    return std::unexpected<error>{
        error{2, "expected lazy", error_code::syntax}};
  }
  if constexpr (std::is_same_v<T, int>) {
    return 42;
  } else {
    return T{};
  }
}

}  // namespace ondemand_probes

namespace stream_probes {

struct supported_tag {};
struct legacy_tag {};

template <class Tag>
inline std::string_view format_name(const Tag&) {
  return "stream_probe";
}

template <class Tag>
inline result<document> format_parse(
    const Tag&, std::string_view input,
    reflect::engine::format::parse_options) {
  if (input != "ok") {
    return std::unexpected<error>{
        error{0, "expected ok", error_code::syntax}};
  }
  reflect::engine::builder out;
  return out.finish(out.make_string("ok"));
}

template <class Tag>
inline std::string format_stringify(const Tag&, const document& doc) {
  return std::string{doc.root().as_string()};
}

inline result<std::size_t> format_parse_many(
    const supported_tag&, std::string_view input,
    const reflect::format::stream_options& options,
    reflect::format::document_sink& sink) {
  if (options.framing !=
      reflect::format::stream_framing::whitespace_delimited) {
    return std::unexpected<error>{
        error{0, "unsupported framing", error_code::custom}};
  }
  if (input == "ok") {
    reflect::engine::builder out;
    result<document> doc = out.finish(out.make_string("ok"));
    if (!doc) {
      return std::unexpected<error>{std::move(doc.error())};
    }
    result<void> consumed = sink.consume(*doc);
    if (!consumed) {
      return std::unexpected<error>{std::move(consumed.error())};
    }
    return std::size_t{1};
  }
  if (input.empty()) {
    return std::size_t{0};
  }
  return std::unexpected<error>{
      error{0, "expected ok", error_code::syntax}};
}

[[maybe_unused]] inline result<std::size_t> format_parse_many(
    const legacy_tag&, std::string_view,
    reflect::engine::format::parse_options,
    reflect::format::document_sink&) {
  return std::size_t{0};
}

}  // namespace stream_probes

static_assert(reflect::format::format_frontend<reflect::json::tag>);
static_assert(reflect::format::is_format_frontend_v<reflect::json::tag>);
static_assert(reflect::format::format_traits<reflect::json::tag>::frontend);
static_assert(reflect::format::format_traits<reflect::json::tag>::parse);
static_assert(reflect::format::format_traits<reflect::json::tag>::stringify);
static_assert(reflect::format::format_traits<reflect::json::tag>::validate);
static_assert(reflect::format::format_traits<reflect::json::tag>::parse_typed);
static_assert(reflect::format::format_traits<reflect::json::tag>::stringify_typed);
static_assert(reflect::format::format_traits<reflect::json::tag>::native_validate);
static_assert(reflect::format::format_traits<reflect::json::tag>::stream);
static_assert(reflect::format::format_traits<reflect::json::tag>::ondemand);
static_assert(reflect::format::native_validate_format<reflect::json::tag>);
static_assert(reflect::format::stream_format<reflect::json::tag>);
static_assert(reflect::format::ondemand_format<reflect::json::tag>);
static_assert(reflect::format::format_name<reflect::json::tag>() ==
              std::string_view{"json"});
static_assert(reflect::format::format_traits<reflect::json::tag>::name() ==
              std::string_view{"json"});
static_assert(reflect::format::format_frontend<probe::tag>);
static_assert(reflect::format::format_traits<probe::tag>::validate);
static_assert(!reflect::format::format_traits<probe::tag>::native_validate);
static_assert(!reflect::format::format_traits<probe::tag>::stream);
static_assert(!reflect::format::format_traits<probe::tag>::ondemand);
static_assert(!reflect::format::format_frontend<not_a_format>);
static_assert(!reflect::format::format_traits<not_a_format>::frontend);
static_assert(!reflect::format::format_traits<not_a_format>::parse);
static_assert(!reflect::format::format_traits<not_a_format>::stringify);
static_assert(!reflect::format::format_traits<not_a_format>::validate);
static_assert(!reflect::format::native_validate_format<not_a_format>);
static_assert(!reflect::format::stream_format<not_a_format>);
static_assert(!reflect::format::ondemand_format<not_a_format>);
static_assert(reflect::format::ondemand_document<
              reflect::json::ondemand::document>);
static_assert(std::is_same_v<
              reflect::format::ondemand_document_t<reflect::json::tag>,
              reflect::json::ondemand::document>);
static_assert(reflect::format::ondemand_typed_format<int, reflect::json::tag>);
static_assert(reflect::format::ondemand_typed_format<std::string_view,
                                                     reflect::json::tag>);
static_assert(reflect::format::ondemand_typed_format<std::string,
                                                     reflect::json::tag>);
static_assert(reflect::format::ondemand_typed_format<record,
                                                     reflect::json::tag>);
static_assert(reflect::format::ondemand_document<
              ondemand_probes::lazy_document>);
static_assert(!reflect::format::ondemand_document<
              ondemand_probes::broken_document>);
static_assert(!reflect::format::ondemand_document<int>);
static_assert(!reflect::format::ondemand_format<
              ondemand_probes::declared_only_tag>);
static_assert(!reflect::format::ondemand_format<
              ondemand_probes::hook_only_tag>);
static_assert(!reflect::format::ondemand_format<
              ondemand_probes::bad_document_tag>);
static_assert(reflect::format::ondemand_format<ondemand_probes::good_tag>);
static_assert(reflect::format::format_traits<
              ondemand_probes::good_tag>::ondemand);
static_assert(std::is_same_v<
              reflect::format::ondemand_document_t<
                  ondemand_probes::good_tag>,
              ondemand_probes::lazy_document>);
static_assert(reflect::format::ondemand_typed_format<
              int, ondemand_probes::good_tag>);
static_assert(!reflect::format::ondemand_typed_format<
              int, ondemand_probes::declared_only_tag>);
static_assert(!reflect::format::ondemand_typed_format<
              int, ondemand_probes::hook_only_tag>);
static_assert(reflect::format::stream_format<stream_probes::supported_tag>);
static_assert(reflect::format::format_traits<
              stream_probes::supported_tag>::stream);
static_assert(!reflect::format::stream_format<stream_probes::legacy_tag>);
static_assert(!reflect::format::format_traits<
              stream_probes::legacy_tag>::stream);
static_assert(reflect::format::stream_options{}.framing ==
              reflect::format::stream_framing::whitespace_delimited);
static_assert(reflect::format::stream_options{}.value_options.max_depth == 512);

void expect_same_error(const error& actual, const error& expected,
                       std::string_view context) {
  if (actual.offset != expected.offset || actual.code != expected.code ||
      actual.line != expected.line || actual.column != expected.column ||
      actual.path != expected.path ||
      std::string_view{actual.message} != std::string_view{expected.message}) {
    fail(std::string{context} + ": errors differ: got " +
         describe(actual) + " code " +
         std::to_string(static_cast<unsigned int>(actual.code)) +
         " offset " + std::to_string(actual.offset) + " line " +
         std::to_string(actual.line) + " column " +
         std::to_string(actual.column) + " path " + quote(actual.path) +
         "; expected " + describe(expected) + " code " +
         std::to_string(static_cast<unsigned int>(expected.code)) +
         " offset " + std::to_string(expected.offset) + " line " +
         std::to_string(expected.line) + " column " +
         std::to_string(expected.column) + " path " + quote(expected.path));
  }
}

void expect_parse_parity(std::string_view input,
                         const parse_options& options,
                         std::string_view context) {
  result<document> actual =
      reflect::format::parse<reflect::json::tag>(input, options);
  result<document> expected = reflect::json::parse(input, options);
  if (actual.has_value() != expected.has_value()) {
    fail(std::string{context} + ": success mismatch for " + quote(input));
  }
  if (actual) {
    check_eq(reflect::json::stringify(*actual),
             reflect::json::stringify(*expected));
  } else {
    expect_same_error(actual.error(), expected.error(), context);
  }
}

void expect_validate_parity(std::string_view input,
                            const parse_options& options,
                            std::string_view context) {
  result<void> actual = reflect::format::validate<reflect::json::tag>(input, options);
  result<void> expected = reflect::json::validate(input, options);
  if (actual.has_value() != expected.has_value()) {
    fail(std::string{context} + ": validate success mismatch for " +
         quote(input));
  }
  if (!actual) {
    expect_same_error(actual.error(), expected.error(), context);
  }
  check_eq(reflect::format::is_valid<reflect::json::tag>(input, options),
           reflect::json::is_valid(input, options));
}

void expect_ondemand_parity(std::string_view input,
                            const parse_options& options,
                            std::string_view context) {
  result<reflect::json::ondemand::document> actual =
      reflect::format::parse_ondemand<reflect::json::tag>(input, options);
  result<reflect::json::ondemand::document> expected =
      reflect::json::ondemand::parse(input, options);
  if (actual.has_value() != expected.has_value()) {
    fail(std::string{context} + ": on-demand success mismatch for " +
         quote(input));
  }
  if (!actual) {
    expect_same_error(actual.error(), expected.error(), context);
    return;
  }
  check_eq(actual->valid(), expected->valid());
  check_eq(actual->input().size(), expected->input().size());
  check(actual->input().data() == input.data(),
        "on-demand document borrows caller input");
  check(actual->type() == expected->type(), "on-demand root kind parity");
  check_eq(actual->root().raw(), expected->root().raw());
  check_eq(actual->to_debug_string(), expected->to_debug_string());
}

reflect::json::stream::stream_format json_format_for(
    reflect::format::stream_framing framing) {
  switch (framing) {
    case reflect::format::stream_framing::whitespace_delimited:
      return reflect::json::stream::stream_format::whitespace_delimited;
    case reflect::format::stream_framing::newline_delimited:
      return reflect::json::stream::stream_format::newline_delimited;
    case reflect::format::stream_framing::comma_delimited:
      return reflect::json::stream::stream_format::comma_delimited;
    case reflect::format::stream_framing::comma_delimited_array:
      return reflect::json::stream::stream_format::comma_delimited_array;
    case reflect::format::stream_framing::record_sequence:
      return reflect::json::stream::stream_format::json_sequence;
  }
  return reflect::json::stream::stream_format::whitespace_delimited;
}

reflect::json::stream::stream_options json_stream_options(
    const reflect::format::stream_options& options) {
  reflect::json::stream::stream_options out;
  out.format = json_format_for(options.framing);
  out.value_options = options.value_options;
  return out;
}

class recording_sink final : public reflect::format::document_sink {
 public:
  result<void> consume(const document& doc) override {
    if (fail_at.has_value() && consumed == *fail_at) {
      return std::unexpected<error>{
          error{0, "sink stop", error_code::custom, 0, 0, "/stop"}};
    }
    encoded.push_back(reflect::json::stringify(doc));
    ++consumed;
    return {};
  }

  std::size_t consumed = 0;
  std::vector<std::string> encoded;
  std::optional<std::size_t> fail_at;
};

struct expected_stream_result {
  std::vector<std::string> encoded;
  std::optional<error> failure;
};

expected_stream_result collect_json_stream(
    std::string_view input,
    const reflect::json::stream::stream_options& options) {
  expected_stream_result out;
  reflect::json::stream::document_stream stream =
      reflect::json::stream::parse_many(input, options);
  for (;;) {
    reflect::json::stream::document_stream::next_type next = stream.next();
    if (!next) {
      out.failure = next.error();
      break;
    }
    if (!*next) {
      break;
    }
    const reflect::json::stream::stream_document& item = **next;
    result<document> parsed =
        reflect::json::parser::parse(item.source(), options.value_options);
    if (!parsed) {
      error problem = parsed.error();
      problem.offset += item.offset();
      problem.line = 0;
      problem.column = 0;
      std::string path = "/" + std::to_string(item.index());
      if (!problem.path.empty()) {
        if (problem.path.front() != '/') {
          path += '/';
        }
        path += problem.path;
      }
      problem.path = std::move(path);
      reflect::engine::locate_error(input, problem);
      out.failure = std::move(problem);
      break;
    }
    out.encoded.push_back(reflect::json::stringify(*parsed));
  }
  return out;
}

void expect_stream_parity(std::string_view input,
                          const reflect::format::stream_options& options,
                          std::string_view context) {
  recording_sink sink;
  result<std::size_t> count =
      reflect::format::parse_many<reflect::json::tag>(input, sink, options);
  expected_stream_result expected =
      collect_json_stream(input, json_stream_options(options));
  if (count.has_value() != !expected.failure.has_value()) {
    fail(std::string{context} + ": stream success mismatch for " +
         quote(input));
  }
  if (!count) {
    if (!expected.failure.has_value()) {
      fail(std::string{context} + ": unexpected generic stream error");
    } else {
      expect_same_error(count.error(), *expected.failure, context);
    }
  } else {
    check_eq(*count, expected.encoded.size());
  }
  check_eq(sink.encoded.size(), expected.encoded.size());
  for (std::size_t index = 0;
       index < sink.encoded.size() && index < expected.encoded.size();
       ++index) {
    check_eq(sink.encoded[index], expected.encoded[index]);
  }
}

class collecting_sink final : public reflect::format::document_sink {
 public:
  result<void> consume(const document& doc) override {
    if (fail_at.has_value() && consumed == *fail_at) {
      return std::unexpected<error>{
          error{0, "sink stop", error_code::custom, 0, 0, "/stop"}};
    }
    if (doc.root().is_int64()) {
      integers.push_back(doc.root().as_int64());
    }
    if (doc.root().is_object() && doc.root().contains("a")) {
      object_a = doc.root()["a"].as_int64();
    }
    ++consumed;
    return {};
  }

  std::size_t consumed = 0;
  std::vector<std::int64_t> integers;
  std::optional<std::int64_t> object_a;
  std::optional<std::size_t> fail_at;
};

// @test format.api.traits
[[maybe_unused]] static const registrar test_format_api_traits{
    "format.api.traits", [] {
      check(reflect::format::format_traits<reflect::json::tag>::frontend,
            "json tag is a frontend");
      check(reflect::format::format_traits<reflect::json::tag>::parse,
            "json supports generic parse");
      check(reflect::format::format_traits<reflect::json::tag>::stringify,
            "json supports generic stringify");
      check(reflect::format::format_traits<reflect::json::tag>::validate,
            "json supports generic validate");
      check(reflect::format::format_traits<reflect::json::tag>::parse_typed,
            "json supports generic typed parse");
      check(reflect::format::format_traits<reflect::json::tag>::stringify_typed,
            "json supports generic typed stringify");
      check(reflect::format::format_traits<reflect::json::tag>::native_validate,
            "json provides the native validate hook");
      check(reflect::format::format_traits<reflect::json::tag>::stream,
            "json provides the stream hook");
      check(reflect::format::format_traits<reflect::json::tag>::ondemand,
            "json declares on-demand support");
      check_eq(reflect::format::format_traits<reflect::json::tag>::name(),
               std::string_view{"json"});
      check_eq(reflect::format::format_name<reflect::json::tag>(),
               std::string_view{"json"});
      check_eq(reflect::format::format_traits<probe::tag>::name(),
               std::string_view{"probe"});
      check_eq(reflect::format::format_name<probe::tag>(),
               std::string_view{"probe"});
      check_eq(reflect::format::format_traits<not_a_format>::name(),
               std::string_view{});
      check(!reflect::format::format_traits<not_a_format>::frontend,
            "non-frontend has no capabilities");
    }};

// @test format.api.concepts
[[maybe_unused]] static const registrar test_format_api_concepts{
    "format.api.concepts", [] {
      check(reflect::format::format_frontend<reflect::json::tag>,
            "json satisfies format_frontend");
      check(reflect::format::native_validate_format<reflect::json::tag>,
            "json satisfies native_validate_format");
      check(reflect::format::stream_format<reflect::json::tag>,
            "json satisfies stream_format");
      check(reflect::format::ondemand_format<reflect::json::tag>,
            "json satisfies ondemand_format");
      check(reflect::format::format_frontend<probe::tag>,
            "probe satisfies format_frontend");
      check(!reflect::format::native_validate_format<probe::tag>,
            "probe has no native validate hook");
      check(!reflect::format::stream_format<probe::tag>,
            "probe has no stream hook");
      check(!reflect::format::ondemand_format<probe::tag>,
            "probe does not declare on-demand support");
      check(!reflect::format::format_frontend<not_a_format>,
            "plain type is rejected by format_frontend");
      check(!reflect::format::native_validate_format<not_a_format>,
            "plain type has no native validate");
      check(!reflect::format::stream_format<not_a_format>,
            "plain type has no stream hook");
      check(!reflect::format::ondemand_format<not_a_format>,
            "plain type has no on-demand support");
    }};

// @test format.api.parse_parity
[[maybe_unused]] static const registrar test_format_api_parse_parity{
    "format.api.parse_parity", [] {
      const std::string_view sample =
          R"({"name":"Ada","age":37,"tags":["a","b"],"active":true,"nested":{"x":null}})";
      expect_parse_parity(sample, {}, "sample parse");
      result<document> parsed =
          reflect::format::parse<reflect::json::tag>(sample);
      check(parsed.has_value(), "generic parse succeeds");
      check_eq(parsed->root()["name"].as_string(),
               std::string_view{"Ada"});
      check_eq(parsed->root()["age"].as_int64(), std::int64_t{37});
      check_eq(parsed->root()["nested"]["x"].is_null(), true);
      expect_parse_parity("", {}, "empty input");
      expect_parse_parity("{\"a\":", {}, "truncated object");
      expect_parse_parity("[1,2,]", {}, "trailing comma");
      expect_parse_parity("{\"a\":1} tail", {}, "trailing data");
    }};

// @test format.api.parse_options_forwarding
[[maybe_unused]] static const registrar test_format_api_parse_options_forwarding{
    "format.api.parse_options_forwarding", [] {
      parse_options shallow;
      shallow.max_depth = 2;
      expect_parse_parity("{\"a\":{\"b\":{\"c\":1}}}", shallow,
                          "max_depth rejected");
      expect_parse_parity("{\"a\":{\"b\":1}}", shallow, "max_depth accepted");

      parse_options trailing;
      trailing.allow_trailing = true;
      expect_parse_parity("{\"a\":1} trailing", trailing,
                          "allow_trailing accepted");
      result<document> accepted =
          reflect::format::parse<reflect::json::tag>("{\"a\":1} tail", trailing);
      check(accepted.has_value(), "generic parse forwards allow_trailing");
      check_eq(accepted->root()["a"].as_int64(), std::int64_t{1});

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_parse_parity("{\"a\":1,\"a\":2}", reject,
                          "duplicate reject policy");
      result<document> duplicate =
          reflect::format::parse<reflect::json::tag>("{\"a\":1,\"a\":2}",
                                                     reject);
      check(!duplicate.has_value(), "duplicate reject fails");
      check_eq(duplicate.error().code, error_code::duplicate_key);

      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      result<document> first_doc =
          reflect::format::parse<reflect::json::tag>("{\"a\":1,\"a\":2}", first);
      check(first_doc.has_value(), "first_wins parses");
      check_eq(first_doc->root()["a"].as_int64(), std::int64_t{1});

      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      result<document> last_doc =
          reflect::format::parse<reflect::json::tag>("{\"a\":1,\"a\":2}", last);
      check(last_doc.has_value(), "last_wins parses");
      check_eq(last_doc->root()["a"].as_int64(), std::int64_t{2});

      std::string raw_non_ascii = "{\"s\":\"";
      raw_non_ascii.push_back(static_cast<char>(0xFF));
      raw_non_ascii += "\"}";
      parse_options strict_utf8;
      expect_parse_parity(raw_non_ascii, strict_utf8, "invalid utf8 rejected");
      parse_options relaxed_utf8;
      relaxed_utf8.validate_utf8 = false;
      expect_parse_parity(raw_non_ascii, relaxed_utf8,
                          "validate_utf8 false accepted");
    }};

// @test format.api.stringify_parity
[[maybe_unused]] static const registrar test_format_api_stringify_parity{
    "format.api.stringify_parity", [] {
      result<document> parsed = reflect::format::parse<reflect::json::tag>(
          R"({"name":"Ada","age":37,"tags":["a","b"]})");
      check(parsed.has_value(), "parse succeeds");
      check_eq(reflect::format::stringify<reflect::json::tag>(*parsed),
               reflect::json::stringify(*parsed));

      const record input{"Ada", 37};
      const std::string encoded =
          reflect::format::stringify_typed<record, reflect::json::tag>(input);
      check_eq(encoded, reflect::json::stringify(input));
      check_eq(encoded, std::string{R"({"name":"Ada","count":37})"});
    }};

// @test format.api.typed_roundtrip
[[maybe_unused]] static const registrar test_format_api_typed_roundtrip{
    "format.api.typed_roundtrip", [] {
      const record input{"Grace", 85};
      const std::string encoded =
          reflect::format::stringify_typed<record, reflect::json::tag>(input);
      result<record> parsed =
          reflect::format::parse_typed<record, reflect::json::tag>(encoded);
      check(parsed.has_value(), "generic typed parse succeeds");
      check_eq(parsed->name, input.name);
      check_eq(parsed->count, input.count);

      result<record> existing = reflect::json::parse<record>(encoded);
      check(existing.has_value(), "existing typed parse succeeds");
      check_eq(parsed->name, existing->name);
      check_eq(parsed->count, existing->count);

      result<record> actual_syntax =
          reflect::format::parse_typed<record, reflect::json::tag>(
              "{\"name\":\"Ada\",");
      result<record> expected_syntax =
          reflect::json::parse<record>("{\"name\":\"Ada\",");
      check(!actual_syntax.has_value() && !expected_syntax.has_value(),
            "both typed paths reject malformed input");
      expect_same_error(actual_syntax.error(), expected_syntax.error(),
                        "typed syntax error parity");

      result<record> actual_missing =
          reflect::format::parse_typed<record, reflect::json::tag>(
              "{\"name\":\"Ada\"}");
      result<record> expected_missing =
          reflect::json::parse<record>("{\"name\":\"Ada\"}");
      check(!actual_missing.has_value() && !expected_missing.has_value(),
            "both typed paths reject missing field");
      expect_same_error(actual_missing.error(), expected_missing.error(),
                        "typed missing field parity");
      check_eq(actual_missing.error().code, error_code::missing_field);
    }};

// @test format.api.validate_parity
[[maybe_unused]] static const registrar test_format_api_validate_parity{
    "format.api.validate_parity", [] {
      expect_validate_parity(R"({"a":1,"b":[true,null]})", {},
                             "valid document");
      expect_validate_parity("", {}, "empty input");
      expect_validate_parity("{\"a\":}", {}, "syntax error");
      expect_validate_parity("[1,2] trailing", {}, "trailing data");
      expect_validate_parity("{\"a\":1,\"a\":2}", {},
                             "duplicate default policy");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_validate_parity("{\"a\":1,\"a\":2}", reject,
                             "duplicate reject policy");
      parse_options shallow;
      shallow.max_depth = 1;
      expect_validate_parity("{\"a\":{\"b\":1}}", shallow,
                             "max_depth policy");

      result<void> number_range =
          reflect::format::validate<reflect::json::tag>("1e999999");
      result<void> existing_range = reflect::json::validate("1e999999");
      check(number_range.has_value() == existing_range.has_value(),
            "native validate matches scanner number-range behavior");
      check(number_range.has_value(), "scanner validation accepts huge exponent");
      result<document> dom = reflect::format::parse<reflect::json::tag>("1e999999");
      check(!dom.has_value(), "DOM parse rejects out-of-range number");
      check_eq(dom.error().code, error_code::number_out_of_range);
    }};

// @test format.api.stream_parse_many
[[maybe_unused]] static const registrar test_format_api_stream_parse_many{
    "format.api.stream_parse_many", [] {
      collecting_sink sink;
      result<std::size_t> count = reflect::format::parse_many<reflect::json::tag>(
          "1 2 {\"a\":3}", sink);
      check(count.has_value(), "whitespace-delimited stream parses");
      check_eq(*count, std::size_t{3});
      check_eq(sink.consumed, std::size_t{3});
      check_eq(sink.integers.size(), std::size_t{2});
      check_eq(sink.integers[0], std::int64_t{1});
      check_eq(sink.integers[1], std::int64_t{2});
      check(sink.object_a.has_value(), "object document was delivered");
      check_eq(*sink.object_a, std::int64_t{3});

      collecting_sink empty_sink;
      result<std::size_t> empty = reflect::format::parse_many<reflect::json::tag>(
          "   ", empty_sink);
      check(empty.has_value(), "empty stream succeeds");
      check_eq(*empty, std::size_t{0});

      collecting_sink error_sink;
      result<std::size_t> failed = reflect::format::parse_many<reflect::json::tag>(
          "1 x", error_sink);
      check(!failed.has_value(), "malformed stream fails");
      check_eq(error_sink.consumed, std::size_t{1});

      reflect::json::stream::document_stream expected_stream =
          reflect::json::stream::parse_many("1 x");
      std::optional<error> expected_error;
      for (;;) {
        auto next = expected_stream.next();
        if (!next) {
          expected_error = next.error();
          break;
        }
        if (!*next) {
          break;
        }
      }
      check(expected_error.has_value(), "existing stream fails");
      expect_same_error(failed.error(), *expected_error,
                        "stream framing error parity");

      collecting_sink value_error_sink;
      result<std::size_t> value_failed =
          reflect::format::parse_many<reflect::json::tag>(
              "1\n\n  1e999999", value_error_sink);
      check(!value_failed.has_value(), "malformed value fails");
      check_eq(value_error_sink.consumed, std::size_t{1});
      check_eq(value_failed.error().code, error_code::number_out_of_range);
      check_eq(value_failed.error().offset, std::size_t{5});
      check_eq(value_failed.error().line, std::uint32_t{3});
      check_eq(value_failed.error().column, std::uint32_t{3});
      check_eq(value_failed.error().path, std::string{"/1"});

      collecting_sink stopping_sink;
      stopping_sink.fail_at = 1;
      result<std::size_t> stopped =
          reflect::format::parse_many<reflect::json::tag>("1 2 3", stopping_sink);
      check(!stopped.has_value(), "sink failure stops parse_many");
      check_eq(stopped.error().code, error_code::custom);
      check_eq(stopped.error().path, std::string{"/stop"});
      check_eq(stopping_sink.consumed, std::size_t{1});
    }};

// @test format.api.fallback_validate
[[maybe_unused]] static const registrar test_format_api_fallback_validate{
    "format.api.fallback_validate", [] {
      check(reflect::format::validate<probe::tag>("ok").has_value(),
            "fallback validation accepts valid probe input");
      check(reflect::format::is_valid<probe::tag>("ok"),
            "is_valid delegates to fallback validation");
      result<void> invalid = reflect::format::validate<probe::tag>("nope");
      result<document> parse_error = reflect::format::parse<probe::tag>("nope");
      check(!invalid.has_value(), "fallback validation rejects invalid input");
      check(!parse_error.has_value(), "probe parse rejects invalid input");
      expect_same_error(invalid.error(), parse_error.error(),
                        "fallback validation error parity");
      check(!reflect::format::is_valid<probe::tag>("nope"),
            "is_valid reports invalid probe input");

      parse_options shallow;
      shallow.max_depth = 0;
      result<void> depth = reflect::format::validate<probe::tag>("ok", shallow);
      check(!depth.has_value(), "fallback validation forwards options");
      check_eq(depth.error().code, error_code::max_depth);

      result<document> parsed = reflect::format::parse<probe::tag>("ok");
      check(parsed.has_value(), "probe parse succeeds");
      check_eq(reflect::format::stringify<probe::tag>(*parsed),
               std::string{"ok"});
    }};

// @test format.api.ondemand_parse_parity
[[maybe_unused]] static const registrar test_format_api_ondemand_parse_parity{
    "format.api.ondemand_parse_parity", [] {
      const std::string_view sample =
          R"({"name":"Ada","age":37,"tags":["a","b"],"active":true,"nested":{"x":null}})";
      expect_ondemand_parity(sample, {}, "sample object");
      expect_ondemand_parity("42", {}, "integer");
      expect_ondemand_parity("\"text\"", {}, "string");
      expect_ondemand_parity("[1,2,3]", {}, "array");
      expect_ondemand_parity("null", {}, "null");
      expect_ondemand_parity("", {}, "empty input");
      expect_ondemand_parity("{\"a\":", {}, "truncated object");
      expect_ondemand_parity("[1,2,]", {}, "trailing comma");
      expect_ondemand_parity("{\"a\":1} tail", {}, "trailing data");

      parse_options trailing;
      trailing.allow_trailing = true;
      expect_ondemand_parity("{\"a\":1} tail", trailing,
                             "allow_trailing accepted");

      parse_options shallow;
      shallow.max_depth = 2;
      expect_ondemand_parity("{\"a\":{\"b\":{\"c\":1}}}", shallow,
                             "max_depth rejected");
      expect_ondemand_parity("{\"a\":{\"b\":1}}", shallow,
                             "max_depth accepted");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      expect_ondemand_parity("{\"a\":1,\"a\":2}", reject,
                             "duplicate reject policy");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      expect_ondemand_parity("{\"a\":1,\"a\":2}", first,
                             "duplicate first_wins policy");
      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      expect_ondemand_parity("{\"a\":1,\"a\":2}", last,
                             "duplicate last_wins policy");

      std::string raw_non_ascii = "{\"s\":\"";
      raw_non_ascii.push_back(static_cast<char>(0xFF));
      raw_non_ascii += "\"}";
      parse_options strict_utf8;
      expect_ondemand_parity(raw_non_ascii, strict_utf8,
                             "invalid utf8 rejected");
      parse_options relaxed_utf8;
      relaxed_utf8.validate_utf8 = false;
      expect_ondemand_parity(raw_non_ascii, relaxed_utf8,
                             "validate_utf8 false accepted");

      result<reflect::json::ondemand::document> doc =
          reflect::format::parse_ondemand<reflect::json::tag>(sample);
      check(doc.has_value(), "generic on-demand parse succeeds");
      check_eq(doc->get<std::string>("name").value_or(""),
               std::string{"Ada"});
      check_eq(doc->get_path<int>("/nested/x").has_value(), false);
      check_eq(doc->get<int>("age").value_or(-1), 37);
    }};

// @test format.api.ondemand_typed_parity
[[maybe_unused]] static const registrar test_format_api_ondemand_typed_parity{
    "format.api.ondemand_typed_parity", [] {
      const std::string_view input = R"({"name":"Ada","count":37})";
      result<record> actual =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              input);
      result<record> expected =
          reflect::json::ondemand::parse<record>(input);
      check(actual.has_value() && expected.has_value(),
            "typed on-demand record parse succeeds");
      check_eq(actual->name, expected->name);
      check_eq(actual->count, expected->count);

      result<record> missing_actual =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              "{\"name\":\"Ada\"}");
      result<record> missing_expected =
          reflect::json::ondemand::parse<record>("{\"name\":\"Ada\"}");
      check(!missing_actual.has_value() && !missing_expected.has_value(),
            "typed on-demand rejects missing field");
      expect_same_error(missing_actual.error(), missing_expected.error(),
                        "typed on-demand missing field parity");
      check_eq(missing_actual.error().code, error_code::missing_field);

      result<record> syntax_actual =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              "{\"name\":\"Ada\",");
      result<record> syntax_expected =
          reflect::json::ondemand::parse<record>("{\"name\":\"Ada\",");
      check(!syntax_actual.has_value() && !syntax_expected.has_value(),
            "typed on-demand rejects malformed input");
      expect_same_error(syntax_actual.error(), syntax_expected.error(),
                        "typed on-demand syntax error parity");

      result<record> type_actual =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              "{\"name\":42,\"count\":37}");
      result<record> type_expected = reflect::json::ondemand::parse<record>(
          "{\"name\":42,\"count\":37}");
      check(!type_actual.has_value() && !type_expected.has_value(),
            "typed on-demand rejects field type mismatch");
      expect_same_error(type_actual.error(), type_expected.error(),
                        "typed on-demand field mismatch parity");

      parse_options shallow;
      shallow.max_depth = 0;
      result<record> depth_actual =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              input, shallow);
      result<record> depth_expected =
          reflect::json::ondemand::parse<record>(input, shallow);
      check(!depth_actual.has_value() && !depth_expected.has_value(),
            "typed on-demand forwards max_depth");
      expect_same_error(depth_actual.error(), depth_expected.error(),
                        "typed on-demand depth option parity");

      result<int> int_actual =
          reflect::format::parse_ondemand_typed<int, reflect::json::tag>("42");
      result<int> int_expected = reflect::json::ondemand::parse<int>("42");
      check(int_actual.has_value() && int_expected.has_value(),
            "typed on-demand scalar succeeds");
      check_eq(*int_actual, *int_expected);
      result<int> int_bad_actual =
          reflect::format::parse_ondemand_typed<int, reflect::json::tag>("x");
      result<int> int_bad_expected = reflect::json::ondemand::parse<int>("x");
      check(!int_bad_actual.has_value() && !int_bad_expected.has_value(),
            "typed on-demand scalar rejects invalid input");
      expect_same_error(int_bad_actual.error(), int_bad_expected.error(),
                        "typed on-demand scalar error parity");

      const std::string raw = "\"hello\"";
      result<std::string_view> view_actual =
          reflect::format::parse_ondemand_typed<std::string_view,
                                                reflect::json::tag>(raw);
      result<std::string_view> view_expected =
          reflect::json::ondemand::parse<std::string_view>(raw);
      check(view_actual.has_value() && view_expected.has_value(),
            "typed on-demand string_view succeeds");
      check_eq(*view_actual, *view_expected);
      check(view_actual->data() == raw.data() + 1,
            "typed on-demand string_view is zero-copy into caller input");

      const std::string escaped = "\"a\\nb\"";
      result<std::string_view> escaped_actual =
          reflect::format::parse_ondemand_typed<std::string_view,
                                                reflect::json::tag>(escaped);
      result<std::string_view> escaped_expected =
          reflect::json::ondemand::parse<std::string_view>(escaped);
      check(!escaped_actual.has_value() && !escaped_expected.has_value(),
            "typed on-demand string_view rejects escaped strings");
      expect_same_error(escaped_actual.error(), escaped_expected.error(),
                        "typed on-demand string_view error parity");
      check_eq(escaped_actual.error().code, error_code::type_mismatch);

      const std::string decoded_actual =
          reflect::format::parse_ondemand_typed<std::string,
                                                reflect::json::tag>(escaped)
              .value_or("");
      const std::string decoded_expected =
          reflect::json::ondemand::parse<std::string>(escaped).value_or("");
      check_eq(decoded_actual, decoded_expected);
      check_eq(decoded_actual, std::string{"a\nb"});
    }};

// @test format.api.ondemand_lifetime
[[maybe_unused]] static const registrar test_format_api_ondemand_lifetime{
    "format.api.ondemand_lifetime", [] {
      std::string storage = R"({"name":"Ada","count":37})";
      result<reflect::json::ondemand::document> doc =
          reflect::format::parse_ondemand<reflect::json::tag>(storage);
      check(doc.has_value(), "borrowed on-demand parse succeeds");
      check(doc->input().data() == storage.data(),
            "on-demand document borrows caller storage");
      check_eq(doc->input().size(), storage.size());
      check_eq(doc->get<std::string>("name").value_or(""),
               std::string{"Ada"});

      std::string source = R"({"name":"Grace","count":85})";
      result<record> typed =
          reflect::format::parse_ondemand_typed<record, reflect::json::tag>(
              source);
      check(typed.has_value(), "typed on-demand parse succeeds");
      source.assign("{\"name\":\"Changed\",\"count\":0}");
      check_eq(typed->name, std::string{"Grace"});
      check_eq(typed->count, 85);
    }};

// @test format.api.ondemand_probe_adapter
[[maybe_unused]] static const registrar test_format_api_ondemand_probe_adapter{
    "format.api.ondemand_probe_adapter", [] {
      result<ondemand_probes::lazy_document> lazy =
          reflect::format::parse_ondemand<ondemand_probes::good_tag>("lazy");
      check(lazy.has_value(), "probe on-demand parse succeeds");
      check(lazy->valid(), "probe on-demand document is valid");
      check_eq(lazy->input(), std::string_view{"lazy"});
      check(lazy->type() == kind::string, "probe on-demand kind forwarded");

      result<ondemand_probes::lazy_document> invalid =
          reflect::format::parse_ondemand<ondemand_probes::good_tag>("nope");
      check(!invalid.has_value(), "probe on-demand rejects invalid input");
      expect_same_error(
          invalid.error(),
          error{0, "expected lazy", error_code::syntax}, "probe error");

      parse_options shallow;
      shallow.max_depth = 0;
      result<ondemand_probes::lazy_document> depth =
          reflect::format::parse_ondemand<ondemand_probes::good_tag>("lazy",
                                                                     shallow);
      check(!depth.has_value(), "probe on-demand forwards options");
      expect_same_error(
          depth.error(),
          error{0, "depth limit exceeded", error_code::max_depth},
          "probe option error");

      result<int> typed =
          reflect::format::parse_ondemand_typed<
              int, ondemand_probes::good_tag>("lazy");
      check(typed.has_value(), "probe typed on-demand parse succeeds");
      check_eq(*typed, 42);
      result<int> typed_bad =
          reflect::format::parse_ondemand_typed<
              int, ondemand_probes::good_tag>("nope");
      check(!typed_bad.has_value(), "probe typed on-demand rejects input");
      expect_same_error(
          typed_bad.error(),
          error{2, "expected lazy", error_code::syntax},
          "probe typed error");
    }};

// @test format.api.stream_framing_modes
[[maybe_unused]] static const registrar test_format_api_stream_framing_modes{
    "format.api.stream_framing_modes", [] {
      struct framing_case {
        reflect::format::stream_framing framing;
        std::string_view input;
      };
      const std::vector<framing_case> cases = {
          {reflect::format::stream_framing::whitespace_delimited,
           R"({"a":1} [2,3] "x")"},
          {reflect::format::stream_framing::newline_delimited,
           "{\"a\":1}\n[2,3]\n\n\"x\"\n"},
          {reflect::format::stream_framing::comma_delimited,
           "{\"a\":1}, [2,3], \"x\""},
          {reflect::format::stream_framing::comma_delimited_array,
           "[{\"a\":1}, [2,3], \"x\"]"},
          {reflect::format::stream_framing::record_sequence,
           "\x1e{\"a\":1}\n\x1e[2,3]\n\x1e\"x\"\n"},
      };
      for (const framing_case& entry : cases) {
        reflect::format::stream_options options;
        options.framing = entry.framing;
        recording_sink sink;
        result<std::size_t> count =
            reflect::format::parse_many<reflect::json::tag>(entry.input, sink,
                                                           options);
        check(count.has_value(), "framing mode succeeds");
        check_eq(*count, std::size_t{3});
        check_eq(sink.consumed, std::size_t{3});
        check_eq(sink.encoded.size(), std::size_t{3});
        if (sink.encoded.size() == 3) {
          check_eq(sink.encoded[0], std::string{"{\"a\":1}"});
          check_eq(sink.encoded[1], std::string{"[2,3]"});
          check_eq(sink.encoded[2], std::string{"\"x\""});
        }
        expect_stream_parity(entry.input, options, "framing mode parity");
      }

      struct empty_case {
        reflect::format::stream_framing framing;
        std::string_view input;
      };
      const std::vector<empty_case> empty_cases = {
          {reflect::format::stream_framing::whitespace_delimited, "   "},
          {reflect::format::stream_framing::newline_delimited, " \n\t\n"},
          {reflect::format::stream_framing::comma_delimited, "   \n\t"},
          {reflect::format::stream_framing::comma_delimited_array, " [ ] "},
          {reflect::format::stream_framing::record_sequence, " \n\t"},
      };
      for (const empty_case& entry : empty_cases) {
        reflect::format::stream_options options;
        options.framing = entry.framing;
        recording_sink sink;
        result<std::size_t> count =
            reflect::format::parse_many<reflect::json::tag>(entry.input, sink,
                                                           options);
        check(count.has_value(), "empty framing stream succeeds");
        check_eq(*count, std::size_t{0});
        check_eq(sink.consumed, std::size_t{0});
        expect_stream_parity(entry.input, options, "empty framing parity");
      }
    }};

// @test format.api.stream_options_forwarding
[[maybe_unused]] static const registrar test_format_api_stream_options_forwarding{
    "format.api.stream_options_forwarding", [] {
      recording_sink default_sink;
      result<std::size_t> default_count =
          reflect::format::parse_many<reflect::json::tag>("1 2 3",
                                                          default_sink);
      check(default_count.has_value(), "default whitespace framing succeeds");
      check_eq(*default_count, std::size_t{3});
      expect_stream_parity("1 2 3", reflect::format::stream_options{},
                           "default stream_options parity");

      parse_options shallow;
      shallow.max_depth = 0;
      recording_sink shallow_sink;
      result<std::size_t> shallow_failed =
          reflect::format::parse_many<reflect::json::tag>(
              "1 {\"a\":1}", shallow_sink, shallow);
      reflect::format::stream_options shallow_options;
      shallow_options.value_options = shallow;
      expected_stream_result shallow_expected =
          collect_json_stream("1 {\"a\":1}",
                              json_stream_options(shallow_options));
      check(!shallow_failed.has_value(),
            "parse_options overload rejects deep document");
      check(shallow_expected.failure.has_value(),
            "expected stream rejects deep document");
      if (shallow_expected.failure.has_value()) {
        expect_same_error(shallow_failed.error(), *shallow_expected.failure,
                          "parse_options forwarding parity");
      }
      check_eq(shallow_sink.consumed, std::size_t{1});

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      reflect::format::stream_options reject_options;
      reject_options.framing =
          reflect::format::stream_framing::comma_delimited;
      reject_options.value_options = reject;
      expect_stream_parity("{\"a\":1}, {\"a\":1,\"a\":2}", reject_options,
                           "comma framing duplicate reject");
      reflect::format::stream_options last_options = reject_options;
      last_options.value_options.duplicates = duplicate_keys::last_wins;
      expect_stream_parity("{\"a\":1}, {\"a\":1,\"a\":2}", last_options,
                           "comma framing duplicate last_wins");

      recording_sink comma_sink;
      reflect::format::stream_options comma_options;
      comma_options.framing = reflect::format::stream_framing::comma_delimited;
      result<std::size_t> comma_count =
          reflect::format::parse_many<reflect::json::tag>("1,2", comma_sink,
                                                         comma_options);
      check(comma_count.has_value(), "comma framing parses comma input");
      check_eq(*comma_count, std::size_t{2});
      recording_sink whitespace_comma_sink;
      result<std::size_t> whitespace_comma =
          reflect::format::parse_many<reflect::json::tag>(
              "1,2", whitespace_comma_sink);
      check(!whitespace_comma.has_value(),
            "whitespace framing rejects comma input");

      recording_sink array_sink;
      reflect::format::stream_options array_options;
      array_options.framing =
          reflect::format::stream_framing::comma_delimited_array;
      result<std::size_t> array_count =
          reflect::format::parse_many<reflect::json::tag>("[1,2]", array_sink,
                                                         array_options);
      check(array_count.has_value(), "array framing yields elements");
      check_eq(*array_count, std::size_t{2});
      recording_sink whitespace_array_sink;
      result<std::size_t> whitespace_array =
          reflect::format::parse_many<reflect::json::tag>(
              "[1,2]", whitespace_array_sink);
      check(whitespace_array.has_value(), "whitespace framing arrays");
      check_eq(*whitespace_array, std::size_t{1});

      reflect::format::stream_options newline_options;
      newline_options.framing =
          reflect::format::stream_framing::newline_delimited;
      recording_sink newline_sink;
      result<std::size_t> newline_count =
          reflect::format::parse_many<reflect::json::tag>(
              "1\n2", newline_sink, newline_options);
      check(newline_count.has_value(), "newline framing parses lines");
      check_eq(*newline_count, std::size_t{2});

      reflect::format::stream_options sequence_options;
      sequence_options.framing =
          reflect::format::stream_framing::record_sequence;
      recording_sink sequence_sink;
      result<std::size_t> sequence_count =
          reflect::format::parse_many<reflect::json::tag>(
              "\x1e" "1\x1e" "2", sequence_sink, sequence_options);
      check(sequence_count.has_value(), "record sequence parses records");
      check_eq(*sequence_count, std::size_t{2});
      recording_sink whitespace_sequence_sink;
      result<std::size_t> whitespace_sequence =
          reflect::format::parse_many<reflect::json::tag>(
              "\x1e" "1\x1e" "2", whitespace_sequence_sink);
      check(!whitespace_sequence.has_value(),
            "whitespace framing rejects record sequence input");
      expect_stream_parity("\x1e" "1\x1e" "2", sequence_options,
                           "record sequence parity");
      expect_stream_parity("1\n2", newline_options, "newline framing parity");
      expect_stream_parity("[1,2]", array_options, "array framing parity");
    }};

// @test format.api.stream_framing_errors
[[maybe_unused]] static const registrar test_format_api_stream_framing_errors{
    "format.api.stream_framing_errors", [] {
      struct error_case {
        reflect::format::stream_framing framing;
        std::string_view input;
        std::size_t delivered;
      };
      const std::vector<error_case> framing_errors = {
          {reflect::format::stream_framing::whitespace_delimited, "1 x", 1},
          {reflect::format::stream_framing::newline_delimited, "1 2\n", 1},
          {reflect::format::stream_framing::comma_delimited, "1,,2", 1},
          {reflect::format::stream_framing::comma_delimited_array, "[1,]",
           1},
          {reflect::format::stream_framing::record_sequence, "1", 0},
      };
      for (const error_case& entry : framing_errors) {
        reflect::format::stream_options options;
        options.framing = entry.framing;
        expected_stream_result expected = collect_json_stream(
            entry.input, json_stream_options(options));
        check(expected.failure.has_value(), "expected framing error exists");
        if (expected.failure.has_value()) {
          check_eq(expected.encoded.size(), entry.delivered);
        }
        expect_stream_parity(entry.input, options, "framing error parity");
      }

      const std::vector<error_case> value_errors = {
          {reflect::format::stream_framing::whitespace_delimited,
           "1 {\"a\":}", 1},
          {reflect::format::stream_framing::newline_delimited,
           "1\n{\"a\":}\n", 1},
          {reflect::format::stream_framing::comma_delimited, "1, {\"a\":}", 1},
          {reflect::format::stream_framing::comma_delimited_array,
           "[1, {\"a\":}]", 1},
          {reflect::format::stream_framing::record_sequence,
           "\x1e" "1\n\x1e" "{\"a\":}\n", 1},
      };
      for (const error_case& entry : value_errors) {
        reflect::format::stream_options options;
        options.framing = entry.framing;
        expected_stream_result expected = collect_json_stream(
            entry.input, json_stream_options(options));
        check(expected.failure.has_value(), "expected value error exists");
        if (expected.failure.has_value()) {
          check_eq(expected.encoded.size(), entry.delivered);
        }
        expect_stream_parity(entry.input, options, "value error parity");
      }

      reflect::format::stream_options newline_options;
      newline_options.framing =
          reflect::format::stream_framing::newline_delimited;
      recording_sink newline_sink;
      result<std::size_t> newline_failed =
          reflect::format::parse_many<reflect::json::tag>(
              "1 2\n", newline_sink, newline_options);
      check(!newline_failed.has_value(), "newline framing rejects extra value");
      expect_same_error(
          newline_failed.error(),
          error{2, "expected newline after JSON value", error_code::syntax,
                1, 3, "/1"},
          "newline framing absolute error");
      check_eq(newline_sink.consumed, std::size_t{1});

      reflect::format::stream_options invalid_options;
      invalid_options.framing =
          static_cast<reflect::format::stream_framing>(250);
      recording_sink invalid_sink;
      result<std::size_t> invalid =
          reflect::format::parse_many<reflect::json::tag>("1 2", invalid_sink,
                                                         invalid_options);
      check(!invalid.has_value(), "unknown framing value fails");
      expect_same_error(
          invalid.error(),
          error{0, "unknown stream framing", error_code::custom, 1, 1, "/0"},
          "unknown framing error contract");
      check_eq(invalid_sink.consumed, std::size_t{0});
    }};

// @test format.api.stream_sink_and_probe
[[maybe_unused]] static const registrar test_format_api_stream_sink_and_probe{
    "format.api.stream_sink_and_probe", [] {
      reflect::format::stream_options comma_options;
      comma_options.framing = reflect::format::stream_framing::comma_delimited;
      recording_sink stopping_sink;
      stopping_sink.fail_at = 1;
      result<std::size_t> stopped =
          reflect::format::parse_many<reflect::json::tag>(
              "1,2,3", stopping_sink, comma_options);
      check(!stopped.has_value(), "sink failure stops framed stream");
      expect_same_error(
          stopped.error(),
          error{0, "sink stop", error_code::custom, 0, 0, "/stop"},
          "framed sink error propagation");
      check_eq(stopping_sink.consumed, std::size_t{1});

      recording_sink probe_sink;
      result<std::size_t> probe_count =
          reflect::format::parse_many<stream_probes::supported_tag>(
              "ok", probe_sink);
      check(probe_count.has_value(), "probe stream hook succeeds");
      check_eq(*probe_count, std::size_t{1});
      check_eq(probe_sink.consumed, std::size_t{1});

      reflect::format::stream_options newline_options;
      newline_options.framing =
          reflect::format::stream_framing::newline_delimited;
      recording_sink unsupported_sink;
      result<std::size_t> unsupported =
          reflect::format::parse_many<stream_probes::supported_tag>(
              "ok", unsupported_sink, newline_options);
      check(!unsupported.has_value(),
            "probe stream hook receives generic framing options");
      expect_same_error(
          unsupported.error(),
          error{0, "unsupported framing", error_code::custom},
          "probe framing error forwarding");
    }};

}  // namespace
