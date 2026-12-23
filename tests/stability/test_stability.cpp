#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.json.lexer;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::json::clean::canonical;
using reflect::json::clean::conflict_policy;
using reflect::json::clean::fingerprint;
using reflect::json::clean::merge;
using reflect::json::clean::minify;
using reflect::json::clean::pretty;
using reflect::json::clean::prune;
using reflect::json::clean::shape;
using reflect::json::write_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char byte : values) {
    out.push_back(static_cast<char>(byte));
  }
  return out;
}

document dom_ok(std::string_view input, const parse_options& options = {}) {
  auto parsed = reflect::json::parse(input, options);
  if (!parsed) {
    fail("expected DOM parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

std::string clean_string(reflect::engine::result<std::string> value,
                         std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return std::move(*value);
}

struct stability_sv_holder {
  std::string_view name;
  int id = 0;
};

[[maybe_unused]] auto reflect_fields(const stability_sv_holder&) {
  return std::tuple{
      reflect::engine::field{"name", &stability_sv_holder::name},
      reflect::engine::field{"id", &stability_sv_holder::id},
  };
}

struct stability_sv_nested {
  std::optional<std::vector<stability_sv_holder>> items;
};

[[maybe_unused]] auto reflect_fields(const stability_sv_nested&) {
  return std::tuple{
      reflect::engine::field{"items", &stability_sv_nested::items},
  };
}

struct stability_no_sv {
  int value = 0;
};

[[maybe_unused]] auto reflect_fields(const stability_no_sv&) {
  return std::tuple{
      reflect::engine::field{"value", &stability_no_sv::value},
  };
}

static_assert(!reflect::engine::contains_string_view_v<int>);
static_assert(!reflect::engine::contains_string_view_v<std::string>);
static_assert(!reflect::engine::contains_string_view_v<stability_no_sv>);
static_assert(reflect::engine::contains_string_view_v<std::string_view>);
static_assert(reflect::engine::contains_string_view_v<
              std::optional<std::string_view>>);
static_assert(reflect::engine::contains_string_view_v<
              std::vector<std::string_view>>);
static_assert(reflect::engine::contains_string_view_v<stability_sv_holder>);
static_assert(reflect::engine::contains_string_view_v<stability_sv_nested>);
static_assert(reflect::engine::contains_string_view_v<stability_sv_nested&>);


// @test stability.scanner.lenient_utf8_mixed_escapes
[[maybe_unused]] static const registrar test_stability_lenient_utf8_mixed{
    "stability.scanner.lenient_utf8_mixed_escapes", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string input = bytes({'{', '"', 'k', '"', ':', '"', 0xFF,
                                       '\\', 'n', '"', '}'});
      const std::string expected = bytes({0xFF, '\n'});
      const document dom = dom_ok(input, lenient);
      check_eq(dom.root()["k"].as_string(), std::string_view{expected});
      auto scanner = reflect::json::scanner::build(input, lenient);
      check(scanner.has_value(), "scanner lenient mixed accepts");
      auto ondemand = reflect::json::ondemand::parse(input, lenient);
      check(ondemand.has_value(), "ondemand lenient mixed accepts");
      if (ondemand) {
        check_eq(ondemand->root()["k"].as_string(),
                 std::string_view{expected});
        auto typed = ondemand->get<std::string>("k");
        check(typed.has_value(), "ondemand lenient get string");
        if (typed) {
          check_eq(*typed, expected);
        }
      }
      auto typed_dom = reflect::json::parse<std::string>(
          bytes({'"', 0xFF, '\\', 't', '"'}), lenient);
      check(typed_dom.has_value(), "dom typed lenient mixed");
      if (typed_dom) {
        check_eq(*typed_dom, bytes({0xFF, '\t'}));
      }
      auto strict = reflect::json::parse(input);
      check(!strict.has_value(), "strict rejects mixed invalid utf8");
      if (!strict) {
        check_eq(strict.error().code, error_code::invalid_utf8);
      }
    }};

// @test stability.scanner.lenient_utf8_duplicate_keys
[[maybe_unused]] static const registrar test_stability_lenient_dup_keys{
    "stability.scanner.lenient_utf8_duplicate_keys", [] {
      parse_options reject;
      reject.validate_utf8 = false;
      reject.duplicates = duplicate_keys::reject;
      const std::string distinct =
          bytes({'{', '"', 0xFF, '"', ':', '1', ',', '"', 0xFE, '"', ':', '2',
                 '}'});
      auto scanner = reflect::json::scanner::build(distinct, reject);
      check(scanner.has_value(), "distinct invalid utf8 keys accepted");
      auto dom = reflect::json::parse(distinct, reject);
      check(dom.has_value(), "dom distinct invalid utf8 keys accepted");
      auto ondemand = reflect::json::ondemand::parse(distinct, reject);
      check(ondemand.has_value(), "ondemand distinct invalid keys accepted");
      const std::string duplicate =
          bytes({'{', '"', 0xFF, '"', ':', '1', ',', '"', 0xFF, '"', ':', '2',
                 '}'});
      auto bad_scanner = reflect::json::scanner::build(duplicate, reject);
      check(!bad_scanner.has_value(), "identical invalid utf8 keys rejected");
      if (!bad_scanner) {
        check_eq(bad_scanner.error().code, error_code::duplicate_key);
        check_eq(bad_scanner.error().offset, std::size_t{7});
      }
      auto bad_dom = reflect::json::parse(duplicate, reject);
      check(!bad_dom.has_value(), "dom duplicate invalid key rejected");
      if (!bad_dom) {
        check_eq(bad_dom.error().code, error_code::duplicate_key);
      }
    }};

// @test stability.scanner.decode_string_error_codes
[[maybe_unused]] static const registrar test_stability_decode_codes{
    "stability.scanner.decode_string_error_codes", [] {
      std::string out;
      reflect::engine::error error;
      check(!reflect::json::scanner::decode_string(R"(\q)", 1, out, error),
            "bad escape decode fails");
      check_eq(error.code, error_code::invalid_escape);
      check_eq(error.offset, std::size_t{1});
      out.clear();
      check(!reflect::json::scanner::decode_string("a\x01", 5, out, error),
            "control decode fails");
      check_eq(error.code, error_code::invalid_string);
      check_eq(error.offset, std::size_t{6});
      check(out.empty(), "failed decode restores output prefix");
      std::string raw = bytes({0xFF});
      check(!reflect::json::scanner::decode_string(raw, 3, out, error),
            "invalid utf8 decode fails");
      check_eq(error.code, error_code::invalid_utf8);
      check_eq(error.offset, std::size_t{3});
      check(reflect::json::scanner::decode_string(raw, 3, out, error, false),
            "lenient decode accepts invalid byte");
      check_eq(out, raw);
      reflect::engine::error validated;
      check(!reflect::json::scanner::validate_string("\\x", 2, validated),
            "validate_string bad escape fails");
      check_eq(validated.code, error_code::invalid_escape);
    }};

// @test stability.lexer.error_reuse_resets_location
[[maybe_unused]] static const registrar test_stability_lexer_reuse{
    "stability.lexer.error_reuse_resets_location", [] {
      reflect::json::lexer::cursor first_cursor{"\"a\nb\"", 0};
      std::string output;
      reflect::engine::error error;
      check(!first_cursor.scan_string(output, error), "control fails");
      check_eq(error.line, std::uint32_t{1});
      check_eq(error.column, std::uint32_t{3});
      const std::string second_input = " \n01";
      reflect::json::lexer::cursor second_cursor{second_input, 2};
      std::string_view raw;
      check(!second_cursor.scan_number(raw, error), "leading zero fails");
      check_eq(error.line, std::uint32_t{2});
      check_eq(error.column, std::uint32_t{2});
      check_eq(error.offset, std::size_t{3});
      check_eq(error.code, error_code::invalid_number);
    }};

// @test stability.reflection.floating_narrow_out_of_range
[[maybe_unused]] static const registrar test_stability_reflection_float{
    "stability.reflection.floating_narrow_out_of_range", [] {
      const document wide = reflect::engine::to_document(1e300);
      auto as_float = reflect::engine::from_document<float>(wide);
      check(!as_float.has_value(), "float overflow rejected");
      if (!as_float) {
        check_eq(as_float.error().code, error_code::number_out_of_range);
        check_eq(as_float.error().message,
                 std::string{"number out of range"});
      }
      auto as_double = reflect::engine::from_document<double>(wide);
      check(as_double.has_value(), "double accepts 1e300");
      auto as_long = reflect::engine::from_document<long double>(wide);
      check(as_long.has_value(), "long double accepts 1e300");
      const document small = reflect::engine::to_document(1.25);
      auto narrow_ok = reflect::engine::from_document<float>(small);
      check(narrow_ok.has_value(), "float accepts 1.25");
      if (narrow_ok) {
        check_eq(*narrow_ok, 1.25F);
      }
      const document max_float = reflect::engine::to_document(
          static_cast<double>(std::numeric_limits<float>::max()));
      auto max_ok = reflect::engine::from_document<float>(max_float);
      check(max_ok.has_value(), "float max roundtrips");
    }};

// @test stability.engine.builder_null_array_object
[[maybe_unused]] static const registrar test_stability_builder_null{
    "stability.engine.builder_null_array_object", [] {
      reflect::engine::builder builder;
      const auto array_index = builder.make_array_from(nullptr, 5);
      const document empty_array = builder.finish(array_index);
      check(empty_array.root().is_array(), "null array source makes array");
      check_eq(empty_array.root().size(), std::size_t{0});
      check_eq(reflect::json::stringify(empty_array), std::string{"[]"});
      check(empty_array.root()[0].is_null(),
            "index out of range is null");
      check_eq(empty_array.root()["x"].type(), kind::null_value);

      reflect::engine::builder object_builder;
      const auto object_index = object_builder.make_object_from(nullptr, 4);
      const document empty_object = object_builder.finish(object_index);
      check(empty_object.root().is_object(), "null member source makes object");
      check_eq(empty_object.root().size(), std::size_t{0});
      check(!empty_object.root().contains("x"), "empty object has no key");
      check_eq(reflect::json::stringify(empty_object), std::string{"{}"});
    }};

// @test stability.parser.duplicate_reject_malformed_value
[[maybe_unused]] static const registrar test_stability_dup_malformed{
    "stability.parser.duplicate_reject_malformed_value", [] {
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      const std::string input = R"({"a":1,"a":})";
      auto dom = reflect::json::parse(input, reject);
      check(!dom.has_value(), "dom malformed duplicate fails");
      if (!dom) {
        check_eq(dom.error().code, error_code::duplicate_key);
        check_eq(dom.error().offset, std::size_t{7});
        check_eq(dom.error().message, std::string{"duplicate object key"});
      }
      auto scanner = reflect::json::scanner::build(input, reject);
      check(!scanner.has_value(), "scanner malformed duplicate fails");
      if (!scanner) {
        check_eq(scanner.error().code, error_code::duplicate_key);
        check_eq(scanner.error().offset, std::size_t{7});
      }
      auto ondemand = reflect::json::ondemand::parse(input, reject);
      check(!ondemand.has_value(), "ondemand malformed duplicate fails");
      if (!ondemand) {
        check_eq(ondemand.error().code, error_code::duplicate_key);
        check_eq(ondemand.error().offset, std::size_t{7});
      }
      auto esc_dom = reflect::json::parse(R"({"a":1,"\u0061":})", reject);
      check(!esc_dom.has_value(), "escaped malformed duplicate fails");
      if (!esc_dom) {
        check_eq(esc_dom.error().code, error_code::duplicate_key);
        check_eq(esc_dom.error().offset, std::size_t{7});
      }
    }};

// @test stability.parser.duplicate_policies_escaped_scopes
[[maybe_unused]] static const registrar test_stability_duplicate_scopes{
    "stability.parser.duplicate_policies_escaped_scopes", [] {
      parse_options last;
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      const std::string input = R"({"a":1,"\u0061":2,"b":{"a":3,"a":4}})";
      const document dom_last = dom_ok(input, last);
      const document dom_first = dom_ok(input, first);
      check_eq(dom_last.root()["a"].as_int64(), std::int64_t{2});
      check_eq(dom_last.root()["b"]["a"].as_int64(), std::int64_t{4});
      check_eq(dom_first.root()["a"].as_int64(), std::int64_t{1});
      check_eq(dom_first.root()["b"]["a"].as_int64(), std::int64_t{3});
      auto od_last = reflect::json::ondemand::parse(input, last);
      auto od_first = reflect::json::ondemand::parse(input, first);
      check(od_last.has_value() && od_first.has_value(), "ondemand parses");
      if (od_last && od_first) {
        check_eq(od_last->root()["a"].as_int64(), std::int64_t{2});
        check_eq(od_last->root()["b"]["a"].as_int64(), std::int64_t{4});
        check_eq(od_first->root()["a"].as_int64(), std::int64_t{1});
        check_eq(od_first->root()["b"]["a"].as_int64(), std::int64_t{3});
      }
      auto scan_last = reflect::json::scanner::build(input, last);
      auto scan_first = reflect::json::scanner::build(input, first);
      check(scan_last.has_value() && scan_first.has_value(),
            "scanner parses duplicate policies");
    }};

// @test stability.allow_trailing.parity_across_parsers
[[maybe_unused]] static const registrar test_stability_trailing_parity{
    "stability.allow_trailing.parity_across_parsers", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      const std::string accepted[] = {
          "truex", "falsey", "nullz", "1x", "-0x", "1.2.3", "1e2e3",
          "0x10", "1 \"unterminated", "1 " + bytes({0x01}), "[1] trailing",
          "{\"a\":1} [garbage,", "[1]" + bytes({0xFF})};
      for (const std::string& input : accepted) {
        auto dom = reflect::json::parse(input, trailing);
        auto scan = reflect::json::scanner::build(input, trailing);
        auto od = reflect::json::ondemand::parse(input, trailing);
        check(dom.has_value(), "dom accepts trailing " + quote(input));
        check(scan.has_value(), "scanner accepts trailing " + quote(input));
        check(od.has_value(), "ondemand accepts trailing " + quote(input));
        check(!reflect::json::parse(input).has_value(),
              "strict dom rejects " + quote(input));
        check(!reflect::json::scanner::build(input).has_value(),
              "strict scanner rejects " + quote(input));
        check(!reflect::json::ondemand::parse(input).has_value(),
              "strict ondemand rejects " + quote(input));
      }
      const auto prefix_true = reflect::json::ondemand::parse("truex", trailing);
      check(prefix_true.has_value(), "prefix true parses");
      if (prefix_true) {
        check_eq(prefix_true->root().raw(), std::string_view{"true"});
        check_eq(prefix_true->root().as_bool(), true);
      }
      const auto prefix_num = reflect::json::ondemand::parse("1x", trailing);
      check(prefix_num.has_value(), "prefix number parses");
      if (prefix_num) {
        check_eq(prefix_num->root().raw(), std::string_view{"1"});
        check_eq(prefix_num->root().as_int64(), std::int64_t{1});
      }
      auto scan_one = reflect::json::scanner::build("1 2 3", trailing);
      check(scan_one.has_value(), "scanner trims trailing tokens");
      if (scan_one) {
        check_eq(scan_one->size(), std::size_t{1});
        check_eq(scan_one->at(0).end, std::uint32_t{1});
      }
      const std::string rejected[] = {
          "01", "1..2", "1e", "[truex]", "{\"a\":1x}", "[1,]", "{\"a\":}"};
      for (const std::string& input : rejected) {
        check(!reflect::json::parse(input, trailing).has_value(),
              "dom rejects malformed " + quote(input));
        check(!reflect::json::scanner::build(input, trailing).has_value(),
              "scanner rejects malformed " + quote(input));
        check(!reflect::json::ondemand::parse(input, trailing).has_value(),
              "ondemand rejects malformed " + quote(input));
      }
    }};

// @test stability.ondemand.negative_zero_double
[[maybe_unused]] static const registrar test_stability_negative_zero{
    "stability.ondemand.negative_zero_double", [] {
      auto integer_zero = reflect::json::ondemand::parse("-0");
      check(integer_zero.has_value(), "parse -0");
      if (integer_zero) {
        check(integer_zero->root().is_int64(), "-0 classifies integer");
        check_eq(integer_zero->root().as_int64(), std::int64_t{0});
        check(std::signbit(integer_zero->root().as_double()),
              "as_double keeps negative zero sign");
        auto as_double = integer_zero->root().get_double();
        check(as_double.has_value(), "get_double -0");
        if (as_double) {
          check(std::signbit(*as_double), "get_double sign preserved");
        }
      }
      auto float_zero = reflect::json::ondemand::parse("-0.0");
      check(float_zero.has_value(), "parse -0.0");
      if (float_zero) {
        check(float_zero->root().is_double(), "-0.0 floating");
        check(std::signbit(float_zero->root().as_double()),
              "-0.0 sign preserved");
      }
    }};

// @test stability.clean.canonical_number_extremes
[[maybe_unused]] static const registrar test_stability_canonical_numbers{
    "stability.clean.canonical_number_extremes", [] {
      check_eq(clean_string(canonical("0e999999999999999999999999"), "zero"),
               std::string{"0"});
      check_eq(clean_string(canonical("-0e999999999999999999999999"),
                            "negative zero"),
               std::string{"0"});
      const std::string zeros = std::string(400, '0');
      check_eq(clean_string(canonical("0." + zeros + "1"), "underflow"),
               std::string{"0"});
      check_eq(clean_string(canonical("1.5e-400"), "underflow exp"),
               std::string{"0"});
      check_eq(clean_string(canonical("1e-5"), "small"),
               std::string{"1e-05"});
      check_eq(clean_string(canonical("0.00001"), "small decimal"),
               std::string{"1e-05"});
      const std::string huge_int = clean_string(canonical("9223372036854775808"),
                                                "huge int");
      check_eq(clean_string(canonical("9223372036854775808.0"), "huge float"),
               huge_int);
      check_eq(clean_string(canonical(huge_int), "huge idempotent"), huge_int);
      check(clean_string(canonical("1.7976931348623157e308"), "max").size() > 0,
            "max double accepted");
      auto overflow = canonical("1.7976931348623159e308");
      check(!overflow.has_value(), "overflow double rejected");
      if (!overflow) {
        check_eq(overflow.error().code, error_code::number_out_of_range);
        check_eq(overflow.error().offset, std::size_t{0});
      }
      auto neg = canonical("-1e309");
      check(!neg.has_value(), "negative overflow rejected");
      if (!neg) {
        check_eq(neg.error().code, error_code::number_out_of_range);
      }
    }};

// @test stability.clean.canonical_strings_keys_edges
[[maybe_unused]] static const registrar test_stability_canonical_strings{
    "stability.clean.canonical_strings_keys_edges", [] {
      reflect::json::clean::canonical_options ascii;
      ascii.ascii_only = true;
      check_eq(clean_string(canonical("\"\\ud83d\\ude00\"", ascii), "pair"),
               std::string{"\"\\ud83d\\ude00\""});
      check_eq(clean_string(canonical("\"\\u0000\\u001f\\u007f\\u0080\"", ascii),
                            "controls"),
               std::string{"\"\\u0000\\u001f\x7f\\u0080\""});
      check_eq(clean_string(
                   canonical(R"({"b":1,"\u0000":2,"a\/b":3,"a~b":4})"),
                   "key order"),
               std::string{"{\"\\u0000\":2,\"a/b\":3,\"a~b\":4,\"b\":1}"});
      reflect::json::clean::canonical_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto duplicate = canonical(R"({"a":1,"\u0061":2})", reject);
      check(!duplicate.has_value(), "escaped duplicate rejected");
      if (!duplicate) {
        check_eq(duplicate.error().code, error_code::duplicate_key);
        check_eq(duplicate.error().offset, std::size_t{7});
      }
      check_eq(clean_string(canonical(R"({"b":1,"a":2,"b":3})"), "last"),
               std::string{R"({"a":2,"b":3})"});
      auto duplicate_plain = canonical(R"({"b":1,"a":2,"b":3})", reject);
      check(!duplicate_plain.has_value(), "plain duplicate rejected");
      if (!duplicate_plain) {
        check_eq(duplicate_plain.error().code, error_code::duplicate_key);
        check_eq(duplicate_plain.error().offset, std::size_t{13});
      }
      auto first = canonical(R"({"a":1,"\u0061":2})",
                             reflect::json::clean::canonical_options{
                                 .duplicates = duplicate_keys::first_wins,
                                 .ascii_only = false});
      check(first.has_value(), "first wins escaped duplicate");
      if (first) {
        check_eq(*first, std::string{R"({"a":1})"});
      }
    }};

// @test stability.clean.pretty_sort_and_minify_roundtrip
[[maybe_unused]] static const registrar test_stability_pretty_roundtrip{
    "stability.clean.pretty_sort_and_minify_roundtrip", [] {
      reflect::json::clean::pretty_options options;
      options.sort_keys = true;
      const std::string input =
          R"({"z":1,"a":{"\u0062":2,"A":3},"z":4,"m":"a\/b","m":5})";
      const std::string formatted = clean_string(pretty(input, options),
                                                 "pretty sort");
      check_eq(formatted,
               std::string{"{\n  \"a\": {\n    \"A\": 3,\n"
                           "    \"\\u0062\": 2\n  },\n"
                           "  \"m\": \"a\\/b\",\n  \"m\": 5,\n  \"z\": 1,\n"
                           "  \"z\": 4\n}"});
      const std::string compact = clean_string(minify(input), "minify");
      check_eq(clean_string(minify(compact), "minify compact"), compact);
      check_eq(clean_string(canonical(formatted), "canonical sorted"),
               clean_string(canonical(input), "canonical input"));
      check_eq((*fingerprint(input)).value, (*fingerprint(formatted)).value);
      check_eq(clean_string(minify(R"(" a  b ")"), "string"),
               std::string{R"(" a  b ")"});
      check_eq(clean_string(minify(R"([ 1.0 , 1e+2 , -0 , 0.50 ])"), "numbers"),
               std::string{"[1.0,1e+2,-0,0.50]"});
    }};

// @test stability.clean.prune_complex_roots
[[maybe_unused]] static const registrar test_stability_prune{
    "stability.clean.prune_complex_roots", [] {
      check_eq(clean_string(prune("null"), "root null"), std::string{"null"});
      check_eq(clean_string(prune("[null,[],{},[null],{\"a\":{}}]"), "root arr"),
               std::string{"[]"});
      check_eq(clean_string(prune("{\"a\":{\"b\":null},\"c\":[]}"), "root obj"),
               std::string{"{}"});
      check_eq(clean_string(prune(R"({"b":1,"a":0,"b":null,"a":2})"), "dups"),
               std::string{R"({"a":2})"});
      check_eq(clean_string(prune(R"({"b":1,"a":2,"b":3})"), "last wins"),
               std::string{R"({"b":3,"a":2})"});
      reflect::json::clean::prune_options keep;
      keep.remove_nulls = false;
      keep.remove_empty_arrays = false;
      keep.remove_empty_objects = false;
      check_eq(clean_string(prune(R"({"a":null,"b":[],"c":{"d":[]}})", keep),
                            "keep all"),
               std::string{R"({"a":null,"b":[],"c":{"d":[]}})"});
      check_eq(clean_string(prune(R"({"":1,"":null})"), "empty key"),
               std::string{"{}"});
    }};

// @test stability.clean.merge_conflict_paths_and_equality
[[maybe_unused]] static const registrar test_stability_merge{
    "stability.clean.merge_conflict_paths_and_equality", [] {
      reflect::json::clean::merge_options reject;
      reject.policy = conflict_policy::reject;
      auto nested = merge(R"({"a/b":{"c~d":1}})", R"({"a/b":{"c~d":2}})",
                          reject);
      check(!nested.has_value(), "escaped nested conflict fails");
      if (!nested) {
        check_eq(nested.error().code, error_code::conflict);
        check_eq(nested.error().path, std::string{"/a~1b/c~0d"});
        check_eq(nested.error().message, std::string{"merge conflict"});
        check_eq(nested.error().offset, std::size_t{0});
        check_eq(nested.error().line, std::uint32_t{0});
        check_eq(nested.error().column, std::uint32_t{0});
      }
      auto root = merge("1", "1.0", reject);
      check(!root.has_value(), "root kind conflict fails");
      if (!root) {
        check_eq(root.error().path, std::string{});
      }
      auto equal_order = merge(R"({"a":1,"b":[1,2]})", R"({"b":[1,2],"a":1})",
                               reject);
      check(equal_order.has_value(), "equal objects do not conflict");
      if (equal_order) {
        check_eq(*equal_order, std::string{R"({"a":1,"b":[1,2]})"});
      }
      reflect::json::clean::merge_options concat;
      concat.policy = conflict_policy::reject;
      concat.concat_arrays = true;
      auto arrays = merge(R"({"a":[1]})", R"({"a":[2]})", concat);
      check(arrays.has_value(), "concat takes precedence over reject");
      if (arrays) {
        check_eq(*arrays, std::string{R"({"a":[1,2]})"});
      }
      auto same_arrays = merge("[1]", "[1]", concat);
      check(same_arrays.has_value(), "equal arrays concatenate");
      if (same_arrays) {
        check_eq(*same_arrays, std::string{"[1,1]"});
      }
      auto left_error = merge("[1,]", "{}");
      check(!left_error.has_value(), "left malformed fails");
      if (!left_error) {
        check_eq(left_error.error().offset, std::size_t{3});
      }
      auto right_error = merge("{}", "{\"a\":}");
      check(!right_error.has_value(), "right malformed fails");
      if (!right_error) {
        check_eq(right_error.error().offset, std::size_t{5});
      }
    }};

// @test stability.clean.fingerprint_shape_rules
[[maybe_unused]] static const registrar test_stability_fingerprint_shape{
    "stability.clean.fingerprint_shape_rules", [] {
      check_eq((*fingerprint("-0")).value, (*fingerprint("0")).value);
      check_eq((*fingerprint("1e2")).value, (*fingerprint("100")).value);
      auto bad = fingerprint("1e999");
      check(!bad.has_value(), "fingerprint overflow fails");
      if (!bad) {
        check_eq(bad.error().code, error_code::number_out_of_range);
      }
      check_eq(clean_string(shape(R"([{"a":1,"b":2},{"a":3,"c":"x"}])"),
                            "shape intersect"),
               std::string{R"({"type":"array","items":{"type":"object","fields":)"
                           R"({"a":{"type":"integer"},"b":{"type":"integer"},)"
                           R"("c":{"type":"string"}},"required":["a"]}})"});
      check_eq(clean_string(shape(R"([[],{},null,1,"x"])"), "shape mixed"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
      check_eq(clean_string(shape(R"([1,[2.5],{"a":true}])"), "shape mixed2"),
               std::string{R"({"type":"array","items":{"type":"mixed"}})"});
      check_eq(clean_string(shape(R"({"":1,"\u0000":2,"z":3})"), "shape keys"),
               std::string{"{\"type\":\"object\",\"fields\":{\"\":"
                           "{\"type\":\"integer\"},\"\\u0000\":"
                           "{\"type\":\"integer\"},\"z\":"
                           "{\"type\":\"integer\"}},\"required\":"
                           "[\"\",\"\\u0000\",\"z\"]}"});
      const std::string shaped = clean_string(shape(R"({"a":[1,2],"b":{"c":null}})"),
                                              "shape reparse source");
      check(reflect::json::parse(shaped).has_value(), "shape output is JSON");
      auto invalid = shape("{\"a\":}");
      check(!invalid.has_value(), "shape malformed fails");
      if (!invalid) {
        check_eq(invalid.error().code, error_code::syntax);
      }
    }};

// @test stability.serializer.byte_and_swar_escaping
[[maybe_unused]] static const registrar test_stability_serializer_bytes{
    "stability.serializer.byte_and_swar_escaping", [] {
      reflect::engine::builder builder;
      const std::string mixed =
          "01234567\x01\\\"12345678\x02\x03\t\n\r\b\f\x1f\x7f";
      const auto index = builder.make_string(mixed);
      const document built = builder.finish(index);
      write_options options;
      const std::string plain = reflect::json::stringify(built, options);
      std::string expected_plain{
          R"json("01234567\u0001\\\"12345678\u0002\u0003\t\n\r\b\f\u001f)json"};
      expected_plain.push_back('\x7f');
      expected_plain.push_back('"');
      check_eq(plain, expected_plain);
      options.escape_non_ascii = true;
      const std::string escaped = reflect::json::stringify(built, options);
      check_eq(escaped, plain);
      auto reparsed = reflect::json::parse(escaped);
      check(reparsed.has_value(), "escaped output reparses");
      if (reparsed) {
        check_eq(reparsed->root().as_string(), std::string_view{mixed});
      }
      reflect::engine::builder invalid_builder;
      const std::string invalid = bytes({0xFF, 'a', 0x80, 0xC3, 0xF5});
      const auto invalid_index = invalid_builder.make_string(invalid);
      const document invalid_doc = invalid_builder.finish(invalid_index);
      check_eq(reflect::json::stringify(invalid_doc, options),
               std::string{"\"\\u00ffa\\u0080\\u00c3\\u00f5\""});
      auto invalid_parsed =
          reflect::json::parse(reflect::json::stringify(invalid_doc, options));
      check(invalid_parsed.has_value(), "invalid bytes escape reparses");
      if (invalid_parsed) {
        check_eq(invalid_parsed->root().as_string(),
                 std::string_view{"\xc3\xbf"
                                  "a"
                                  "\xc2\x80"
                                  "\xc3\x83"
                                  "\xc3\xb5"});
      }
      reflect::engine::builder object_builder;
      const auto one = object_builder.make_int64(1);
      const auto two = object_builder.make_int64(2);
      const auto three = object_builder.make_int64(3);
      const document doc = object_builder.finish(object_builder.make_object(
          {{"b", one}, {"a", two}, {"b", three}}));
      check_eq(reflect::json::stringify(doc, write_options{.sort_keys = true}),
               std::string{R"({"a":2,"b":1,"b":3})"});
    }};

// @test stability.engine.value_bounds_and_missing_lookup
[[maybe_unused]] static const registrar test_stability_engine_lookup{
    "stability.engine.value_bounds_and_missing_lookup", [] {
      const document doc = dom_ok(R"({"a":[1,2],"o":{"x":1},"n":null})");
      check_eq(doc.root().key_at(0), std::string_view{"a"});
      check_eq(doc.root().key_at(3), std::string_view{});
      check_eq(doc.root()[99].type(), kind::null_value);
      check_eq(doc.root()["missing"].type(), kind::null_value);
      check(!doc.root().contains("missing"), "missing not contained");
      check(doc.root().find("missing") == std::nullopt,
            "missing find returns nullopt");
      check(doc.root().find("n").has_value(), "null member found");
      check_eq(doc.root()["a"][7].type(), kind::null_value);
      check_eq(doc.root()["o"]["missing"].type(), kind::null_value);
      const document empty = dom_ok("{}");
      check(!empty.root().contains(""), "empty object no empty key");
      check(empty.root().find("") == std::nullopt, "empty object find");
    }};

// @test stability.string_view.trait_and_live_views
[[maybe_unused]] static const registrar test_stability_string_view{
    "stability.string_view.trait_and_live_views", [] {
      check(reflect::engine::has_string_view_members_v<stability_sv_holder>,
            "struct with string_view member detected");
      check(!reflect::engine::has_string_view_members_v<stability_no_sv>,
            "field name string_view is not a member");
      const std::string input = "\"view\"";
      auto dom = reflect::json::parse(input);
      check(dom.has_value(), "dom parse string");
      if (dom) {
        auto live = reflect::engine::from_document<std::string_view>(*dom);
        check(live.has_value(), "live document string_view allowed");
        if (live) {
          check_eq(*live, std::string_view{"view"});
          check(live->data() == dom->root().as_string().data(),
                "live document view points into document text");
        }
      }
      auto od = reflect::json::ondemand::parse(input);
      check(od.has_value(), "ondemand parse string");
      if (od) {
        auto live = od->root().get<std::string_view>();
        check(live.has_value(), "live ondemand string_view allowed");
        if (live) {
          check_eq(*live, std::string_view{"view"});
        }
      }
      auto free_view =
          reflect::json::ondemand::parse<std::string_view>(input);
      check(free_view.has_value(), "ondemand unescaped string_view works");
      if (free_view) {
        check_eq(*free_view, std::string_view{"view"});
        check(free_view->data() == input.data() + 1,
              "unescaped view points into caller input");
      }
      auto escaped_view = reflect::json::ondemand::parse<std::string_view>(
          R"("a\nb")");
      check(!escaped_view.has_value(),
            "escaped free string_view parse rejected");
      if (!escaped_view) {
        check_eq(escaped_view.error().code, error_code::type_mismatch);
      }
      auto typed = reflect::json::parse<std::string>("\"owned\"");
      check(typed.has_value() && *typed == "owned", "std::string still works");
    }};

// @test stability.numbers.overflow_underflow_policy
[[maybe_unused]] static const registrar test_stability_number_policy{
    "stability.numbers.overflow_underflow_policy", [] {
      const std::string nines = std::string(400, '9');
      const std::string overflow = nines + "e-1";
      auto canon_over = canonical(overflow);
      check(!canon_over.has_value(), "400 nines e-1 is overflow");
      if (!canon_over) {
        check_eq(canon_over.error().code, error_code::number_out_of_range);
        check_eq(canon_over.error().message, std::string{"number out of range"});
        check_eq(canon_over.error().offset, std::size_t{0});
      }
      auto fp_over = fingerprint(overflow);
      check(!fp_over.has_value(), "fingerprint rejects 400 nines e-1");
      if (!fp_over) {
        check_eq(fp_over.error().code, error_code::number_out_of_range);
      }
      auto dom_over = reflect::json::parse(overflow);
      check(!dom_over.has_value(), "dom rejects 400 nines e-1");
      if (!dom_over) {
        check_eq(dom_over.error().code, error_code::number_out_of_range);
      }
      auto od_over = reflect::json::ondemand::parse(overflow);
      check(od_over.has_value(), "ondemand parses overflow lexeme");
      if (od_over) {
        auto value = od_over->root().get_double();
        check(!value.has_value(), "ondemand get_double rejects overflow");
        if (!value) {
          check_eq(value.error().code, error_code::number_out_of_range);
          check_eq(value.error().message, std::string{"number out of range"});
        }
      }
      check_eq(clean_string(canonical("1e-400"), "underflow"),
               std::string{"0"});
      check_eq(clean_string(canonical("-1e-400"), "negative underflow"),
               std::string{"0"});
      check_eq(clean_string(canonical("0e999999999999999999999999"),
                            "zero exponent"),
               std::string{"0"});
      auto tiny = reflect::json::ondemand::parse("-1e-400");
      check(tiny.has_value(), "ondemand parses tiny negative");
      if (tiny) {
        auto value = tiny->root().get_double();
        check(value.has_value() && *value == 0.0, "ondemand underflow is zero");
        if (value) {
          check(std::signbit(*value), "ondemand negative underflow sign");
        }
      }
      auto tiny_dom = reflect::json::parse("1e-400");
      check(!tiny_dom.has_value(),
            "dom keeps documented eager underflow rejection");
      if (!tiny_dom) {
        check_eq(tiny_dom.error().code, error_code::number_out_of_range);
      }
      const std::string max_double = "1.7976931348623157e308";
      check_eq(clean_string(canonical(max_double), "max double"),
               std::string{"1.7976931348623157e+308"});
      auto max_dom = reflect::json::parse(max_double);
      check(max_dom.has_value(), "dom accepts max double");
      auto max_od = reflect::json::ondemand::parse(max_double);
      check(max_od.has_value(), "ondemand accepts max double");
      if (max_od) {
        auto value = max_od->root().get_double();
        check(value.has_value() &&
                  *value == std::numeric_limits<double>::max(),
              "ondemand max double value");
      }
      const std::string over_double = "1.7976931348623159e308";
      auto canon_over_double = canonical(over_double);
      check(!canon_over_double.has_value(), "just-above-max rejected");
      if (!canon_over_double) {
        check_eq(canon_over_double.error().code,
                 error_code::number_out_of_range);
      }
      auto dom_over_double = reflect::json::parse(over_double);
      check(!dom_over_double.has_value(), "dom rejects just-above-max");
      auto od_over_double = reflect::json::ondemand::parse(over_double);
      check(od_over_double.has_value(), "ondemand parses just-above-max");
      if (od_over_double) {
        auto value = od_over_double->root().get_double();
        check(!value.has_value(), "ondemand rejects just-above-max");
      }
      check_eq(clean_string(canonical("5e-324"), "min subnormal"),
               std::string{"5e-324"});
      auto subnormal = reflect::json::ondemand::parse("5e-324");
      check(subnormal.has_value(), "ondemand min subnormal parse");
      if (subnormal) {
        auto value = subnormal->root().get_double();
        check(value.has_value() && *value > 0.0,
              "ondemand min subnormal nonzero");
      }
      auto sub_normal_dom = reflect::json::parse("5e-324");
      check(sub_normal_dom.has_value(), "dom min subnormal accepted");
      for (const char* text : {"1e-309", "1e-310"}) {
        const std::string s{text};
        const std::string c = clean_string(canonical(s), "small exponent");
        check(c != "0", "small exponent stays nonzero");
        auto od_small = reflect::json::ondemand::parse(s);
        check(od_small.has_value(), "ondemand small exponent parses");
        if (od_small) {
          auto value = od_small->root().get_double();
          check(value.has_value() && *value > 0.0 &&
                    *value < 1e-308,
                "ondemand small exponent value");
        }
      }
    }};

// @test stability.clean.canonical_validates_discarded_duplicates
[[maybe_unused]] static const registrar test_stability_canonical_duplicates{
    "stability.clean.canonical_validates_discarded_duplicates", [] {
      reflect::json::clean::canonical_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto discarded = canonical(R"({"a":1,"a":1e999})", first);
      check(!discarded.has_value(),
            "discarded duplicate overflow still rejected");
      if (!discarded) {
        check_eq(discarded.error().code, error_code::number_out_of_range);
        check_eq(discarded.error().offset, std::size_t{11});
        check_eq(discarded.error().message,
                 std::string{"number out of range"});
      }
      auto overwritten = canonical(R"({"a":1e999,"a":2})");
      check(!overwritten.has_value(),
            "overwritten duplicate overflow still rejected");
      if (!overwritten) {
        check_eq(overwritten.error().code, error_code::number_out_of_range);
        check_eq(overwritten.error().offset, std::size_t{5});
      }
      auto valid = canonical(R"({"a":1,"a":2})", first);
      check(valid.has_value() && *valid == R"({"a":1})",
            "first wins duplicate still works");
    }};

// @test stability.scanner.large_object_duplicate_reject
[[maybe_unused]] static const registrar test_stability_large_duplicate{
    "stability.scanner.large_object_duplicate_reject", [] {
      std::string unique{"{"};
      for (std::size_t i = 0; i < 5000; ++i) {
        if (i != 0) {
          unique.push_back(',');
        }
        unique += "\"k";
        unique += std::to_string(i);
        unique += "\":0";
      }
      unique.push_back('}');
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto scan_ok = reflect::json::scanner::build(unique, reject);
      check(scan_ok.has_value(), "5000 unique keys scanner reject succeeds");
      auto dom_ok = reflect::json::parse(unique, reject);
      check(dom_ok.has_value(), "5000 unique keys dom reject succeeds");
      std::string duplicate = unique;
      duplicate.pop_back();
      duplicate += ",\"k0\":0}";
      const std::size_t duplicate_offset = unique.size();
      auto scan_bad = reflect::json::scanner::build(duplicate, reject);
      check(!scan_bad.has_value(), "duplicate at end scanner fails");
      if (!scan_bad) {
        check_eq(scan_bad.error().code, error_code::duplicate_key);
        check_eq(scan_bad.error().offset, duplicate_offset);
        check_eq(scan_bad.error().message,
                 std::string{"duplicate object key"});
      }
      auto dom_bad = reflect::json::parse(duplicate, reject);
      check(!dom_bad.has_value(), "duplicate at end dom fails");
      if (!dom_bad) {
        check_eq(dom_bad.error().code, error_code::duplicate_key);
        check_eq(dom_bad.error().offset, duplicate_offset);
        check_eq(dom_bad.error().message,
                 std::string{"duplicate object key"});
      }
    }};

// @test stability.depth.hard_cap
[[maybe_unused]] static const registrar test_stability_depth_cap{
    "stability.depth.hard_cap", [] {
      check_eq(reflect::engine::format::hard_max_depth, std::size_t{4096});
      parse_options huge;
      huge.max_depth = 100000;
      const std::string deep(10000, '[');
      auto dom = reflect::json::parse(deep, huge);
      check(!dom.has_value(), "dom rejects clamped depth");
      if (!dom) {
        check_eq(dom.error().code, error_code::max_depth);
        check_eq(dom.error().offset,
                 reflect::engine::format::hard_max_depth);
      }
      auto scan = reflect::json::scanner::build(deep, huge);
      check(!scan.has_value(), "scanner rejects clamped depth");
      if (!scan) {
        check_eq(scan.error().code, error_code::max_depth);
        check_eq(scan.error().offset,
                 reflect::engine::format::hard_max_depth);
      }
      auto od = reflect::json::ondemand::parse(deep, huge);
      check(!od.has_value(), "ondemand rejects clamped depth");
      if (!od) {
        check_eq(od.error().code, error_code::max_depth);
        check_eq(od.error().offset,
                 reflect::engine::format::hard_max_depth);
      }
      check(!minify(deep).has_value(), "minify rejects deep input");
      check(!pretty(deep).has_value(), "pretty rejects deep input");
      check(!canonical(deep).has_value(), "canonical rejects deep input");
      check(!prune(deep).has_value(), "prune rejects deep input");
      check(!shape(deep).has_value(), "shape rejects deep input");
      check(!merge(deep, "{}").has_value(), "merge rejects deep input");
      parse_options zero;
      zero.max_depth = 0;
      auto zero_dom = reflect::json::parse("[]", zero);
      check(!zero_dom.has_value(), "max_depth zero unchanged");
      if (!zero_dom) {
        check_eq(zero_dom.error().code, error_code::max_depth);
      }
      auto scalar = reflect::json::parse("42", zero);
      check(scalar.has_value(), "scalar root unaffected by max_depth zero");
    }};

// @test stability.ondemand.decode_cache_stability
[[maybe_unused]] static const registrar test_stability_decode_cache{
    "stability.ondemand.decode_cache_stability", [] {
      const std::string input = R"({"a\nb":"x\ny","c\nd":"m\nn"})";
      auto doc = reflect::json::ondemand::parse(input);
      check(doc.has_value(), "cache document parses");
      if (!doc) {
        return;
      }
      const auto v1 = doc->root()["a\nb"];
      const std::string_view s1 = v1.as_string();
      check_eq(s1, std::string_view{"x\ny"});
      const char* const p1 = s1.data();
      const std::string_view s1_again = v1.as_string();
      check(s1_again.data() == p1, "repeated escaped value lookup cached");
      const auto v2 = doc->root()["c\nd"];
      const std::string_view s2 = v2.as_string();
      check_eq(s2, std::string_view{"m\nn"});
      const char* const p2 = s2.data();
      check(p2 != p1, "different escaped tokens decode separately");
      const std::string_view s1_after = v1.as_string();
      check(s1_after.data() == p1,
            "reference stable after another decode insertion");
      const std::string_view k1 = doc->root().key_at(0);
      check_eq(k1, std::string_view{"a\nb"});
      const char* const kp1 = k1.data();
      const std::string_view k2 = doc->root().key_at(1);
      check_eq(k2, std::string_view{"c\nd"});
      const char* const kp2 = k2.data();
      const std::string_view k1_again = doc->root().key_at(0);
      check(k1_again.data() == kp1, "escaped key cache reference stable");
      check(kp1 != kp2, "distinct escaped keys distinct storage");
      const std::string_view s2_after = v2.as_string();
      check(s2_after.data() == p2, "second value view stable");
    }};

// @test stability.ondemand.missing_lookup_consistency
[[maybe_unused]] static const registrar test_stability_lookup_consistency{
    "stability.ondemand.missing_lookup_consistency", [] {
      auto doc = reflect::json::ondemand::parse(R"({"s":"abc","n":null})");
      check(doc.has_value(), "lookup document parses");
      if (!doc) {
        return;
      }
      const auto missing = doc->root()["missing"];
      check(!missing.valid(), "missing lookup invalid");
      check(!missing.is_null(), "missing lookup is not explicit null");
      check_eq(missing.type(), kind::null_value);
      check_eq(missing.size(), std::size_t{0});
      check(doc->root()["n"].is_null(), "explicit null is null");
      check_eq(doc->root()["s"].size(), std::size_t{0});
    }};

enum class stability_mode : int { fast = 1, safe = 2 };

auto reflect_enum(const stability_mode&) {
  return std::tuple{
      reflect::engine::enum_entry<stability_mode>{stability_mode::fast,
                                                  "fast"},
      reflect::engine::enum_entry<stability_mode>{stability_mode::safe,
                                                  "safe"},
  };
}

enum class stability_plain_mode : int { low = 1, high = 2 };

struct stability_measure {
  double value = 0.0;
};

auto reflect_fields(const stability_measure&) {
  return std::tuple{
      reflect::engine::field{"value", &stability_measure::value},
  };
}

struct stability_edge_record {
  std::int64_t id = 0;
  double score = 0.0;
  bool active = false;
  std::string label;
  std::array<int, 2> point{0, 0};
  std::pair<std::string, int> pair_value;
  std::tuple<int, bool> tuple_value;
  std::map<std::string, int> table;
  stability_mode mode = stability_mode::fast;
  std::optional<int> extra;
};

auto reflect_fields(const stability_edge_record&) {
  return std::tuple{
      reflect::engine::field{"id", &stability_edge_record::id},
      reflect::engine::field{"score", &stability_edge_record::score},
      reflect::engine::field{"active", &stability_edge_record::active},
      reflect::engine::field{"label", &stability_edge_record::label},
      reflect::engine::field{"point", &stability_edge_record::point},
      reflect::engine::field{"pair_value",
                             &stability_edge_record::pair_value},
      reflect::engine::field{"tuple_value",
                             &stability_edge_record::tuple_value},
      reflect::engine::field{"table", &stability_edge_record::table},
      reflect::engine::field{"mode", &stability_edge_record::mode},
      reflect::engine::field{"extra", &stability_edge_record::extra},
  };
}

struct stability_stream_item {
  int id = 0;
  stability_mode mode = stability_mode::fast;
};

auto reflect_fields(const stability_stream_item&) {
  return std::tuple{
      reflect::engine::field{"id", &stability_stream_item::id},
      reflect::engine::field{"mode", &stability_stream_item::mode},
  };
}

void check_edge_record_equal(const stability_edge_record& left,
                             const stability_edge_record& right) {
  check_eq(left.id, right.id);
  check_eq(left.score, right.score);
  check_eq(left.active, right.active);
  check_eq(left.label, right.label);
  check_eq(left.point[0], right.point[0]);
  check_eq(left.point[1], right.point[1]);
  check_eq(left.pair_value.first, right.pair_value.first);
  check_eq(left.pair_value.second, right.pair_value.second);
  check_eq(std::get<0>(left.tuple_value),
           std::get<0>(right.tuple_value));
  check_eq(std::get<1>(left.tuple_value),
           std::get<1>(right.tuple_value));
  check_eq(left.table.size(), right.table.size());
  check_eq(left.table.at("x"), right.table.at("x"));
  check(left.mode == right.mode, "modes equal");
  check(left.extra == right.extra, "optionals equal");
}

// @test stability.direct_typed.compact_fallback_matrix
[[maybe_unused]] static const registrar test_stability_direct_typed{
    "stability.direct_typed.compact_fallback_matrix", [] {
      const std::string compact =
          R"({"id":7,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"mode":"safe","extra":9})";
      auto check_all_parsers = [&](const std::string& input,
                                   const parse_options& options,
                                   std::int64_t expected_id,
                                   std::string_view what) {
        auto dom =
            reflect::json::parse<stability_edge_record>(input, options);
        auto od = reflect::json::ondemand::parse<stability_edge_record>(
            input, options);
        auto doc = reflect::json::parse(input, options);
        if (!dom || !od || !doc) {
          fail(std::string{what} + ": expected all parsers to succeed");
        }
        check_eq(dom->id, expected_id);
        check_eq(od->id, expected_id);
        check_edge_record_equal(*dom, *od);
        auto legacy =
            reflect::engine::from_document<stability_edge_record>(*doc);
        auto got = reflect::json::get<stability_edge_record>(*doc);
        if (!legacy || !got) {
          fail(std::string{what} + ": expected legacy reflection success");
        }
        check_edge_record_equal(*dom, *legacy);
        check_edge_record_equal(*dom, *got);
        const std::string reserialized = reflect::json::stringify(*dom);
        auto reparsed = reflect::json::ondemand::parse<
            stability_edge_record>(reserialized);
        check(reparsed.has_value(),
              std::string{what} + ": serialized record reparses");
        if (reparsed) {
          check_edge_record_equal(*dom, *reparsed);
        }
      };
      check_all_parsers(compact, parse_options{}, 7, "compact direct");
      const std::string spaced =
          R"( { "extra" : null , "mode" : "safe" , "table" : { "x" : 5 } ,)"
          R"( "tuple_value" : [ 4 , false ] , "pair_value" : [ "k" , 3 ] ,)"
          R"( "point" : [ 1 , 2 ] , "label" : "a" , "active" : true ,)"
          R"( "score" : 1.5 , "id" : 7 } )";
      check_all_parsers(spaced, parse_options{}, 7, "spaced fallback");
      const std::string escaped =
          R"({"i\u0064":11,"score":-0.0,"active":false,"label":"a\u0062c",)"
          R"("point":[1,2],"pair_value":["k",3],"tuple_value":[4,true],)"
          R"("t\u0061ble":{"x":6},"mode":"fast","extra":null})";
      auto escaped_dom = reflect::json::parse<stability_edge_record>(escaped);
      auto escaped_od =
          reflect::json::ondemand::parse<stability_edge_record>(escaped);
      check(escaped_dom.has_value() && escaped_od.has_value(),
            "escaped keys and values parse");
      if (escaped_dom && escaped_od) {
        check_eq(escaped_dom->id, std::int64_t{11});
        check_eq(escaped_dom->label, std::string{"abc"});
        check_eq(escaped_dom->table.at("x"), 6);
        check(std::signbit(escaped_dom->score), "negative zero preserved");
        check(std::signbit(escaped_od->score),
              "ondemand negative zero preserved");
        check_edge_record_equal(*escaped_dom, *escaped_od);
      }
      const std::string bulk =
          R"([{"id":1,"score":0.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":1},"mode":"fast","extra":null},)"
          R"({"id":2,"score":2.5,"active":false,"label":"b","point":[3,4],)"
          R"("pair_value":["m",5],"tuple_value":[6,true],)"
          R"("table":{"x":2},"mode":"safe","extra":7}])";
      auto bulk_dom =
          reflect::json::parse<std::vector<stability_edge_record>>(bulk);
      auto bulk_od = reflect::json::ondemand::parse<
          std::vector<stability_edge_record>>(bulk);
      auto bulk_doc = reflect::json::parse(bulk);
      check(bulk_dom.has_value() && bulk_od.has_value() &&
                bulk_doc.has_value(),
            "vector batch parse");
      if (bulk_dom && bulk_od && bulk_doc) {
        check_eq(bulk_dom->size(), std::size_t{2});
        check_eq(bulk_od->size(), std::size_t{2});
        check_eq(bulk_dom->at(0).table.at("x"), 1);
        check_eq(bulk_dom->at(1).table.at("x"), 2);
        check(bulk_dom->at(1).mode == stability_mode::safe,
              "batch enum mode");
        auto legacy = reflect::engine::from_document<
            std::vector<stability_edge_record>>(*bulk_doc);
        check(legacy.has_value(), "batch legacy parse");
        if (legacy) {
          check_eq(legacy->size(), std::size_t{2});
          check_eq(legacy->at(1).label, std::string{"b"});
        }
      }
      const std::string duplicate =
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],)"
          R"("table":{"x":5},"mode":"fast","extra":null,"id":2})";
      check_all_parsers(duplicate, parse_options{}, 2, "last wins");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      check_all_parsers(duplicate, first, 1, "first wins");
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto reject_dom =
          reflect::json::parse<stability_edge_record>(duplicate, reject);
      auto reject_od = reflect::json::ondemand::parse<stability_edge_record>(
          duplicate, reject);
      check(!reject_dom.has_value() && !reject_od.has_value(),
            "reject duplicate both fail");
      if (!reject_dom && !reject_od) {
        check_eq(reject_dom.error().code, error_code::duplicate_key);
        check_eq(reject_od.error().code, error_code::duplicate_key);
      }
      auto rejected = [&](const std::string& input,
                          const parse_options& options,
                          std::string_view what) {
        auto dom =
            reflect::json::parse<stability_edge_record>(input, options);
        auto od = reflect::json::ondemand::parse<stability_edge_record>(
            input, options);
        check(!dom.has_value() && !od.has_value(),
              std::string{what} + ": expected typed failures");
        auto doc = reflect::json::parse(input, options);
        if (!doc) {
          check_eq(dom.error().code, doc.error().code);
        } else {
          auto legacy_dom =
              reflect::engine::from_document<stability_edge_record>(*doc);
          if (legacy_dom) {
            fail(std::string{what} + ": legacy DOM unexpectedly succeeded");
          }
          check_eq(dom.error().code, legacy_dom.error().code);
          check_eq(dom.error().message, legacy_dom.error().message);
          check_eq(dom.error().path, legacy_dom.error().path);
        }
        auto od_doc = reflect::json::ondemand::parse(input, options);
        if (!od_doc) {
          check_eq(od.error().code, od_doc.error().code);
          check_eq(od.error().offset, od_doc.error().offset);
          return;
        }
        auto legacy_od = od_doc->root().get<stability_edge_record>();
        if (legacy_od) {
          fail(std::string{what} +
               ": legacy ondemand unexpectedly succeeded");
        }
        check_eq(od.error().code, legacy_od.error().code);
        check_eq(od.error().message, legacy_od.error().message);
        check_eq(od.error().path, legacy_od.error().path);
        check_eq(od.error().offset, legacy_od.error().offset);
      };
      const std::string bad_bodies[] = {
          R"({"id":1})",
          R"({"id":"1","score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":null})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":null})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"oops","extra":null})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":"s"},)"
          R"("mode":"fast","extra":null})",
          R"({"id":1,"score":1e999,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":null})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,2],"table":{"x":5},)"
          R"("mode":"fast","extra":null})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":1.5})",
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":null} trailing)",
          "}",
          "{\"a\":",
      };
      for (const std::string& input : bad_bodies) {
        rejected(input, parse_options{}, "malformed/default");
        rejected(input, reject, "malformed/reject");
      }
      const std::string truncated =
          R"({"id":1,"score":1.5,"active":true,"label":"a","point":[1,2],)"
          R"("pair_value":["k",3],"tuple_value":[4,false],"table":{"x":5},)"
          R"("mode":"fast","extra":null)";
      rejected(truncated, parse_options{}, "unclosed object");

      const auto arr = reflect::json::parse<std::array<int, 3>>("[1,2,3]");
      check(arr.has_value() && (*arr)[2] == 3, "array reflection parse");
      auto arr_bad = reflect::json::parse<std::array<int, 3>>("[1,2]");
      check(!arr_bad.has_value(), "array size mismatch rejected");
      if (!arr_bad) {
        check_eq(arr_bad.error().code, error_code::type_mismatch);
        check_eq(arr_bad.error().message,
                 std::string{"array size mismatch: expected 3"});
      }
      const auto pair_value =
          reflect::json::parse<std::pair<std::string, int>>(
              R"(["k",4])");
      check(pair_value.has_value() && pair_value->second == 4,
            "pair reflection parse");
      const auto tuple_value =
          reflect::json::parse<std::tuple<int, bool, std::string>>(
              R"([5,true,"z"])");
      check(tuple_value.has_value() && std::get<1>(*tuple_value),
            "tuple reflection parse");
      auto tuple_bad =
          reflect::json::parse<std::tuple<int, bool>>("[1]");
      check(!tuple_bad.has_value(), "tuple size mismatch rejected");
      if (!tuple_bad) {
        check_eq(tuple_bad.error().message,
                 std::string{"array size mismatch: expected 2"});
      }
      const auto ordered_map =
          reflect::json::parse<std::map<std::string, int>>(
              R"({"b":2,"a":1})");
      check(ordered_map.has_value(), "map reflection parse");
      if (ordered_map) {
        check_eq(ordered_map->at("a"), 1);
        check_eq(ordered_map->at("b"), 2);
        check_eq(reflect::json::stringify(*ordered_map),
                 std::string{R"({"a":1,"b":2})"});
      }
      auto map_bad =
          reflect::json::parse<std::map<std::string, int>>(
              R"({"a":"x"})");
      check(!map_bad.has_value(), "map value type rejected");
      if (!map_bad) {
        check_eq(map_bad.error().path, std::string{"/a"});
        check_eq(map_bad.error().message,
                 std::string{"field 'a': expected integer"});
      }
      const std::string duplicate_map = R"({"a":1,"a":2})";
      const auto map_last =
          reflect::json::parse<std::map<std::string, int>>(duplicate_map);
      const auto map_first =
          reflect::json::parse<std::map<std::string, int>>(duplicate_map,
                                                            first);
      check(map_last.has_value() && map_last->at("a") == 2,
            "map last wins");
      check(map_first.has_value() && map_first->at("a") == 1,
            "map first wins");
      auto map_reject =
          reflect::json::parse<std::map<std::string, int>>(duplicate_map,
                                                            reject);
      check(!map_reject.has_value(), "map reject duplicate");
      if (!map_reject) {
        check_eq(map_reject.error().code, error_code::duplicate_key);
      }
      const auto named_enum =
          reflect::json::parse<stability_mode>(R"("safe")");
      check(named_enum.has_value() && *named_enum == stability_mode::safe,
            "named enum parse");
      check_eq(reflect::json::stringify(stability_mode::fast),
               std::string{R"("fast")"});
      auto enum_bad =
          reflect::json::parse<stability_mode>(R"("oops")");
      check(!enum_bad.has_value(), "unknown enum rejected");
      if (!enum_bad) {
        check_eq(enum_bad.error().message,
                 std::string{"unknown enum value 'oops'"});
      }
      auto enum_non_string =
          reflect::json::parse<stability_mode>("2");
      check(!enum_non_string.has_value(), "named enum rejects integer");
      if (!enum_non_string) {
        check_eq(enum_non_string.error().message,
                 std::string{"expected enum name"});
      }
      const auto plain_enum =
          reflect::json::parse<stability_plain_mode>("2");
      check(plain_enum.has_value() &&
                *plain_enum == stability_plain_mode::high,
            "plain numeric enum parse");
      auto plain_bad =
          reflect::json::parse<stability_plain_mode>(R"("high")");
      check(!plain_bad.has_value(), "plain enum rejects string");
      if (!plain_bad) {
        check_eq(plain_bad.error().message,
                 std::string{"expected integer"});
      }
      auto map_doc = reflect::json::parse(R"({"x":7,"y":8})");
      check(map_doc.has_value(), "string_view map document");
      if (map_doc) {
        auto views = reflect::engine::from_document<
            std::map<std::string_view, int>>(*map_doc);
        check(views.has_value(), "string_view map extraction");
        if (views) {
          check_eq(views->at("x"), 7);
          check_eq(views->at("y"), 8);
        }
      }
    }};

// @test stability.scanner.stage2.bit_indexer_and_scalar_reclass
[[maybe_unused]] static const registrar test_stability_scanner_stage2{
    "stability.scanner.stage2.bit_indexer_and_scalar_reclass", [] {
      auto same_tokens = [](const auto& left, const auto& right) {
        if (left.size() != right.size()) {
          return false;
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
          const auto& a = left.at(i);
          const auto& b = right.at(i);
          if (a.begin != b.begin || a.end != b.end ||
              a.subtree_end != b.subtree_end || a.count != b.count ||
              a.kind != b.kind) {
            return false;
          }
        }
        return true;
      };
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;

      const std::string nested =
          std::string(64, '[') + "true" + std::string(64, ']');
      auto nested_fast = reflect::json::scanner::build(nested);
      auto nested_legacy =
          reflect::json::scanner::build(nested, reject);
      check(nested_fast.has_value() && nested_legacy.has_value(),
            "nested 64 arrays parse both paths");
      if (nested_fast && nested_legacy) {
        check_eq(nested_fast->size(), std::size_t{65});
        check_eq(nested_fast->at(0).kind,
                 reflect::json::scanner::token_kind::array);
        check_eq(nested_fast->at(0).count, std::uint32_t{1});
        check_eq(nested_fast->at(0).subtree_end, std::uint32_t{65});
        check_eq(nested_fast->at(0).end,
                 static_cast<std::uint32_t>(nested.size()));
        check_eq(nested_fast->at(64).kind,
                 reflect::json::scanner::token_kind::true_value);
        check_eq(nested_fast->at(64).begin, std::uint32_t{64});
        check_eq(nested_fast->at(64).end, std::uint32_t{68});
        check(same_tokens(*nested_fast, *nested_legacy),
              "nested stage2 matches legacy tape");
      }

      const char* atoms[] = {"true", "false", "null", "0",
                             "-12", "3.5e-2", "\"s\"",
                             "\"a\\u0042b\""};
      const reflect::json::scanner::token_kind kinds[] = {
          reflect::json::scanner::token_kind::true_value,
          reflect::json::scanner::token_kind::false_value,
          reflect::json::scanner::token_kind::null_value,
          reflect::json::scanner::token_kind::number,
          reflect::json::scanner::token_kind::number,
          reflect::json::scanner::token_kind::number,
          reflect::json::scanner::token_kind::string,
          reflect::json::scanner::token_kind::string_escaped,
      };
      const std::size_t counts[] = {1, 2, 17, 32, 63, 64, 65, 128, 129};
      for (const std::size_t count : counts) {
        std::string input = "[";
        std::size_t offset = 1;
        std::vector<std::size_t> begins;
        begins.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            input.push_back(',');
            ++offset;
          }
          begins.push_back(offset);
          input += atoms[i % 8];
          offset += std::string_view{atoms[i % 8]}.size();
        }
        input.push_back(']');
        const std::size_t root_end = input.size();
        input += " \t\n";
        auto fast = reflect::json::scanner::build(input);
        auto legacy = reflect::json::scanner::build(input, reject);
        if (!fast || !legacy) {
          fail("token boundary input failed: count " +
               std::to_string(count));
        }
        check_eq(fast->size(), count + 1);
        check(same_tokens(*fast, *legacy),
              "bit indexer boundary parity: " + std::to_string(count));
        check_eq(fast->at(0).kind,
                 reflect::json::scanner::token_kind::array);
        check_eq(fast->at(0).count,
                 static_cast<std::uint32_t>(count));
        check_eq(fast->at(0).end,
                 static_cast<std::uint32_t>(root_end));
        check_eq(fast->at(0).subtree_end,
                 static_cast<std::uint32_t>(count + 1));
        for (std::size_t i = 0; i < count; ++i) {
          const auto& item = fast->at(i + 1);
          check_eq(item.kind, kinds[i % 8]);
          check_eq(item.begin,
                   static_cast<std::uint32_t>(begins[i]));
          check_eq(std::string_view{input.data() + item.begin,
                                    item.end - item.begin},
                   std::string_view{atoms[i % 8]});
          check_eq(item.subtree_end, std::uint32_t{0});
        }
      }

      struct root_case {
        const char* input;
        reflect::json::scanner::token_kind kind;
      };
      const root_case roots[] = {
          {"true", reflect::json::scanner::token_kind::true_value},
          {"false", reflect::json::scanner::token_kind::false_value},
          {"null", reflect::json::scanner::token_kind::null_value},
          {"0", reflect::json::scanner::token_kind::number},
          {"-0", reflect::json::scanner::token_kind::number},
          {"1.25e+3", reflect::json::scanner::token_kind::number},
          {"\"s\"", reflect::json::scanner::token_kind::string},
          {"\"a\\nb\"",
           reflect::json::scanner::token_kind::string_escaped},
      };
      for (const root_case& item : roots) {
        auto scanned = reflect::json::scanner::build(item.input);
        check(scanned.has_value(), std::string{"root "} + item.input);
        if (scanned) {
          check_eq(scanned->size(), std::size_t{1});
          check_eq(scanned->at(0).kind, item.kind);
          check_eq(scanned->at(0).begin, std::uint32_t{0});
          check_eq(scanned->at(0).end,
                   static_cast<std::uint32_t>(
                       std::string_view{item.input}.size()));
        }
      }
      const std::string padded = "[1]  \t\n";
      auto trimmed = reflect::json::scanner::build(padded);
      check(trimmed.has_value() && trimmed->size() == 2,
            "padded array parses");
      if (trimmed) {
        check_eq(trimmed->at(1).begin, std::uint32_t{1});
        check_eq(trimmed->at(1).end, std::uint32_t{2});
        check_eq(trimmed->at(0).end, std::uint32_t{3});
      }

      const std::string long_number =
          "[0." + std::string(80, '0') + "1]";
      auto long_number_scan =
          reflect::json::scanner::build(long_number);
      check(long_number_scan.has_value() && long_number_scan->size() == 2,
            "long scalar crosses blocks");
      if (long_number_scan) {
        const auto& item = long_number_scan->at(1);
        check_eq(item.kind, reflect::json::scanner::token_kind::number);
        check_eq(item.begin, std::uint32_t{1});
        check_eq(item.end,
                 static_cast<std::uint32_t>(long_number.size() - 1));
      }
      const std::string long_escaped =
          "[\"" + std::string(70, 'a') + "\\u0041" +
          std::string(70, 'b') + "\"]";
      auto long_escaped_scan =
          reflect::json::scanner::build(long_escaped);
      check(long_escaped_scan.has_value() && long_escaped_scan->size() == 2,
            "long escaped string crosses blocks");
      if (long_escaped_scan) {
        const auto& item = long_escaped_scan->at(1);
        check_eq(item.kind,
                 reflect::json::scanner::token_kind::string_escaped);
        check_eq(item.end,
                 static_cast<std::uint32_t>(long_escaped.size() - 1));
      }
      const std::string unicode_string =
          "[\"" + std::string(63, 'x') + "\xC3\xA9\"]";
      auto unicode_scan = reflect::json::scanner::build(unicode_string);
      check(unicode_scan.has_value() && unicode_scan->size() == 2,
            "utf8 string across block boundary");
      if (unicode_scan) {
        check_eq(unicode_scan->at(1).kind,
                 reflect::json::scanner::token_kind::string);
        check_eq(unicode_scan->at(1).end,
                 static_cast<std::uint32_t>(unicode_string.size() - 1));
      }
      parse_options lenient;
      lenient.validate_utf8 = false;
      const std::string bad_utf8 =
          "[\"" + std::string(65, 'x') + "\xFF\"]";
      auto lenient_scan =
          reflect::json::scanner::build(bad_utf8, lenient);
      auto strict_scan = reflect::json::scanner::build(bad_utf8);
      check(lenient_scan.has_value(), "lenient utf8 accepts raw byte");
      check(!strict_scan.has_value(), "strict utf8 rejects raw byte");
      if (!strict_scan) {
        check_eq(strict_scan.error().code, error_code::invalid_utf8);
      }
      parse_options trailing;
      trailing.allow_trailing = true;
      auto trailing_scan =
          reflect::json::scanner::build("[1,true] trailing", trailing);
      check(trailing_scan.has_value() && trailing_scan->size() == 3,
            "allow_trailing stage2 fallback");
      if (trailing_scan) {
        check_eq(trailing_scan->at(0).count, std::uint32_t{2});
        check_eq(trailing_scan->at(0).end, std::uint32_t{8});
      }

      for (const std::size_t count :
           {std::size_t{200}, std::size_t{3}, std::size_t{129},
            std::size_t{1}, std::size_t{64}, std::size_t{300}}) {
        std::string repeated = "[";
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            repeated.push_back(',');
          }
          repeated += "true";
        }
        repeated.push_back(']');
        auto scanned = reflect::json::scanner::build(repeated);
        auto legacy = reflect::json::scanner::build(repeated, reject);
        if (!scanned || !legacy) {
          fail("repeated build failed: " + std::to_string(count));
        }
        check_eq(scanned->size(), count + 1);
        check(same_tokens(*scanned, *legacy),
              "repeated stage2 build parity: " + std::to_string(count));
        check_eq(scanned->at(count).kind,
                 reflect::json::scanner::token_kind::true_value);
      }
    }};

// @test stability.builder.io.char_enum_hash_stream_validate
[[maybe_unused]] static const registrar test_stability_builder_io_edges{
    "stability.builder.io.char_enum_hash_stream_validate", [] {
      using reflect::json::builder;
      using reflect::json::builder_options;
      const auto build_ok = [](builder& input,
                               std::string_view what) -> document {
        auto built = input.build();
        if (!built) {
          fail(std::string{what} + ": " +
               reflect::test::describe(built.error()));
        }
        return std::move(*built);
      };

      builder text;
      char raw[3] = {'x', 'y', 'z'};
      text.value(raw);
      const document raw_doc = build_ok(text, "raw array");
      check_eq(raw_doc.root().as_string(), std::string_view{"xyz"});
      const char bare[3] = {'q', 'r', 's'};
      text.value(bare);
      const document bare_doc = build_ok(text, "const array");
      check_eq(bare_doc.root().as_string(), std::string_view{"qrs"});
      char terminated[4] = {'a', 'b', 'c', '\0'};
      text.value(terminated);
      const document term_doc = build_ok(text, "terminated array");
      check_eq(term_doc.root().as_string(), std::string_view{"abc"});
      char embedded[4] = {'a', '\0', 'b', 'c'};
      text.value(embedded);
      const document embedded_doc = build_ok(text, "embedded nul");
      check_eq(embedded_doc.root().as_string().size(), std::size_t{4});
      check_eq(embedded_doc.root().as_string(),
               std::string_view{"a\0bc", 4});
      const std::string encoded = reflect::json::stringify(embedded_doc);
      check_eq(encoded, std::string{R"("a\u0000bc")"});
      const document decoded = dom_ok(encoded);
      check_eq(decoded.root().as_string(), std::string_view{"a\0bc", 4});
      char nulls[2] = {'\0', '\0'};
      text.value(nulls);
      const document null_doc = build_ok(text, "all nul array");
      check_eq(null_doc.root().as_string().size(), std::size_t{1});
      check_eq(null_doc.root().as_string(), std::string_view{"\0", 1});
      text.value("literal");
      const document literal_doc = build_ok(text, "literal");
      check_eq(literal_doc.root().as_string(), std::string_view{"literal"});
      const char* null_pointer = nullptr;
      text.value(null_pointer);
      const document null_ptr_doc = build_ok(text, "null pointer");
      check(null_ptr_doc.root().is_null(), "null char pointer is null");
      text.begin_array().value(embedded).value(raw).end_array();
      const document array_doc = build_ok(text, "char array container");
      check_eq(array_doc.root().size(), std::size_t{2});
      check_eq(array_doc.root()[0].as_string(),
               std::string_view{"a\0bc", 4});

      builder enums;
      enums.value(stability_mode::safe);
      const document named_doc = build_ok(enums, "named enum");
      check_eq(named_doc.root().as_string(), std::string_view{"safe"});
      enums.value(stability_plain_mode::high);
      const document plain_doc = build_ok(enums, "plain enum");
      check_eq(plain_doc.root().as_int64(), std::int64_t{2});
      enums.value(std::vector<stability_mode>{stability_mode::fast,
                                              stability_mode::safe});
      const document enum_vec_doc = build_ok(enums, "enum vector");
      check_eq(reflect::json::stringify(enum_vec_doc),
               std::string{R"(["fast","safe"])"});
      const stability_mode invalid = static_cast<stability_mode>(9);
      enums.begin_object().key("bad").value(invalid);
      check(enums.failed(), "invalid enum latches");
      check_eq(enums.error().code, error_code::type_mismatch);
      check_eq(enums.error().message,
               std::string{"enum value is not listed in reflect_enum"});
      auto enum_build = enums.build();
      check(!enum_build.has_value(), "invalid enum build fails");
      enums.clear();
      enums.value(stability_plain_mode::low);
      const document recovered_enum = build_ok(enums, "enum recovery");
      check_eq(recovered_enum.root().as_int64(), std::int64_t{1});

      builder numbers;
      for (const double value :
           {std::numeric_limits<double>::quiet_NaN(),
            std::numeric_limits<double>::infinity(),
            -std::numeric_limits<double>::infinity()}) {
        numbers.clear();
        numbers.number(value);
        check(numbers.failed(), "non-finite builder number latches");
        check_eq(numbers.error().code, error_code::number_out_of_range);
        check_eq(numbers.error().message,
                 std::string{"number() requires a finite double value"});
        auto built = numbers.build();
        check(!built.has_value(), "non-finite build fails");
        if (!built) {
          check_eq(built.error().message,
                   std::string{"number() requires a finite double value"});
        }
      }
      numbers.clear();
      numbers.begin_object()
          .key("ok")
          .integer(1)
          .key("measure")
          .value(stability_measure{
              std::numeric_limits<double>::infinity()});
      check(numbers.failed(), "reflected non-finite latches");
      check_eq(numbers.error().code, error_code::number_out_of_range);
      check_eq(numbers.error().message,
               std::string{"value contains a non-finite number"});
      check_eq(numbers.depth(), std::size_t{1});
      auto measure_build = numbers.build();
      check(!measure_build.has_value(),
            "reflected non-finite build fails");
      numbers.clear();
      numbers.value(-0.0);
      const document negative_zero = build_ok(numbers, "negative zero");
      check(std::signbit(negative_zero.root().as_double()),
            "builder preserves negative zero");

      builder reject;
      reject.begin_object();
      for (int index = 0; index < 1200; ++index) {
        reject.key("k" + std::to_string(index)).integer(index);
      }
      reject.key("k1100").integer(-1);
      check(reject.failed(), "large object duplicate latches");
      check_eq(reject.error().code, error_code::duplicate_key);
      check_eq(reject.error().message,
               std::string{"duplicate object key 'k1100'"});
      auto reject_build = reject.build();
      check(!reject_build.has_value(), "large duplicate build fails");
      reject.clear();
      reject.integer(5);
      const document recovered_reject = build_ok(reject, "reject recover");
      check_eq(recovered_reject.root().as_int64(), std::int64_t{5});

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder last(last_options);
      last.begin_object();
      for (int index = 0; index < 600; ++index) {
        last.key("k" + std::to_string(index)).integer(index);
      }
      last.key("k0")
          .begin_object()
          .key("inner")
          .integer(1)
          .end_object()
          .key("k0")
          .integer(9)
          .key("k599")
          .integer(-3)
          .end_object();
      const document last_doc = build_ok(last, "last wins hash");
      check_eq(last_doc.root().size(), std::size_t{600});
      check_eq(last_doc.root().key_at(0), std::string_view{"k0"});
      check_eq(last_doc.root()["k0"].as_int64(), std::int64_t{9});
      check_eq(last_doc.root()["k599"].as_int64(), std::int64_t{-3});
      check_eq(last_doc.root()["k300"].as_int64(), std::int64_t{300});

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder first(first_options);
      first.begin_object()
          .key("dup")
          .integer(1)
          .key("child")
          .begin_object()
          .key("dup")
          .integer(2)
          .key("dup")
          .integer(3)
          .end_object()
          .key("dup")
          .integer(4)
          .end_object();
      const document first_doc = build_ok(first, "first wins frames");
      check_eq(reflect::json::stringify(first_doc),
               std::string{R"({"dup":1,"child":{"dup":2}})"});

      const std::filesystem::path empty;
      auto read = reflect::json::io::read_text_file(empty);
      check(!read.has_value(), "empty read path fails");
      if (!read) {
        check_eq(read.error().code, error_code::custom);
        check_eq(read.error().message,
                 std::string{"file does not exist: ''"});
      }
      auto parsed_file = reflect::json::io::parse_file(empty);
      check(!parsed_file.has_value(), "empty parse_file path fails");
      if (!parsed_file) {
        check_eq(parsed_file.error().message,
                 std::string{"file does not exist: ''"});
      }
      auto written = reflect::json::io::write_text_file(empty, "payload");
      check(!written.has_value(), "empty write path fails");
      if (!written) {
        check_eq(written.error().code, error_code::custom);
        check_eq(written.error().message,
                 std::string{"cannot open file '' for writing"});
      }
      const document empty_doc = dom_ok("{}");
      auto write_doc = reflect::json::io::write_file(empty, empty_doc);
      auto write_val = reflect::json::io::write_file(empty,
                                                     empty_doc.root());
      check(!write_doc.has_value() && !write_val.has_value(),
            "empty write_file paths fail");
      if (!write_doc && !write_val) {
        check_eq(write_doc.error().message,
                 std::string{"cannot open file '' for writing"});
        check_eq(write_val.error().message, write_doc.error().message);
      }

      const std::string ndjson =
          "{\"id\":1,\"mode\":\"fast\"}\n{\"id\":2,\"mode\":\"safe\"}\n";
      auto stream_items =
          reflect::json::parse_many_typed<stability_stream_item>(
              ndjson, reflect::json::stream::stream_format::newline_delimited);
      check(stream_items.has_value(), "typed ndjson parse");
      if (stream_items) {
        check_eq(stream_items->size(), std::size_t{2});
        check_eq(stream_items->at(0).id, 1);
        check(stream_items->at(1).mode == stability_mode::safe,
              "stream enum mode");
      }
      const std::string sequence =
          std::string{'\x1e'} + "{\"id\":3,\"mode\":\"safe\"}\n" +
          "{\"id\":4,\"mode\":\"fast\"}\n";
      auto sequence_items =
          reflect::json::parse_many_typed<stability_stream_item>(
              sequence,
              reflect::json::stream::stream_format::json_sequence);
      check(!sequence_items.has_value(),
            "json_sequence missing second prefix rejected");
      auto valid_sequence =
          reflect::json::parse_many_typed<stability_stream_item>(
              std::string{'\x1e'} + "{\"id\":3,\"mode\":\"safe\"}\n" +
                  std::string{'\x1e'} + "{\"id\":4,\"mode\":\"fast\"}\n",
              reflect::json::stream::stream_format::json_sequence);
      check(valid_sequence.has_value(),
            "json_sequence records parse");
      if (valid_sequence) {
        check_eq(valid_sequence->size(), std::size_t{2});
        check_eq(valid_sequence->at(0).id, 3);
      }
      const std::string comma_array =
          R"([{"id":5,"mode":"fast"},{"id":6,"mode":"safe"}])";
      auto array_items =
          reflect::json::parse_many_typed<stability_stream_item>(
              comma_array,
              reflect::json::stream::stream_format::comma_delimited_array);
      check(array_items.has_value() && array_items->size() == 2,
            "comma_delimited_array typed parse");
      check(reflect::json::validate("{\"a\":[1,2]}").has_value(),
            "validate accepts document");
      check(reflect::json::is_valid("{}"), "is_valid true");
      check(!reflect::json::is_valid("{\"a\":}"), "is_valid false");
      auto validated_count = reflect::json::validate_many("1\n2\n3\n");
      check(validated_count.has_value() && *validated_count == 3,
            "validate_many count");
      check(reflect::json::is_valid_many("1 2 3"),
            "is_valid_many true");
      check(!reflect::json::is_valid_many("1 x"), "is_valid_many false");
      auto empty_count = reflect::json::validate_many(" \n\t ");
      check(empty_count.has_value() && *empty_count == 0,
            "validate_many whitespace-only");
      auto bad_many = reflect::json::validate_many(
          "{\"id\":1}\n{\"id\":}\n");
      check(!bad_many.has_value(), "validate_many malformed fails");
      if (!bad_many) {
        check_eq(bad_many.error().code, error_code::syntax);
        check_eq(std::string_view{bad_many.error().path},
                 std::string_view{"/1"});
      }
      auto bad_typed = reflect::json::parse_many_typed<stability_stream_item>(
          "{\"id\":1,\"mode\":\"fast\"}\n{\"id\":2,\"mode\":\"oops\"}\n",
          reflect::json::stream::stream_format::newline_delimited);
      check(!bad_typed.has_value(), "stream typed enum error");
      if (!bad_typed) {
        check_eq(bad_typed.error().code, error_code::type_mismatch);
      }
      auto stream = reflect::json::stream::parse_many(
          "1\n2\n", reflect::json::stream::stream_format::newline_delimited);
      std::vector<kind> kinds;
      for (const auto& item : stream) {
        kinds.push_back(item.type());
      }
      check_eq(kinds.size(), std::size_t{2});
      check(!stream.failed(), "stream iteration completes");
    }};


struct stability_default_container_record {
  std::vector<int> values{1, 2};
  std::map<std::string, int> table{{"old", 1}};
};

[[maybe_unused]] auto reflect_fields(
    const stability_default_container_record&) {
  return std::tuple{
      reflect::engine::field{"values",
                             &stability_default_container_record::values},
      reflect::engine::field{"table",
                             &stability_default_container_record::table},
  };
}

// @test stability.audit.default_containers_and_exponent_overflow
[[maybe_unused]] static const registrar test_stability_audit_containers{
    "stability.audit.default_containers_and_exponent_overflow", [] {
      const std::string replaced =
          R"({"values":[3],"table":{"new":7}})";
      const std::string empty = R"({"values":[],"table":{}})";
      for (const std::string& input : {replaced, empty}) {
        auto dom = reflect::json::parse<stability_default_container_record>(
            input);
        auto od = reflect::json::ondemand::parse<
            stability_default_container_record>(input);
        auto spaced = reflect::json::ondemand::parse<
            stability_default_container_record>(
            " { \"values\" : " +
            (input == replaced ? std::string{"[ 3 ]"}
                               : std::string{"[ ]"}) +
            " , \"table\" : " +
            (input == replaced ? std::string{"{ \"new\" : 7 }"}
                               : std::string{"{ }"}) +
            " } ");
        check(dom.has_value() && od.has_value() && spaced.has_value(),
              "default container parse succeeds");
        if (dom && od && spaced) {
          if (input == replaced) {
            check_eq(od->values.size(), std::size_t{1});
            check_eq(od->values[0], 3);
            check_eq(od->table.size(), std::size_t{1});
            check_eq(od->table.at("new"), 7);
            check(std::get<0>(*dom->table.begin()) == "new" &&
                      od->table.find("old") == od->table.end(),
                  "direct map replaced default entries");
            check_eq(spaced->values, dom->values);
            check_eq(spaced->table, dom->table);
          } else {
            check(od->values.empty(), "empty vector clears default value");
            check(od->table.empty(), "empty map clears default entries");
            check(dom->values.empty() && dom->table.empty(),
                  "dom clears default containers");
            check(spaced->values.empty() && spaced->table.empty(),
                  "fallback clears default containers");
          }
        }
      }

      const std::string valid_long_fraction =
          "0." + std::string(999, '0') + "1e1000";
      auto valid = reflect::json::ondemand::parse<double>(
          valid_long_fraction);
      check(valid.has_value() && *valid == 1.0,
            "long fractional zero run with matching exponent");

      const std::string overflowed =
          "0." + std::string(999, '0') + "1e10000";
      auto od_overflow =
          reflect::json::ondemand::parse<double>(overflowed);
      auto dom_overflow = reflect::json::parse<double>(overflowed);
      check(!od_overflow.has_value(), "ondemand rejects overflowing exponent");
      check(!dom_overflow.has_value(), "dom rejects overflowing exponent");
      if (!od_overflow) {
        check_eq(od_overflow.error().code,
                 error_code::number_out_of_range);
      }
      if (!dom_overflow) {
        check_eq(dom_overflow.error().code,
                 error_code::number_out_of_range);
      }

      const std::string valid_fraction_limit =
          "0." + std::string(99999, '0') + "1e100000";
      auto fraction_limit = reflect::json::ondemand::parse<double>(
          valid_fraction_limit);
      check(fraction_limit.has_value() && *fraction_limit == 1.0,
            "fraction digit limit boundary is exact");

      const std::string past_fraction_limit =
          "0." + std::string(100000, '0') + "1e100001";
      auto fraction_fallback = reflect::json::ondemand::parse<double>(
          past_fraction_limit);
      check(fraction_fallback.has_value() && *fraction_fallback == 1.0,
            "fraction limit overflow falls back to exact parse");

      const std::string max_exponent =
          "0." + std::string(99999, '0') + "1e100022";
      auto exponent_limit =
          reflect::json::ondemand::parse<double>(max_exponent);
      check(exponent_limit.has_value() && *exponent_limit == 1e22,
            "maximum fast exponent boundary is exact");

      const std::string past_exponent =
          "0." + std::string(99999, '0') + "1e100023";
      auto exponent_fallback =
          reflect::json::ondemand::parse<double>(past_exponent);
      check(exponent_fallback.has_value() && *exponent_fallback == 1e23,
            "exponent limit overflow falls back to exact parse");

      auto dom_fraction_limit = reflect::json::parse<double>(
          valid_fraction_limit);
      auto dom_past_fraction = reflect::json::parse<double>(
          past_fraction_limit);
      auto dom_exponent_limit = reflect::json::parse<double>(max_exponent);
      auto dom_past_exponent = reflect::json::parse<double>(past_exponent);
      check(dom_fraction_limit.has_value() &&
                *dom_fraction_limit == *fraction_limit,
            "DOM fraction digit boundary matches on-demand");
      check(dom_past_fraction.has_value() &&
                *dom_past_fraction == *fraction_fallback,
            "DOM past fraction boundary matches on-demand");
      check(dom_exponent_limit.has_value() &&
                *dom_exponent_limit == *exponent_limit,
            "DOM exponent boundary matches on-demand");
      check(dom_past_exponent.has_value() &&
                *dom_past_exponent == *exponent_fallback,
            "DOM past exponent boundary matches on-demand");
    }};

bool property_number_equal(const reflect::engine::value &left, const reflect::engine::value &right) {
  if (left.is_int64() && right.is_int64()) { return left.as_int64() == right.as_int64(); }
  if (left.is_int64() != right.is_int64()) {
    const std::int64_t integer = left.is_int64() ? left.as_int64() : right.as_int64();
    const double floating = left.is_int64() ? right.as_double() : left.as_double();
    constexpr double lower = -9223372036854775808.0;
    constexpr double upper = 9223372036854775808.0;
    if (!(floating >= lower && floating < upper)) { return false; }
    if (std::trunc(floating) != floating) { return false; }
    return static_cast<std::int64_t>(floating) == integer;
  }
  return left.as_double() == right.as_double();
}

bool property_values_equal(const reflect::engine::value &left, const reflect::engine::value &right) {
  if (left.is_number() || right.is_number()) {
    if (!left.is_number() || !right.is_number()) { return false; }
    return property_number_equal(left, right);
  }
  if (left.type() != right.type()) { return false; }
  switch (left.type()) {
  case kind::null_value:
    return true;
  case kind::boolean:
    return left.as_bool() == right.as_bool();
  case kind::string:
    return left.as_string() == right.as_string();
  case kind::array: {
    if (left.size() != right.size()) { return false; }
    for (std::size_t index = 0; index < left.size(); ++index) {
      if (!property_values_equal(left[index], right[index])) { return false; }
    }
    return true;
  }
  case kind::object: {
    if (left.size() != right.size()) { return false; }
    for (std::size_t index = 0; index < left.size(); ++index) {
      const std::string_view key = left.key_at(index);
      const std::optional<reflect::engine::value> found = right.find(key);
      if (!found.has_value()) { return false; }
      if (!property_values_equal(left[index], *found)) { return false; }
    }
    return true;
  }
  case kind::integer:
  case kind::floating:
    return property_number_equal(left, right);
  }
  return false;
}

const std::vector<std::string> &property_dom_corpus() {
  static const std::vector<std::string> corpus = {
      "null",
      "true",
      "false",
      "0",
      "-0",
      "1",
      "1.0",
      "-0.0",
      "1e2",
      "1e-5",
      "9223372036854775807",
      "-9223372036854775808",
      "9223372036854775808",
      "18446744073709551615",
      "1.7976931348623157e308",
      R"("simple")",
      R"("a\nb\t\"\\\/\b\f\r")",
      R"("\u0041\u00e9\ud83d\ude00\u0000")",
      "\"caf\xc3\xa9 \xe2\x82\xac\"",
      "[]",
      "{}",
      "[1,2,3]",
      R"([null,true,false,"x",{"k":[1.5,-0.0]}])",
      R"({"z":1,"a":{"b":[1,2],"c":{"b":[],"a":{}}},"m":"v"})",
      R"({"a":1,"a":2,"b":{"c":3,"c":4}})",
      R"({"a":1,"\u0061":2})",
      R"({"a\/b":"x\/y","~k~":{"~0":1}})",
  };
  return corpus;
}

const std::vector<std::string> &property_scanner_corpus() {
  static const std::vector<std::string> corpus = {
      "null",
      "true",
      "false",
      "0",
      "-0.0",
      "1.5e2",
      R"("plain")",
      R"("esc\n\u00e9")",
      "\"caf\xc3\xa9\"",
      "[]",
      "{}",
      "[1,2,3]",
      R"({"a":1,"b":[true,null,"x"],"c":{"d":{"e":[]}}})",
      R"({"a\/b":"x\/y","~k~":{"~0":1}})",
      " \t[ { \"a\" : [ 1 , -2.5 , { \"b\" : \"c\" } ] } ] \n",
  };
  return corpus;
}

bool property_verify_tape_value(std::string_view input, const reflect::json::scanner::structural_index &index,
                                const reflect::engine::value &value, std::size_t &cursor, std::string &why) {
  auto bad = [&](const char *message) {
    why = message;
    return false;
  };
  if (cursor >= index.size()) { return bad("token cursor out of range"); }
  const auto &item = index.at(cursor);
  const std::size_t token_index = cursor;
  const std::size_t begin = item.begin;
  const std::size_t end = item.end;
  if (begin >= end || end > input.size()) { return bad("token bounds"); }
  if (item.is_container()) {
    if (item.subtree_end <= token_index || item.subtree_end > index.size()) {
      return bad("container subtree_end bounds");
    }
    if (item.kind == reflect::json::scanner::token_kind::array) {
      if (!value.is_array() || input[begin] != '[' || input[end - 1] != ']' || item.count != value.size()) {
        return bad("array token/kind/count mismatch");
      }
      std::size_t next = token_index + 1;
      for (std::size_t i = 0; i < value.size(); ++i) {
        if (!property_verify_tape_value(input, index, value[i], next, why)) { return false; }
      }
      if (next != item.subtree_end) { return bad("array subtree_end mismatch"); }
      cursor = next;
      return true;
    }
    if (!value.is_object() || input[begin] != '{' || input[end - 1] != '}' || item.count != value.size()) {
      return bad("object token/kind/count mismatch");
    }
    std::size_t next = token_index + 1;
    for (std::size_t i = 0; i < value.size(); ++i) {
      if (next >= index.size()) { return bad("missing object key"); }
      const auto &key = index.at(next);
      if (!key.is_string() || key.begin >= key.end || key.end > input.size() || key.end - key.begin < 2 ||
          input[key.begin] != '"' || input[key.end - 1] != '"' || key.subtree_end != 0 || key.count != 0) {
        return bad("malformed object key token");
      }
      std::string decoded;
      reflect::engine::error decode_error;
      const std::string_view body = input.substr(key.begin + 1, key.end - key.begin - 2);
      if (!reflect::json::scanner::decode_string(body, key.begin + 1, decoded, decode_error) ||
          decoded != value.key_at(i)) {
        return bad("object key decode/value mismatch");
      }
      ++next;
      if (!property_verify_tape_value(input, index, value[i], next, why)) { return false; }
    }
    if (next != item.subtree_end) { return bad("object subtree_end mismatch"); }
    cursor = next;
    return true;
  }
  if (item.subtree_end != 0 || item.count != 0) { return bad("scalar metadata"); }
  const std::string_view lexeme = input.substr(begin, end - begin);
  cursor = token_index + 1;
  using reflect::json::scanner::token_kind;
  switch (item.kind) {
  case token_kind::null_value:
    return value.is_null() && lexeme == "null" ? true : bad("null mismatch");
  case token_kind::true_value:
    return value.is_bool() && value.as_bool() && lexeme == "true" ? true : bad("true mismatch");
  case token_kind::false_value:
    return value.is_bool() && !value.as_bool() && lexeme == "false" ? true : bad("false mismatch");
  case token_kind::number: {
    auto parsed = reflect::json::parse(lexeme);
    if (!value.is_number() || !parsed || !property_values_equal(parsed->root(), value)) {
      return bad("number mismatch");
    }
    return true;
  }
  case token_kind::string:
  case token_kind::string_escaped: {
    if (!value.is_string() || end - begin < 2 || input[begin] != '"' || input[end - 1] != '"') {
      return bad("string mismatch");
    }
    const std::string_view body = input.substr(begin + 1, end - begin - 2);
    std::string decoded;
    reflect::engine::error decode_error;
    if (!reflect::json::scanner::decode_string(body, begin + 1, decoded, decode_error) ||
        decoded != value.as_string()) {
      return bad("string content mismatch");
    }
    const bool has_escape = body.find('\\') != std::string_view::npos;
    if ((item.kind == token_kind::string_escaped) != has_escape) { return bad("string escaped flag mismatch"); }
    return true;
  }
  default:
    return bad("unexpected token kind");
  }
}

void property_check_scanner_structure(std::string_view input, std::string_view what) {
  const std::string label = std::string{what} + " " + quote(input);
  auto dom = reflect::json::parse(input);
  check(dom.has_value(), label + ": DOM parse failed");
  auto scanned = reflect::json::scanner::build(input);
  check(scanned.has_value(), label + ": scanner build failed");
  if (!dom || !scanned) { return; }
  check(!scanned->empty(), label + ": scanner produced no tokens");
  if (scanned->empty()) { return; }
  const reflect::json::scanner::token &root_token = scanned->at(0);
  if (root_token.is_container()) { check_eq(static_cast<std::size_t>(root_token.subtree_end), scanned->size()); }
  const std::size_t first = input.find_first_not_of(" \t\n\r");
  const std::size_t last = input.find_last_not_of(" \t\n\r");
  check(first != std::string_view::npos && last != std::string_view::npos, label + ": input has no tokens");
  if (first != std::string_view::npos && last != std::string_view::npos) {
    check_eq(static_cast<std::size_t>(root_token.begin), first);
    check_eq(static_cast<std::size_t>(root_token.end), last + 1);
  }
  std::size_t cursor = 0;
  std::string why;
  const bool ok = property_verify_tape_value(input, *scanned, dom->root(), cursor, why);
  check(ok, label + ": " + why);
  check_eq(cursor, scanned->size());
}

// @test stability.property.dom_roundtrip_canonical
[[maybe_unused]] static const registrar test_stability_property_dom_roundtrip{
    "stability.property.dom_roundtrip_canonical", [] {
      for (const std::string &input : property_dom_corpus()) {
        const std::string label = "dom roundtrip " + quote(input);
        const document first = dom_ok(input);
        const std::string serialized = reflect::json::stringify(first);
        auto reparsed = reflect::json::parse(serialized);
        check(reparsed.has_value(), label + ": serialized text parses");
        if (reparsed) {
          check(property_values_equal(first.root(), reparsed->root()),
                label + ": parse-stringify-parse semantic equality");
          check_eq(clean_string(canonical(reflect::json::stringify(*reparsed)), label + " canonical reparsed"),
                   clean_string(canonical(serialized), label + " canonical serialized"));
        }
        const std::string canon = clean_string(canonical(input), label + " canonical");
        auto canon_dom = reflect::json::parse(canon);
        check(canon_dom.has_value(), label + ": canonical output parses");
        if (canon_dom) {
          check(property_values_equal(first.root(), canon_dom->root()), label + ": canonical preserves semantic value");
        }
        check_eq(clean_string(canonical(canon), label + " canonical twice"), canon);
        check_eq(clean_string(canonical(serialized), label + " canonical serialized"), canon);
      }

      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      const std::string duplicates = R"({"a":1,"\u0061":2,"b":{"c":3,"c":4}})";
      const document dom_last = dom_ok(duplicates, last);
      const document dom_first = dom_ok(duplicates, first);
      check_eq(reflect::json::stringify(dom_last), std::string{R"({"a":2,"b":{"c":4}})"});
      check_eq(reflect::json::stringify(dom_first), std::string{R"({"a":1,"b":{"c":3}})"});
      auto rejected = reflect::json::parse(duplicates, reject);
      check(!rejected.has_value(), "DOM duplicate reject fails");
      if (!rejected) {
        check_eq(rejected.error().code, error_code::duplicate_key);
        check_eq(rejected.error().offset, std::size_t{7});
      }
      reflect::json::clean::canonical_options canon_last;
      canon_last.duplicates = duplicate_keys::last_wins;
      reflect::json::clean::canonical_options canon_first;
      canon_first.duplicates = duplicate_keys::first_wins;
      reflect::json::clean::canonical_options canon_reject;
      canon_reject.duplicates = duplicate_keys::reject;
      check_eq(clean_string(canonical(duplicates, canon_last), "canonical last wins"),
               std::string{R"({"a":2,"b":{"c":4}})"});
      check_eq(clean_string(canonical(duplicates, canon_first), "canonical first wins"),
               std::string{R"({"a":1,"b":{"c":3}})"});
      auto canon_dup_reject = canonical(duplicates, canon_reject);
      check(!canon_dup_reject.has_value(), "canonical duplicate reject fails");
      if (!canon_dup_reject) {
        check_eq(canon_dup_reject.error().code, error_code::duplicate_key);
        check_eq(canon_dup_reject.error().offset, std::size_t{7});
      }

      for (const char *text : {"1e999", "-1e999", "1e309", "1.7976931348623159e308", "-1.7976931348623159e308"}) {
        const std::string input{text};
        const std::string label = "overflow " + input;
        auto parsed = reflect::json::parse(input);
        check(!parsed.has_value(), label + ": DOM rejects");
        if (!parsed) { check_eq(parsed.error().code, error_code::number_out_of_range); }
        auto od_doc = reflect::json::ondemand::parse(input);
        if (od_doc) {
          auto as_double = od_doc->root().get_double();
          check(!as_double.has_value(), label + ": on-demand get_double fails");
          if (!as_double) { check_eq(as_double.error().code, error_code::number_out_of_range); }
        }
        auto canon = canonical(input);
        check(!canon.has_value(), label + ": canonical rejects");
        if (!canon) { check_eq(canon.error().code, error_code::number_out_of_range); }
      }
      for (const char *text : {"NaN", "Infinity", "-Infinity", "nan", "inf"}) {
        const std::string input{text};
        const std::string label = "nonfinite literal " + input;
        check(!reflect::json::parse(input).has_value(), label + ": DOM rejects");
        check(!reflect::json::ondemand::parse(input).has_value(), label + ": on-demand rejects");
        check(!reflect::json::ondemand::parse<double>(input).has_value(), label + ": on-demand typed rejects");
        check(!canonical(input).has_value(), label + ": canonical rejects");
      }
    }};

enum class stability_prop_mode : int { off = 0, on = 1, automatic = 2 };

auto reflect_enum(const stability_prop_mode &) {
  return std::tuple{
      reflect::engine::enum_entry<stability_prop_mode>{stability_prop_mode::off, "off"},
      reflect::engine::enum_entry<stability_prop_mode>{stability_prop_mode::on, "on"},
      reflect::engine::enum_entry<stability_prop_mode>{stability_prop_mode::automatic, "auto"},
  };
}

struct stability_prop_record {
  std::int64_t id = 0;
  bool active = false;
  std::string name;
  std::vector<int> values;
  std::array<int, 3> triple{0, 0, 0};
  std::pair<std::string, int> pair_value;
  std::tuple<int, bool, std::string> tuple_value;
  std::map<std::string, int> table;
  stability_prop_mode mode = stability_prop_mode::off;
  std::optional<int> extra;
};

[[maybe_unused]] auto reflect_fields(const stability_prop_record &) {
  return std::tuple{
      reflect::engine::field{"id", &stability_prop_record::id},
      reflect::engine::field{"active", &stability_prop_record::active},
      reflect::engine::field{"name", &stability_prop_record::name},
      reflect::engine::field{"values", &stability_prop_record::values},
      reflect::engine::field{"triple", &stability_prop_record::triple},
      reflect::engine::field{"pair_value", &stability_prop_record::pair_value},
      reflect::engine::field{"tuple_value", &stability_prop_record::tuple_value},
      reflect::engine::field{"table", &stability_prop_record::table},
      reflect::engine::field{"mode", &stability_prop_record::mode},
      reflect::engine::field{"extra", &stability_prop_record::extra},
  };
}

void property_check_record_equal(const stability_prop_record &actual, const stability_prop_record &expected,
                                 std::string_view what) {
  const std::string label{what};
  check_eq(actual.id, expected.id);
  check_eq(actual.active, expected.active);
  check_eq(actual.name, expected.name);
  check(actual.values == expected.values, label + ": values");
  check(actual.triple == expected.triple, label + ": triple");
  check(actual.pair_value == expected.pair_value, label + ": pair_value");
  check(actual.tuple_value == expected.tuple_value, label + ": tuple_value");
  check(actual.table == expected.table, label + ": table");
  check(actual.mode == expected.mode, label + ": mode");
  check(actual.extra == expected.extra, label + ": extra");
}

// @test stability.property.dom_ondemand_typed_parity
[[maybe_unused]] static const registrar test_stability_property_typed_parity{
    "stability.property.dom_ondemand_typed_parity", [] {
      const std::vector<std::string> inputs = {
          R"({"id":7,"active":true,"name":"alpha","values":[1,-2,3],"triple":[4,5,6],"pair_value":["k",8],"tuple_value":[9,true,"z"],"table":{"b":2,"a":1},"mode":"on"})",
          R"({ "name" : "caf\u00e9\/\\\"q\"" , "mode" : "auto" , "extra" : 11 , "table" : { "x\/y" : -3 , "~z" : 4 } , "tuple_value" : [ 0 , false , "" ] , "pair_value" : [ "" , 0 ] , "triple" : [ 0 , 0 , 0 ] , "values" : [ ] , "active" : false , "id" : 0 })",
          R"({"id":-9223372036854775808,"active":true,"name":"","values":[0],"triple":[1,2,3],"pair_value":["p",-1],"tuple_value":[-5,true,"t"],"table":{},"mode":"off","extra":null})",
      };
      for (const std::string &input : inputs) {
        const std::string label = "typed parity " + quote(input);
        auto dom_doc = reflect::json::parse(input);
        auto od_doc = reflect::json::ondemand::parse(input);
        auto dom_typed = reflect::json::parse<stability_prop_record>(input);
        auto od_typed = reflect::json::ondemand::parse<stability_prop_record>(input);
        check(dom_doc.has_value(), label + ": DOM document");
        check(od_doc.has_value(), label + ": on-demand document");
        check(dom_typed.has_value(),
              label + ": DOM typed " + (dom_typed ? std::string{} : reflect::test::describe(dom_typed.error())));
        check(od_typed.has_value(),
              label + ": on-demand typed " + (od_typed ? std::string{} : reflect::test::describe(od_typed.error())));
        if (!dom_doc || !od_doc || !dom_typed || !od_typed) { continue; }
        property_check_record_equal(*dom_typed, *od_typed, label);
        auto from_dom = reflect::json::from_document<stability_prop_record>(*dom_doc);
        check(from_dom.has_value(), label + ": from_document");
        if (from_dom) { property_check_record_equal(*from_dom, *dom_typed, label + " from_document"); }
        auto od_doc_typed = od_doc->to<stability_prop_record>();
        check(od_doc_typed.has_value(), label + ": document to<T>");
        if (od_doc_typed) { property_check_record_equal(*od_doc_typed, *dom_typed, label + " document to<T>"); }
        check_eq(dom_doc->root()["id"].as_int64(), od_doc->root()["id"].as_int64());
        check_eq(dom_doc->root()["active"].as_bool(), od_doc->root()["active"].as_bool());
        check_eq(dom_doc->root()["name"].as_string(), od_doc->root()["name"].as_string());
        check_eq(dom_doc->root()["values"].size(), od_doc->root()["values"].size());
        check_eq(dom_doc->root()["triple"].size(), od_doc->root()["triple"].size());
        check_eq(dom_doc->root()["table"].size(), od_doc->root()["table"].size());
        check_eq(dom_doc->root()["mode"].as_string(), od_doc->root()["mode"].as_string());
        const std::string dom_text = reflect::json::stringify(*dom_typed);
        const std::string od_text = reflect::json::stringify(*od_typed);
        check_eq(dom_text, od_text);
        check_eq(clean_string(canonical(reflect::json::stringify(*dom_doc)), label + " canonical document"),
                 clean_string(canonical(input), label + " canonical input"));
      }

      const auto first = reflect::json::parse<stability_prop_record>(inputs[0]);
      check(first.has_value(), "first record DOM parse");
      if (first) {
        check_eq(first->id, std::int64_t{7});
        check(first->active, "first record active");
        check_eq(first->name, std::string{"alpha"});
        check(first->values == std::vector<int>{1, -2, 3}, "first record values");
        check(first->triple == std::array<int, 3>{4, 5, 6}, "first record triple");
        check(first->pair_value == std::pair<std::string, int>{"k", 8}, "first record pair");
        check(first->tuple_value == std::tuple<int, bool, std::string>{9, true, "z"}, "first record tuple");
        check(first->table == (std::map<std::string, int>{{"a", 1}, {"b", 2}}), "first record table");
        check(first->mode == stability_prop_mode::on, "first record mode");
        check(!first->extra.has_value(), "first record missing optional");
      }
      const std::string bad_type =
          R"({"id":"oops","active":true,"name":"alpha","values":[1,-2,3],"triple":[4,5,6],"pair_value":["k",8],"tuple_value":[9,true,"z"],"table":{"b":2,"a":1},"mode":"on"})";
      auto dom_bad = reflect::json::parse<stability_prop_record>(bad_type);
      auto od_bad = reflect::json::ondemand::parse<stability_prop_record>(bad_type);
      check(!dom_bad.has_value(), "DOM typed bad type fails");
      if (!dom_bad) {
        check_eq(dom_bad.error().code, error_code::type_mismatch);
        check_eq(dom_bad.error().path, std::string{"/id"});
      }
      check(!od_bad.has_value(), "on-demand typed bad type fails");
      if (!od_bad) {
        check_eq(od_bad.error().code, error_code::type_mismatch);
        check_eq(od_bad.error().path, std::string{"/id"});
      }
      const std::string missing =
          R"({"active":true,"name":"alpha","values":[1,-2,3],"triple":[4,5,6],"pair_value":["k",8],"tuple_value":[9,true,"z"],"table":{"b":2,"a":1},"mode":"on"})";
      auto dom_missing = reflect::json::parse<stability_prop_record>(missing);
      auto od_missing = reflect::json::ondemand::parse<stability_prop_record>(missing);
      check(!dom_missing.has_value(), "DOM typed missing field fails");
      if (!dom_missing) {
        check_eq(dom_missing.error().code, error_code::missing_field);
        check_eq(dom_missing.error().path, std::string{"/id"});
      }
      check(!od_missing.has_value(), "on-demand typed missing field fails");
      if (!od_missing) {
        check_eq(od_missing.error().code, error_code::missing_field);
        check_eq(od_missing.error().path, std::string{"/id"});
      }
    }};

// @test stability.property.scanner_structural_invariants
[[maybe_unused]] static const registrar test_stability_property_scanner{
    "stability.property.scanner_structural_invariants", [] {
      for (const std::string &input : property_scanner_corpus()) {
        property_check_scanner_structure(input, "scanner corpus");
      }
      const std::vector<std::string> invalid = {
          R"({"a":})", "[1,]", "01", "\"unterminated", "NaN", "tru", "1 2", "[1 2]", R"({"a" 1})", " ",
      };
      for (const std::string &input : invalid) {
        check(!reflect::json::parse(input).has_value(), "DOM rejects invalid " + quote(input));
        check(!reflect::json::scanner::build(input).has_value(), "scanner rejects invalid " + quote(input));
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      const std::string duplicate = R"({"a":1,"a":2})";
      auto dom_last = reflect::json::parse(duplicate);
      auto dom_first = reflect::json::parse(duplicate, first);
      check(dom_last.has_value() && dom_last->root().size() == 1, "DOM last wins dedupes duplicate");
      check(dom_first.has_value() && dom_first->root().size() == 1, "DOM first wins dedupes duplicate");
      if (dom_last) { check_eq(dom_last->root()["a"].as_int64(), std::int64_t{2}); }
      if (dom_first) { check_eq(dom_first->root()["a"].as_int64(), std::int64_t{1}); }
      auto scanned_default = reflect::json::scanner::build(duplicate);
      check(scanned_default.has_value(), "scanner default duplicate build");
      if (scanned_default) {
        check_eq(scanned_default->size(), std::size_t{5});
        check_eq(scanned_default->at(0).kind, reflect::json::scanner::token_kind::object);
        check_eq(scanned_default->at(0).count, std::uint32_t{2});
        check_eq(scanned_default->at(0).subtree_end, std::uint32_t{5});
      }
      auto dom_rejected = reflect::json::parse(duplicate, reject);
      check(!dom_rejected.has_value(), "DOM duplicate reject");
      if (!dom_rejected) {
        check_eq(dom_rejected.error().code, error_code::duplicate_key);
        check_eq(dom_rejected.error().offset, std::size_t{7});
      }
      auto scanned_rejected = reflect::json::scanner::build(duplicate, reject);
      check(!scanned_rejected.has_value(), "scanner duplicate reject");
      if (!scanned_rejected) {
        check_eq(scanned_rejected.error().code, error_code::duplicate_key);
        check_eq(scanned_rejected.error().offset, std::size_t{7});
      }
      auto empty_array = reflect::json::scanner::build("[\n]");
      check(empty_array.has_value(), "scanner empty array");
      if (empty_array) {
        check_eq(empty_array->size(), std::size_t{1});
        check_eq(empty_array->at(0).kind, reflect::json::scanner::token_kind::array);
        check_eq(empty_array->at(0).begin, std::uint32_t{0});
        check_eq(empty_array->at(0).end, std::uint32_t{3});
        check_eq(empty_array->at(0).subtree_end, std::uint32_t{1});
        check_eq(empty_array->at(0).count, std::uint32_t{0});
      }
    }};

// @test stability.property.patch_diff_apply_roundtrip
[[maybe_unused]] static const registrar test_stability_property_patch{
    "stability.property.patch_diff_apply_roundtrip", [] {
      struct property_patch_pair {
        std::string left;
        std::string right;
        std::vector<std::string> needles;
      };
      const std::vector<property_patch_pair> pairs = {
          {R"({"a/b":{"c~d":1},"list":[1,2],"drop":true})",
           R"({"a/b":{"c~d":2,"e/f":3},"list":[1,2,3]})",
           {"/a~1b/c~0d", "/a~1b/e~1f", "/list/-", "/drop"}},
          {R"({"arr":[{"id":1},{"id":2},{"id":3},{"id":4}]})",
           R"({"arr":[{"id":1,"tag":"x"},{"id":2}]})",
           {"/arr/0/tag", "/arr/3", "/arr/2"}},
          {"1", "[1,2]", {}},
          {R"({"a":1})", "null", {}},
          {R"({"n":1,"neg":-0.0,"big":9223372036854775807,"huge":9223372036854775808,"k/~":{"~":[]}})",
           R"({"n":1.0,"neg":0,"big":-9223372036854775808,"huge":18446744073709551615,"k/~":{"~":[1]}})",
           {"/k~1~0/~0/-"}},
      };
      for (const property_patch_pair &pair : pairs) {
        const std::string label = "patch roundtrip " + quote(pair.left) + " -> " + quote(pair.right);
        const document left_doc = dom_ok(pair.left);
        const document right_doc = dom_ok(pair.right);
        const std::string left_before = reflect::json::stringify(left_doc);
        auto diff_doc = reflect::json::patch::diff(left_doc, right_doc);
        check(diff_doc.has_value(), label + ": diff succeeds");
        if (!diff_doc) { continue; }
        const std::string patch_text = reflect::json::stringify(*diff_doc);
        for (const std::string &needle : pair.needles) {
          check(patch_text.find(needle) != std::string::npos, label + ": patch contains " + needle);
        }
        auto reparsed_patch = reflect::json::parse(patch_text);
        check(reparsed_patch.has_value(), label + ": patch parses");
        if (reparsed_patch) {
          check(property_values_equal(reparsed_patch->root(), diff_doc->root()), label + ": patch roundtrip equality");
        }
        auto applied = reflect::json::patch::apply_patch(left_doc, *diff_doc);
        check(applied.has_value(), label + ": apply succeeds");
        if (applied) {
          check(property_values_equal(applied->root(), right_doc.root()), label + ": applied equals right");
          auto residual = reflect::json::patch::diff(*applied, right_doc);
          check(residual.has_value(), label + ": residual diff succeeds");
          if (residual) { check_eq(reflect::json::stringify(*residual), std::string{"[]"}); }
        }
        auto applied_text = reflect::json::patch::apply_patch(pair.left, patch_text);
        check(applied_text.has_value(), label + ": textual apply succeeds");
        if (applied_text) {
          check(property_values_equal(applied_text->root(), right_doc.root()),
                label + ": textual applied equals right");
        }
        auto diff_again = reflect::json::patch::diff(left_doc, right_doc);
        check(diff_again.has_value(), label + ": diff deterministic");
        if (diff_again) { check_eq(reflect::json::stringify(*diff_again), patch_text); }
        auto diff_json_result = reflect::json::patch::diff_json(pair.left, pair.right);
        check(diff_json_result.has_value(), label + ": diff_json succeeds");
        if (diff_json_result) { check_eq(reflect::json::stringify(*diff_json_result), patch_text); }
        check_eq(reflect::json::stringify(left_doc), left_before);
      }
    }};

// @test stability.property.builder_roundtrip_duplicates
[[maybe_unused]] static const registrar test_stability_property_builder{
    "stability.property.builder_roundtrip_duplicates", [] {
      const auto build_document = [](reflect::json::builder &input, std::string_view what) -> document {
        auto built = input.build();
        if (!built) { fail(std::string{what} + ": " + reflect::test::describe(built.error())); }
        return std::move(*built);
      };
      const auto stage_record = [](reflect::json::builder &out) -> reflect::json::builder & {
        return out.begin_object()
            .key("id").integer(7)
            .key("active").boolean(true)
            .key("name").string("build\xc3\xa9")
            .key("values").begin_array().integer(1).integer(-2).integer(3).end_array()
            .key("triple").begin_array().integer(4).integer(5).integer(6).end_array()
            .key("pair_value").begin_array().string("k").integer(8).end_array()
            .key("tuple_value").begin_array().integer(9).boolean(true).string("z").end_array()
            .key("table").begin_object().key("z").integer(1).key("a").integer(2).end_object()
            .key("mode").string("auto")
            .key("extra").integer(11)
            .end_object();
      };

      stability_prop_record expected;
      expected.id = 7;
      expected.active = true;
      expected.name = std::string{"build\xc3\xa9"};
      expected.values = std::vector<int>{1, -2, 3};
      expected.triple = std::array<int, 3>{4, 5, 6};
      expected.pair_value = std::pair<std::string, int>{"k", 8};
      expected.tuple_value = std::tuple<int, bool, std::string>{9, true, "z"};
      expected.table = std::map<std::string, int>{{"z", 1}, {"a", 2}};
      expected.mode = stability_prop_mode::automatic;
      expected.extra = 11;

      reflect::json::builder record_builder;
      stage_record(record_builder);
      const document built_doc = build_document(record_builder, "builder record");
      const std::string serialized = reflect::json::stringify(built_doc);
      auto dom_typed = reflect::json::parse<stability_prop_record>(serialized);
      auto od_typed = reflect::json::ondemand::parse<stability_prop_record>(serialized);
      check(dom_typed.has_value(),
            "builder DOM typed parse " + (dom_typed ? std::string{} : reflect::test::describe(dom_typed.error())));
      check(od_typed.has_value(),
            "builder on-demand typed parse " + (od_typed ? std::string{} : reflect::test::describe(od_typed.error())));
      if (dom_typed) { property_check_record_equal(*dom_typed, expected, "builder DOM typed"); }
      if (od_typed) { property_check_record_equal(*od_typed, expected, "builder on-demand typed"); }
      auto from_built = reflect::json::from_document<stability_prop_record>(built_doc);
      check(from_built.has_value(), "builder from_document");
      if (from_built) { property_check_record_equal(*from_built, expected, "builder from_document"); }
      auto dom_direct = reflect::json::parse(serialized);
      auto od_direct = reflect::json::ondemand::parse(serialized);
      check(dom_direct.has_value() && od_direct.has_value(), "builder document parses through DOM and on-demand");
      if (dom_direct) {
        check(property_values_equal(dom_direct->root(), built_doc.root()), "builder DOM roundtrip equality");
      }
      if (od_direct) {
        check_eq(od_direct->root()["name"].as_string(), std::string_view{expected.name});
        check_eq(od_direct->root()["extra"].as_int64(), std::int64_t{11});
      }

      reflect::json::builder reflected;
      reflected.value(expected);
      const document reflected_doc = build_document(reflected, "builder reflected");
      const std::string reflected_serialized = reflect::json::stringify(reflected_doc);
      check_eq(clean_string(canonical(reflected_serialized), "canonical reflected"),
               clean_string(canonical(serialized), "canonical staged"));
      auto reflected_typed = reflect::json::parse<stability_prop_record>(reflected_serialized);
      check(reflected_typed.has_value(), "builder value<T> typed parse");
      if (reflected_typed) { property_check_record_equal(*reflected_typed, expected, "builder value<T>"); }

      reflect::json::builder duplicate_reject;
      duplicate_reject.begin_object().key("a").integer(1).key("a").integer(2).end_object();
      check(duplicate_reject.failed(), "builder reject latches");
      check_eq(duplicate_reject.error().code, error_code::duplicate_key);
      check_eq(duplicate_reject.error().message, std::string{"duplicate object key 'a'"});
      auto rejected_build = duplicate_reject.build();
      check(!rejected_build.has_value(), "builder reject build fails");
      if (!rejected_build) { check_eq(rejected_build.error().code, error_code::duplicate_key); }
      duplicate_reject.clear();
      duplicate_reject.integer(7);
      const document recovered = build_document(duplicate_reject, "builder reject recovery");
      check_eq(recovered.root().as_int64(), std::int64_t{7});

      const auto build_policy = [&](duplicate_keys policy) -> document {
        reflect::json::builder_options options;
        options.duplicates = policy;
        reflect::json::builder out(options);
        out.begin_object()
            .key("a").integer(1).key("b").integer(2)
            .key("child").begin_object().key("x").integer(1).key("x").integer(2).end_object()
            .key("a").integer(9).end_object();
        return build_document(out, "builder duplicate policy");
      };
      const document first_dup = build_policy(duplicate_keys::first_wins);
      const document last_dup = build_policy(duplicate_keys::last_wins);
      check_eq(reflect::json::stringify(first_dup), std::string{R"({"a":1,"b":2,"child":{"x":1}})"});
      check_eq(reflect::json::stringify(last_dup), std::string{R"({"a":9,"b":2,"child":{"x":2}})"});
      check_eq(first_dup.root()["a"].as_int64(), std::int64_t{1});
      check_eq(first_dup.root()["child"]["x"].as_int64(), std::int64_t{1});
      check_eq(last_dup.root()["a"].as_int64(), std::int64_t{9});
      check_eq(last_dup.root()["child"]["x"].as_int64(), std::int64_t{2});
      for (const document *current : {&first_dup, &last_dup}) {
        const std::string text = reflect::json::stringify(*current);
        const document dom = dom_ok(text);
        auto od = reflect::json::ondemand::parse(text);
        check(od.has_value(), "builder duplicate on-demand parse");
        check(property_values_equal(current->root(), dom.root()), "builder duplicate DOM roundtrip");
        if (od) {
          check_eq(dom.root()["a"].as_int64(), od->root()["a"].as_int64());
          check_eq(dom.root()["b"].as_int64(), od->root()["b"].as_int64());
          check_eq(dom.root()["child"]["x"].as_int64(), od->root()["child"]["x"].as_int64());
        }
        check_eq(clean_string(canonical(text), "builder duplicate canonical"),
                 clean_string(canonical(reflect::json::stringify(dom)), "builder duplicate DOM canonical"));
      }
    }};

struct property_stream_scan {
  std::size_t count = 0;
  bool failed = false;
  reflect::engine::error error;
  std::vector<std::string> slices;
  std::vector<std::size_t> offsets;
};

property_stream_scan property_scan_stream(std::string_view input,
                                          const reflect::json::stream::stream_options &options) {
  property_stream_scan out;
  auto stream = reflect::json::stream::parse_many(input, options);
  for (;;) {
    auto next = stream.next();
    if (!next) {
      out.failed = true;
      out.error = next.error();
      break;
    }
    if (!*next) { break; }
    const auto &doc = **next;
    check(doc.valid(), "stream document valid");
    check_eq(doc.index(), out.count);
    check(doc.offset() <= input.size(), "stream doc offset in range");
    check(doc.offset() + doc.source().size() <= input.size(), "stream doc source bounds");
    check_eq(input.substr(doc.offset(), doc.source().size()), doc.source());
    out.slices.emplace_back(doc.source());
    out.offsets.push_back(doc.offset());
    ++out.count;
  }
  if (out.failed) {
    check(stream.failed(), "failed stream latches failed()");
    check(stream.at_end(), "failed stream ends");
    check(stream.error() != nullptr, "failed stream exposes error");
    if (stream.error() != nullptr) {
      check_eq(stream.error()->code, out.error.code);
      check_eq(stream.error()->offset, out.error.offset);
      check_eq(stream.error()->path, out.error.path);
    }
  } else {
    check(!stream.failed(), "successful stream not failed");
    check(stream.at_end(), "successful stream at end");
  }
  return out;
}

void property_check_validate_parity(std::string_view input, const reflect::json::stream::stream_options &options,
                                    const property_stream_scan &scan) {
  auto validated = reflect::json::validate_many(input, options);
  if (scan.failed) {
    check(!validated.has_value(), "validate_many rejects stream failure");
    if (!validated) {
      check_eq(validated.error().code, scan.error.code);
      check_eq(validated.error().offset, scan.error.offset);
      check_eq(validated.error().line, scan.error.line);
      check_eq(validated.error().column, scan.error.column);
      check_eq(validated.error().path, scan.error.path);
      check_eq(validated.error().message, scan.error.message);
    }
  } else {
    check(validated.has_value(), "validate_many accepts stream");
    if (validated) { check_eq(*validated, scan.count); }
  }
  check_eq(reflect::json::is_valid_many(input, options), !scan.failed);
}

// @test stability.property.stream_validate_consistency
[[maybe_unused]] static const registrar test_stability_property_stream {
  "stability.property.stream_validate_consistency", [] {
    using reflect::json::stream::stream_format;
    using reflect::json::stream::stream_options;
    struct property_valid_stream {
      std::string input;
      stream_format format;
      std::vector<std::string> slices;
    };
    const std::vector<property_valid_stream> valid = {
        {"1 2.5 true null \"x\" [1,2] {\"a\":3}",
         stream_format::whitespace_delimited,
         {"1", "2.5", "true", "null", "\"x\"", "[1,2]", "{\"a\":3}"}},
        {"{\"a\":1}\n\n [1, 2] \r\nfalse\n", stream_format::newline_delimited, {"{\"a\":1}", "[1, 2]", "false"}},
        {"{\"a\":1}, [2,3] , true", stream_format::comma_delimited, {"{\"a\":1}", "[2,3]", "true"}},
        {" [{\"a\":1}, 2, true] ", stream_format::comma_delimited_array, {"{\"a\":1}", "2", "true"}},
        {std::string{'\x1e'} + "1\n" + std::string{'\x1e'} + "[2]\n" + std::string{'\x1e'} + "false\n",
         stream_format::json_sequence,
         {"1", "[2]", "false"}},
    };
    for (const property_valid_stream &item : valid) {
      stream_options options;
      options.format = item.format;
      const property_stream_scan scan = property_scan_stream(item.input, options);
      check(!scan.failed, "valid stream scan succeeds");
      check_eq(scan.count, item.slices.size());
      check_eq(scan.slices.size(), item.slices.size());
      std::size_t search_from = 0;
      for (std::size_t index = 0; index < scan.slices.size() && index < item.slices.size(); ++index) {
        check_eq(scan.slices[index], item.slices[index]);
        const std::size_t found = item.input.find(item.slices[index], search_from);
        check(found != std::string::npos, "stream slice located");
        if (found != std::string::npos) {
          check_eq(scan.offsets[index], found);
          search_from = found + item.slices[index].size();
        }
      }
      property_check_validate_parity(item.input, options, scan);
    }

      const std::string ndjson = "{\"id\":1,\"mode\":\"fast\"}\n"
                                 "{\"id\":2,\"mode\":\"safe\"}\n";
      stream_options ndjson_options;
      ndjson_options.format = stream_format::newline_delimited;
      const property_stream_scan ndjson_scan = property_scan_stream(ndjson, ndjson_options);
      check(!ndjson_scan.failed, "typed ndjson scan succeeds");
      check_eq(ndjson_scan.count, std::size_t{2});
      property_check_validate_parity(ndjson, ndjson_options, ndjson_scan);
      auto typed_ndjson = reflect::json::parse_many_typed<stability_stream_item>(ndjson, ndjson_options);
      check(typed_ndjson.has_value(), "typed ndjson parse");
      if (typed_ndjson) {
        check_eq(typed_ndjson->size(), ndjson_scan.count);
        check_eq(typed_ndjson->at(0).id, 1);
        check_eq(typed_ndjson->at(1).id, 2);
        check(typed_ndjson->at(1).mode == stability_mode::safe, "typed ndjson mode");
      }
      const std::string comma_array = R"([{"id":3,"mode":"fast"},{"id":4,"mode":"safe"}])";
      stream_options array_options;
      array_options.format = stream_format::comma_delimited_array;
      const property_stream_scan array_scan = property_scan_stream(comma_array, array_options);
      check(!array_scan.failed, "typed array scan succeeds");
      check_eq(array_scan.count, std::size_t{2});
      property_check_validate_parity(comma_array, array_options, array_scan);
      auto typed_array = reflect::json::parse_many_typed<stability_stream_item>(comma_array, array_options);
      check(typed_array.has_value(), "typed comma array parse");
      if (typed_array) {
        check_eq(typed_array->size(), array_scan.count);
        check_eq(typed_array->at(1).id, 4);
      }

      parse_options duplicate_reject;
      duplicate_reject.duplicates = duplicate_keys::reject;
      struct property_error_stream {
        std::string input;
        stream_format format;
        parse_options value_options;
        std::size_t before;
        error_code code;
        std::string path;
      };
      const std::vector<property_error_stream> errors = {
          {R"({"a":})", stream_format::whitespace_delimited, parse_options{}, 0, error_code::syntax, "/0"},
          {"1 2 {\"a\":}", stream_format::whitespace_delimited, parse_options{}, 2, error_code::syntax, "/2"},
          {"1{}", stream_format::whitespace_delimited, parse_options{}, 1, error_code::syntax, "/1"},
          {"{\"a\":1}\n{\"a\":}\n", stream_format::newline_delimited, parse_options{}, 1, error_code::syntax, "/1"},
          {"1, ,2", stream_format::comma_delimited, parse_options{}, 1, error_code::syntax, "/1"},
          {"[1,2,]", stream_format::comma_delimited_array, parse_options{}, 2, error_code::syntax, "/2"},
          {"1,2", stream_format::comma_delimited_array, parse_options{}, 0, error_code::syntax, "/0"},
          {std::string{'\x1e'} + "1\n2\n", stream_format::json_sequence, parse_options{}, 1, error_code::syntax, "/1"},
          {"{\"a\":1,\"a\":2}\n{\"a\":3}\n", stream_format::newline_delimited, duplicate_reject, 0,
           error_code::duplicate_key, "/0"},
          {"{\"a\":1}\n{\"a\":2,\"a\":3}\n", stream_format::newline_delimited, duplicate_reject, 1,
           error_code::duplicate_key, "/1"},
          {bytes({'"', 0xFF, '"'}), stream_format::whitespace_delimited, parse_options{}, 0, error_code::invalid_utf8,
           "/0"},
      };
      for (const property_error_stream &item : errors) {
        stream_options options;
        options.format = item.format;
        options.value_options = item.value_options;
        const property_stream_scan scan = property_scan_stream(item.input, options);
        check(scan.failed, "error stream scan fails");
        check_eq(scan.count, item.before);
        check_eq(scan.error.code, item.code);
        check_eq(scan.error.path, item.path);
        check(scan.error.offset <= item.input.size(), "stream error offset in range");
        property_check_validate_parity(item.input, options, scan);
      }
    }
  };

// @test stability.property.clean_canonical_fingerprint_shape
[[maybe_unused]] static const registrar test_stability_property_clean{
    "stability.property.clean_canonical_fingerprint_shape", [] {
      struct property_clean_pair {
        std::string left;
        std::string right;
      };
      const std::vector<property_clean_pair> pairs = {
          {R"({"a":1,"b":[true,null,"x"]})", R"( { "b" : [ true , null , "x" ] , "a" : 1.0 } )"},
          {R"({"z":-0.0,"a":1e2,"m":1.0})", R"({"m":1,"a":100,"z":0})"},
          {R"({"a\/b":"caf\u00e9\/","x~y":"q"})", "{\"x~y\":\"q\",\"a/b\":\"caf\xc3\xa9/\"}"},
          {R"({"k":{"y":[1,2],"x":{"n":null}}})", R"({"k":{"x":{"n":null},"y":[1.0,2.0]}})"},
      };
      reflect::json::clean::pretty_options sorted_options;
      sorted_options.sort_keys = true;
      for (const property_clean_pair &pair : pairs) {
        const std::string label = "clean pair";
        const std::string canon_left = clean_string(canonical(pair.left), label + " canonical left");
        const std::string canon_right = clean_string(canonical(pair.right), label + " canonical right");
        check_eq(canon_left, canon_right);
        check_eq(clean_string(canonical(canon_left), label + " left twice"), canon_left);
        check_eq(clean_string(canonical(canon_right), label + " right twice"), canon_right);
        const std::string min_left = clean_string(minify(pair.left), label + " minify left");
        check_eq(clean_string(minify(min_left), label + " minify twice"), min_left);
        check_eq(clean_string(canonical(min_left), label + " canonical min"), canon_left);
        const std::string pretty_left = clean_string(pretty(pair.left), label + " pretty left");
        check_eq(clean_string(canonical(pretty_left), label + " canonical pretty"), canon_left);
        const std::string sorted_left = clean_string(pretty(pair.left, sorted_options), label + " pretty sorted");
        check_eq(clean_string(canonical(sorted_left), label + " canonical sorted"), canon_left);
        auto fp_left = fingerprint(pair.left);
        auto fp_right = fingerprint(pair.right);
        auto fp_canon = fingerprint(canon_left);
        auto fp_sorted = fingerprint(sorted_left);
        check(fp_left.has_value() && fp_right.has_value() && fp_canon.has_value() && fp_sorted.has_value(),
              label + " fingerprint succeeds");
        if (fp_left && fp_right && fp_canon && fp_sorted) {
          check_eq(fp_left->value, fp_right->value);
          check_eq(fp_left->value, fp_canon->value);
          check_eq(fp_left->value, fp_sorted->value);
          check_eq(fp_left->hex(), fp_right->hex());
          check_eq(fp_left->hex().size(), std::size_t{16});
        }
      }

      for (const char *text : {"1", "1.0", "1e0", "10e-1", "0.1e1"}) {
        const std::string input{text};
        check_eq(clean_string(canonical(input), "canonical one"), std::string{"1"});
        auto fp = fingerprint(input);
        auto fp_one = fingerprint("1");
        check(fp.has_value() && fp_one.has_value(), "fingerprint one");
        if (fp && fp_one) { check_eq(fp->value, fp_one->value); }
      }
      for (const char *text : {"0", "-0", "-0.0", "0e100", "0.000e-7"}) {
        const std::string input{text};
        check_eq(clean_string(canonical(input), "canonical zero"), std::string{"0"});
        auto fp = fingerprint(input);
        auto fp_zero = fingerprint("0");
        check(fp.has_value() && fp_zero.has_value(), "fingerprint zero");
        if (fp && fp_zero) { check_eq(fp->value, fp_zero->value); }
      }
      auto fp_one = fingerprint("1");
      auto fp_two = fingerprint("2");
      auto fp_arr = fingerprint("[1,2]");
      auto fp_arr_rev = fingerprint("[2,1]");
      auto fp_obj_a = fingerprint(R"({"a":1,"b":2})");
      auto fp_obj_b = fingerprint(R"({"b":2,"a":1})");
      check(fp_one && fp_two && fp_arr && fp_arr_rev && fp_obj_a && fp_obj_b, "fingerprint samples succeed");
      if (fp_one && fp_two && fp_arr && fp_arr_rev && fp_obj_a && fp_obj_b) {
        check(fp_one->value != fp_two->value, "distinct scalars hash apart");
        check(fp_arr->value != fp_arr_rev->value, "array order affects fingerprint");
        check_eq(fp_obj_a->value, fp_obj_b->value);
      }
      reflect::json::clean::canonical_options ascii_options;
      ascii_options.ascii_only = true;
      const std::string ascii_text = clean_string(canonical("\"caf\xc3\xa9\"", ascii_options), "ascii canonical");
      check_eq(ascii_text, std::string{"\"caf\\u00e9\""});
      check_eq(clean_string(canonical(ascii_text, ascii_options), "ascii canonical twice"), ascii_text);
      auto ascii_dom = reflect::json::parse(ascii_text);
      check(ascii_dom.has_value(), "ascii canonical parses");
      if (ascii_dom) { check_eq(ascii_dom->root().as_string(), std::string_view{"caf\xc3\xa9"}); }

      struct property_shape_pair {
        std::string left;
        std::string right;
      };
      const std::vector<property_shape_pair> shape_pairs = {
          {R"({"a":1,"b":"x","c":true})", R"({"c":true,"b":"y","a":2})"},
          {R"({"a":1,"b":[true,null,"x"]})", R"({"b":[false,null,"y"],"a":2})"},
      };
      for (const property_shape_pair &pair : shape_pairs) {
        auto left_shape = shape(pair.left);
        auto right_shape = shape(pair.right);
        check(left_shape.has_value() && right_shape.has_value(), "shape succeeds");
        if (left_shape && right_shape) { check_eq(*left_shape, *right_shape); }
      }
      check_eq(clean_string(shape(R"({"a":1,"b":"x","c":true})"), "shape"),
               std::string{"{\"type\":\"object\",\"fields\":{\"a\":"
                           "{\"type\":\"integer\"},\"b\":"
                           "{\"type\":\"string\"},\"c\":"
                           "{\"type\":\"boolean\"}},\"required\":"
                           "[\"a\",\"b\",\"c\"]}"});

      for (const char *text : {R"({"a":})", "[1,]", "\"unterminated", "tru"}) {
        const std::string input{text};
        check(!minify(input).has_value(), "minify rejects " + quote(input));
        check(!pretty(input).has_value(), "pretty rejects " + quote(input));
        check(!canonical(input).has_value(), "canonical rejects " + quote(input));
        check(!fingerprint(input).has_value(), "fingerprint rejects " + quote(input));
        check(!shape(input).has_value(), "shape rejects " + quote(input));
      }
      for (const char *text : {"1e999", "-1e999", "1.7976931348623159e308"}) {
        const std::string input{text};
        auto canon = canonical(input);
        check(!canon.has_value(), "canonical overflow rejects");
        if (!canon) { check_eq(canon.error().code, error_code::number_out_of_range); }
        auto fp = fingerprint(input);
        check(!fp.has_value(), "fingerprint overflow rejects");
        if (!fp) { check_eq(fp.error().code, error_code::number_out_of_range); }
        auto shaped = shape(input);
        check(!shaped.has_value(), "shape overflow rejects");
        if (!shaped) { check_eq(shaped.error().code, error_code::number_out_of_range); }
      }
    }};

// @test stability.audit.clean_stream_edge_matrix
[[maybe_unused]] static const registrar test_stability_audit_clean_stream_edges{
    "stability.audit.clean_stream_edge_matrix", [] {
      using reflect::json::stream_format;
      const std::string nul_key = R"({"a\u0000b":1,"a\u0000b":2})";
      check_eq(clean_string(canonical(nul_key), "nul key duplicate"),
               std::string{R"({"a\u0000b":2})"});
      reflect::json::clean::canonical_options first;
      first.duplicates = duplicate_keys::first_wins;
      check_eq(clean_string(canonical(nul_key, first), "nul first"),
               std::string{R"({"a\u0000b":1})"});
      check_eq(clean_string(canonical(R"({"a":1,"\u0061":2})"),
                            "escaped last wins"),
               std::string{R"({"a":2})"});
      check_eq(clean_string(canonical(R"({"a":1,"\u0061":null})"),
                            "duplicate null value"),
               std::string{R"({"a":null})"});
      const std::string sorted_dup = R"({"a":1,"\u0061":2})";
      check_eq(clean_string(pretty(sorted_dup,
                                   reflect::json::clean::pretty_options{
                                       .sort_keys = true}),
                            "pretty sorted duplicate keys"),
               std::string{"{\n  \"a\": 1,\n  \"\\u0061\": 2\n}"});
      check_eq(clean_string(prune(R"({"a":[1],"a":[2],"a":[]})"),
                            "prune trailing empty duplicate"),
               std::string{"{}"});
      check_eq(clean_string(merge(R"({"a":1,"\u0061":2})", "{}"),
                            "merge escaped duplicate"),
               std::string{R"({"a":2})"});
      check_eq(clean_string(shape(R"({"a":1,"\u0061":"x"})"),
                            "shape escaped duplicate"),
               std::string{"{\"type\":\"object\",\"fields\":{\"a\":"
                           "{\"type\":\"string\"}},\"required\":[\"a\"]}"});

      const std::size_t depth = 512;
      std::string deep(depth, '[');
      deep += '1';
      deep.append(depth, ']');
      check(pretty(deep).has_value(), "clean depth 512 pretty");
      check(canonical(deep).has_value(), "clean depth 512 canonical");
      check(prune(deep).has_value(), "clean depth 512 prune");
      std::string over(513, '[');
      over += '1';
      over.append(513, ']');
      check(!pretty(over).has_value(), "clean depth 513 pretty rejected");
      check(!canonical(over).has_value(), "clean depth 513 canonical rejected");
      check(!prune(over).has_value(), "clean depth 513 prune rejected");
      std::string hard(4096, '[');
      hard += '1';
      hard.append(4096, ']');
      parse_options huge;
      huge.max_depth = 4096;
      check(reflect::json::validate(hard, huge).has_value(),
            "validate hard depth 4096");
      auto hard_many = reflect::json::validate_many(hard,
                                                     stream_format::whitespace_delimited,
                                                     huge);
      check(hard_many.has_value() && *hard_many == 1,
            "validate_many hard depth 4096");

      auto nl = reflect::json::parse_many("1\r\n2\r\n",
                                          stream_format::newline_delimited);
      std::vector<std::string> nl_slices;
      for (const auto& doc : nl) { nl_slices.emplace_back(doc.source()); }
      check_eq(nl_slices.size(), std::size_t{2});
      check_eq(nl_slices[0], std::string{"1"});
      check_eq(nl_slices[1], std::string{"2"});
      auto bad_nl = reflect::json::validate_many("1\r2\n",
                                                 stream_format::newline_delimited);
      check(!bad_nl.has_value(), "newline CR-only separator rejected");
      if (!bad_nl) {
        check_eq(bad_nl.error().offset, std::size_t{2});
        check_eq(bad_nl.error().path, std::string{"/1"});
      }
      auto bad_comma = reflect::json::validate_many("1,,2",
                                                    stream_format::comma_delimited);
      check(!bad_comma.has_value(), "repeated comma rejected");
      if (!bad_comma) {
        check_eq(bad_comma.error().offset, std::size_t{2});
        check_eq(bad_comma.error().path, std::string{"/1"});
      }
      auto bad_array = reflect::json::validate_many("[1] x",
                                                    stream_format::comma_delimited_array);
      check(!bad_array.has_value(), "array trailing data rejected");
      if (!bad_array) {
        check_eq(bad_array.error().code, error_code::trailing_data);
        check_eq(bad_array.error().offset, std::size_t{4});
      }
      const std::string sequence = std::string{"\x1e"} + "1\n\x1e" + "2\n";
      check_eq(*reflect::json::validate_many(sequence, stream_format::json_sequence),
               std::size_t{2});
      auto missing_rs = reflect::json::validate_many("1 2",
                                                     stream_format::json_sequence);
      check(!missing_rs.has_value(), "sequence missing rs rejected");
      if (!missing_rs) {
        check_eq(missing_rs.error().offset, std::size_t{0});
        check_eq(missing_rs.error().path, std::string{"/0"});
      }

      const std::string valid = R"({"a":[1,2],"b":"x"})";
      auto one = reflect::json::validate(valid);
      auto many = reflect::json::validate_many(valid);
      check(one.has_value() && many.has_value() && *many == 1,
            "validate_many single document parity");
      const std::string broken = "{\n  \"a\": [1,]\n}";
      auto one_bad = reflect::json::validate(broken);
      auto many_bad = reflect::json::validate_many(broken);
      check(!one_bad.has_value() && !many_bad.has_value(),
            "validate_many malformed parity");
      if (!one_bad && !many_bad) {
        check_eq(many_bad.error().offset, one_bad.error().offset);
        check_eq(many_bad.error().line, one_bad.error().line);
        check_eq(many_bad.error().column, one_bad.error().column);
        check_eq(many_bad.error().path, std::string{"/0"});
      }
    }};

}  // namespace
