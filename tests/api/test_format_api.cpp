#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::parse_options;
using reflect::engine::format::duplicate_keys;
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

}  // namespace
