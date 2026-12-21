#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;
import reflect.json.scanner;
import reflect.json.serializer;
import reflect.json.parser;
import reflect.json.lexer;
import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::json::write_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;
import reflect.json.clean;
using reflect::json::clean::canonical;
using reflect::json::clean::conflict_policy;
using reflect::json::clean::fingerprint;
using reflect::json::clean::merge;
using reflect::json::clean::minify;
using reflect::json::clean::pretty;
using reflect::json::clean::prune;
using reflect::json::clean::shape;

namespace {
// Stage-1 test-local compatibility helpers mirroring the final public
// convenience API that is introduced with the reflect.json.reflect module.
namespace stage_compat {

[[maybe_unused]] inline std::string escape_token(std::string_view token) {
  std::string out;
  out.reserve(token.size());
  for (const char c : token) {
    if (c == '~') out += "~0";
    else if (c == '/') out += "~1";
    else out.push_back(c);
  }
  return out;
}

[[maybe_unused]] inline bool decode_segment(std::string_view raw, std::string& out) {
  out.clear();
  for (std::size_t i = 0; i < raw.size(); ++i) {
    if (raw[i] != '~') { out.push_back(raw[i]); continue; }
    if (i + 1 >= raw.size()) return false;
    const char code = raw[++i];
    if (code == '0') out.push_back('~');
    else if (code == '1') out.push_back('/');
    else return false;
  }
  return true;
}

[[maybe_unused]] inline bool pointer_index(std::string_view seg, std::size_t& out) noexcept {
  if (seg.empty() || (seg.size() > 1 && seg.front() == '0')) return false;
  std::size_t parsed = 0;
  for (const char c : seg) {
    if (c < '0' || c > '9') return false;
    const std::size_t d = static_cast<std::size_t>(c - '0');
    if (parsed > (std::numeric_limits<std::size_t>::max() - d) / 10) return false;
    parsed = parsed * 10 + d;
  }
  out = parsed;
  return true;
}

[[maybe_unused]] inline reflect::engine::error pointer_error(reflect::engine::error_code code,
                                            std::string message,
                                            std::string path) {
  return reflect::engine::error{0, std::move(message), code, 0, 0,
                                std::move(path)};
}

template <class T>
reflect::engine::result<T> parse(std::string_view input,
                                 const parse_options& options = {}) {
  auto parsed = reflect::json::parser::parse(input, options);
  if (!parsed) {
    return std::unexpected<reflect::engine::error>{std::move(parsed.error())};
  }
  return reflect::engine::from_document<T>(*parsed);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::document& doc) {
  return reflect::engine::from_document<T>(doc);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::value& input) {
  return reflect::engine::from_value<T>(input);
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::value& input,
                               std::string_view key) {
  const std::string path = "/" + escape_token(key);
  if (!input.is_object()) {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::type_mismatch,
                      "expected object", path)};
  }
  const std::optional<reflect::engine::value> found = input.find(key);
  if (!found.has_value()) {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::missing_key,
                      "missing key '" + std::string{key} + "'", path)};
  }
  auto parsed = reflect::engine::from_value<T>(*found);
  if (!parsed) {
    reflect::engine::error problem = std::move(parsed.error());
    problem.path = path + problem.path;
    return std::unexpected<reflect::engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
reflect::engine::result<T> get(const reflect::engine::document& doc,
                               std::string_view key) {
  return get<T>(doc.root(), key);
}

[[maybe_unused]] inline reflect::engine::result<reflect::engine::value> find_path(
    const reflect::engine::value& root, std::string_view pointer) {
  if (pointer.empty()) return root;
  if (pointer.front() != '/') {
    return std::unexpected<reflect::engine::error>{
        pointer_error(reflect::engine::error_code::invalid_pointer,
                      "pointer must start with '/'", std::string{pointer})};
  }
  reflect::engine::value current = root;
  std::size_t position = 1;
  for (;;) {
    const std::size_t slash = pointer.find('/', position);
    const std::size_t end = slash == std::string_view::npos ? pointer.size() : slash;
    std::string decoded;
    if (!decode_segment(pointer.substr(position, end - position), decoded)) {
      return std::unexpected<reflect::engine::error>{
          pointer_error(reflect::engine::error_code::invalid_pointer,
                        "invalid pointer escape", std::string{pointer})};
    }
    if (current.is_object()) {
      const std::optional<reflect::engine::value> found = current.find(decoded);
      if (!found.has_value()) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::missing_key,
                          "missing key '" + decoded + "'", std::string{pointer})};
      }
      current = *found;
    } else if (current.is_array()) {
      std::size_t index = 0;
      if (!pointer_index(decoded, index)) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::invalid_pointer,
                          "invalid array index in pointer", std::string{pointer})};
      }
      if (index >= current.size()) {
        return std::unexpected<reflect::engine::error>{
            pointer_error(reflect::engine::error_code::out_of_range,
                          "array index out of range", std::string{pointer})};
      }
      current = current[index];
    } else {
      return std::unexpected<reflect::engine::error>{
          pointer_error(reflect::engine::error_code::type_mismatch,
                        "pointer step into scalar value", std::string{pointer})};
    }
    if (slash == std::string_view::npos) break;
    position = slash + 1;
  }
  return current;
}

[[maybe_unused]] inline reflect::engine::result<reflect::engine::value> find_path(
    const reflect::engine::document& doc, std::string_view pointer) {
  return find_path(doc.root(), pointer);
}

template <class T>
reflect::engine::result<T> get_path(const reflect::engine::value& root,
                                    std::string_view pointer) {
  auto resolved = find_path(root, pointer);
  if (!resolved) {
    return std::unexpected<reflect::engine::error>{std::move(resolved.error())};
  }
  auto parsed = reflect::engine::from_value<T>(*resolved);
  if (!parsed) {
    reflect::engine::error problem = std::move(parsed.error());
    problem.path = std::string{pointer} + problem.path;
    return std::unexpected<reflect::engine::error>{std::move(problem)};
  }
  return parsed;
}

template <class T>
reflect::engine::result<T> get_path(const reflect::engine::document& doc,
                                    std::string_view pointer) {
  return get_path<T>(doc.root(), pointer);
}

}  // namespace stage_compat


std::string bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char byte : values) {
    out.push_back(static_cast<char>(byte));
  }
  return out;
}

document dom_ok(std::string_view input, const parse_options& options = {}) {
  auto parsed = reflect::json::parser::parse(input, options);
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
      check(!empty_array.root()[0].is_null() ||
                empty_array.root()[0].type() == kind::null_value,
            "index out of range safe");
      check_eq(empty_array.root()["x"].type(), kind::null_value);

      reflect::engine::builder object_builder;
      const auto object_index = object_builder.make_object_from(nullptr, 4);
      const document empty_object = object_builder.finish(object_index);
      check(empty_object.root().is_object(), "null member source makes object");
      check_eq(empty_object.root().size(), std::size_t{0});
      check(!empty_object.root().contains("x"), "empty object has no key");
      check_eq(reflect::json::stringify(empty_object), std::string{"{}"});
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
      auto reparsed = reflect::json::parser::parse(escaped);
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
          reflect::json::parser::parse(reflect::json::stringify(invalid_doc, options));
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
      auto dom_ok = reflect::json::parser::parse(unique, reject);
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
      auto dom_bad = reflect::json::parser::parse(duplicate, reject);
      check(!dom_bad.has_value(), "duplicate at end dom fails");
      if (!dom_bad) {
        check_eq(dom_bad.error().code, error_code::duplicate_key);
        check_eq(dom_bad.error().offset, duplicate_offset);
        check_eq(dom_bad.error().message,
                 std::string{"duplicate object key"});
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
      check(reflect::json::parser::parse(shaped).has_value(), "shape output is JSON");
      auto invalid = shape("{\"a\":}");
      check(!invalid.has_value(), "shape malformed fails");
      if (!invalid) {
        check_eq(invalid.error().code, error_code::syntax);
      }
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

}  // namespace
