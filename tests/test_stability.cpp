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

}  // namespace
