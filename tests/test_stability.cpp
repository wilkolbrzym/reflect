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

[[maybe_unused]] auto reflect_enum(const stability_mode&) {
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

[[maybe_unused]] auto reflect_fields(const stability_measure&) {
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

[[maybe_unused]] auto reflect_fields(const stability_edge_record&) {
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

[[maybe_unused]] auto reflect_fields(const stability_stream_item&) {
  return std::tuple{
      reflect::engine::field{"id", &stability_stream_item::id},
      reflect::engine::field{"mode", &stability_stream_item::mode},
  };
}

[[maybe_unused]] void check_edge_record_equal(const stability_edge_record& left,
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


}  // namespace
