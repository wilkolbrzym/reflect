#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::number_type;
using reflect::engine::value;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::describe;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

document parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    fail("expected parse success for " + quote(input) + " but got " +
         describe(parsed.error()));
  }
  return std::move(*parsed);
}

template <class T>
void expect_failure(const reflect::engine::result<T>& result,
                    error_code expected_code, std::string_view expected_message,
                    std::string_view what) {
  if (result) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& error = result.error();
  if (error.code != expected_code || error.message != expected_message ||
      !error.path.empty() || error.offset != 0 || error.line != 0 ||
      error.column != 0) {
    fail(std::string{what} + ": wrong error: got code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " message " + quote(error.message) + " path " + quote(error.path) +
         " expected code " +
         std::to_string(static_cast<unsigned int>(expected_code)) +
         " message " + quote(expected_message));
  }
}

// @test dom_api.value.is_scalar_matrix
[[maybe_unused]] static const registrar test_dom_api_scalar_matrix{
    "dom_api.value.is_scalar_matrix", [] {
      const document doc = parse_ok(
          R"({"null":null,"bool":true,"int":1,"double":2.5,"str":"s",)"
          R"("empty":"","arr":[1],"obj":{"a":1},"empty_arr":[],"empty_obj":{}})");
      const value root = doc.root();
      check(!root.is_scalar(), "object is not scalar");
      check(!root["arr"].is_scalar(), "array is not scalar");
      check(!root["obj"].is_scalar(), "object is not scalar");
      check(!root["empty_arr"].is_scalar(), "empty array is not scalar");
      check(!root["empty_obj"].is_scalar(), "empty object is not scalar");
      check(root["null"].is_scalar(), "null is scalar");
      check(root["bool"].is_scalar(), "bool is scalar");
      check(root["int"].is_scalar(), "int is scalar");
      check(root["double"].is_scalar(), "double is scalar");
      check(root["str"].is_scalar(), "string is scalar");
      check(root["empty"].is_scalar(), "empty string is scalar");
      const value invalid;
      check(invalid.is_scalar(), "default handle is null and scalar");
      check(invalid.is_null(), "default handle reports null");
      check(root["arr"][5].is_scalar(),
            "out-of-range lookup reports null and scalar");
    }};

// @test dom_api.value.number_type_matrix
[[maybe_unused]] static const registrar test_dom_api_number_type_matrix{
    "dom_api.value.number_type_matrix", [] {
      const document doc = parse_ok(
          R"({"zero":0,"pos":42,"neg":-7,"frac":3.5,"exp":1e2,)"
          R"("negzero":-0,"negfloat":-0.0,"min":-9223372036854775808,)"
          R"("max":9223372036854775807,"u63":9223372036854775808,)"
          R"("umax":18446744073709551615,"huge":1e300,"nul":null,)"
          R"("bool":true,"str":"1","arr":[1],"obj":{"x":1}})");
      const value root = doc.root();
      const auto expect_type = [&](const value& item, number_type expected,
                                   std::string_view what) {
        const std::optional<number_type> actual = item.number_type();
        if (!actual.has_value() || *actual != expected) {
          fail("wrong number_type for " + std::string{what});
        }
      };
      expect_type(root["zero"], number_type::signed_integer, "zero");
      expect_type(root["pos"], number_type::signed_integer, "42");
      expect_type(root["neg"], number_type::signed_integer, "-7");
      expect_type(root["min"], number_type::signed_integer, "int64 min");
      expect_type(root["max"], number_type::signed_integer, "int64 max");
      expect_type(root["frac"], number_type::floating_point, "fraction");
      expect_type(root["exp"], number_type::floating_point, "exponent");
      expect_type(root["negzero"], number_type::signed_integer,
                  "-0 stored as signed integer");
      expect_type(root["negfloat"], number_type::floating_point, "-0.0");
      expect_type(root["u63"], number_type::floating_point,
                  "above int64 stored as floating");
      expect_type(root["umax"], number_type::floating_point,
                  "uint64 max stored as floating");
      expect_type(root["huge"], number_type::floating_point, "huge");
      check(!root["nul"].number_type().has_value(), "null has none");
      check(!root["bool"].number_type().has_value(), "bool has none");
      check(!root["str"].number_type().has_value(), "string has none");
      check(!root["arr"].number_type().has_value(), "array has none");
      check(!root["obj"].number_type().has_value(), "object has none");
      check(!value{}.number_type().has_value(), "default has none");
      check(root["pos"].get_number_type().has_value(),
            "get_number_type alias");
      check(*root["pos"].get_number_type() == number_type::signed_integer,
            "alias value");
      check(root["pos"].is_number_type(number_type::signed_integer),
            "is_number_type signed");
      check(root["frac"].is_number_type(number_type::floating_point),
            "is_number_type floating");
      check(!root["pos"].is_number_type(number_type::unsigned_integer),
            "DOM never reports unsigned");
      check(!root["u63"].is_number_type(number_type::unsigned_integer),
            "DOM above int64 reports floating, not unsigned");
      check(!root["nul"].is_number_type(number_type::signed_integer),
            "non-number is not a number type");
      const document invalid_doc;
      check(!invalid_doc.root().number_type().has_value(),
            "empty document root has no number type");
    }};

// @test dom_api.value.is_negative_matrix
[[maybe_unused]] static const registrar test_dom_api_is_negative_matrix{
    "dom_api.value.is_negative_matrix", [] {
      const document doc = parse_ok(
          R"({"neg":-7,"pos":7,"zero":0,"negzero":-0,)"
          R"("negfrac":-1.5,"posfrac":1.5,"negfloatzero":-0.0,)"
          R"("posfloatzero":0.0,"negexp":-1e2,"min":-9223372036854775808,)"
          R"("max":9223372036854775807,"large_neg":-9223372036854775809,)"
          R"("null":null,"false":false,"str":"-1","arr":[],"obj":{}})");
      const value root = doc.root();
      check(root["neg"].is_negative(), "-7 negative");
      check(!root["pos"].is_negative(), "7 not negative");
      check(!root["zero"].is_negative(), "0 not negative");
      check(!root["negzero"].is_negative(),
            "integer -0 normalizes to 0 and is not negative");
      check(root["negfrac"].is_negative(), "-1.5 negative");
      check(!root["posfrac"].is_negative(), "1.5 not negative");
      check(root["negfloatzero"].is_negative(),
            "-0.0 keeps sign bit and is negative");
      check(!root["posfloatzero"].is_negative(), "0.0 not negative");
      check(root["negexp"].is_negative(), "-1e2 negative");
      check(root["min"].is_negative(), "int64 min negative");
      check(!root["max"].is_negative(), "int64 max not negative");
      check(root["large_neg"].is_negative(),
            "large negative stored as double stays negative");
      check(!root["null"].is_negative(), "null not negative");
      check(!root["false"].is_negative(), "bool not negative");
      check(!root["str"].is_negative(), "string not negative");
      check(!root["arr"].is_negative(), "array not negative");
      check(!root["obj"].is_negative(), "object not negative");
      check(!value{}.is_negative(), "default handle not negative");
      check(!root.is_negative(), "object root not negative");
    }};

// @test dom_api.reflect.get_array_and_object
[[maybe_unused]] static const registrar test_dom_api_get_array_object{
    "dom_api.reflect.get_array_and_object", [] {
      const document doc = parse_ok(
          R"({"arr":[1,{"x":2}],"obj":{"k":true},"str":"s","n":null})");
      const value root = doc.root();
      auto array = reflect::json::get_array(root["arr"]);
      check(array.has_value(), "get_array succeeds");
      if (array) {
        check(array->is_array(), "result is array handle");
        check_eq(array->size(), std::size_t{2});
        auto item = reflect::json::get_object((*array)[1]);
        check(item.has_value(), "nested get_object");
        if (item) {
          check_eq(item->size(), std::size_t{1});
          check(item->contains("x"), "nested object contains x");
        }
        auto nested = reflect::json::get_array((*array)[1]);
        expect_failure(nested, error_code::type_mismatch, "expected array",
                       "nested get_array on object");
      }
      auto object = reflect::json::get_object(root["obj"]);
      check(object.has_value(), "get_object succeeds");
      if (object) {
        check_eq((*object)["k"].as_bool(), true);
        auto nested = reflect::json::get_object((*object)["k"]);
        expect_failure(nested, error_code::type_mismatch, "expected object",
                       "get_object on bool");
      }
      auto bad_array = reflect::json::get_array(root["obj"]);
      expect_failure(bad_array, error_code::type_mismatch, "expected array",
                     "get_array on object");
      auto bad_object = reflect::json::get_object(root["str"]);
      expect_failure(bad_object, error_code::type_mismatch, "expected object",
                     "get_object on string");
      auto scalar_array = reflect::json::get_array(root["n"]);
      expect_failure(scalar_array, error_code::type_mismatch, "expected array",
                     "get_array on null");
      auto missing = reflect::json::get_array(root["absent"]);
      expect_failure(missing, error_code::type_mismatch, "expected array",
                     "get_array on missing key handle");
      auto invalid = reflect::json::get_object(value{});
      expect_failure(invalid, error_code::type_mismatch, "expected object",
                     "get_object on default handle");
    }};

// @test dom_api.reflect.get_scalar_helpers
[[maybe_unused]] static const registrar test_dom_api_get_scalars{
    "dom_api.reflect.get_scalar_helpers", [] {
      const document doc = parse_ok(
          R"({"b":true,"i":-12,"imax":9223372036854775807,)"
          R"("d":2.5,"whole":7,"s":"hello","empty":"","n":null,)"
          R"("big":9223372036854775808,"arr":[]})");
      const value root = doc.root();
      auto boolean = reflect::json::get_bool(root["b"]);
      check(boolean.has_value() && *boolean, "get_bool true");
      auto integer = reflect::json::get_int64(root["i"]);
      check(integer.has_value(), "get_int64 succeeds");
      if (integer) {
        check_eq(*integer, std::int64_t{-12});
      }
      auto imax = reflect::json::get_int64(root["imax"]);
      check(imax.has_value(), "get_int64 max");
      if (imax) {
        check_eq(*imax, std::numeric_limits<std::int64_t>::max());
      }
      auto big = reflect::json::get_int64(root["big"]);
      expect_failure(big, error_code::type_mismatch, "expected integer",
                     "get_int64 on floating-stored large integer");
      auto floating = reflect::json::get_double(root["d"]);
      check(floating.has_value(), "get_double succeeds");
      if (floating) {
        check_eq(*floating, 2.5);
      }
      auto whole = reflect::json::get_double(root["whole"]);
      check(whole.has_value(), "get_double accepts integer");
      if (whole) {
        check_eq(*whole, 7.0);
      }
      auto string = reflect::json::get_string(root["s"]);
      check(string.has_value(), "get_string succeeds");
      if (string) {
        check_eq(*string, std::string_view{"hello"});
      }
      auto empty_string = reflect::json::get_string(root["empty"]);
      check(empty_string.has_value(), "get_string empty succeeds");
      if (empty_string) {
        check_eq(*empty_string, std::string_view{});
      }
      auto bad_bool = reflect::json::get_bool(root["i"]);
      expect_failure(bad_bool, error_code::type_mismatch, "expected boolean",
                     "get_bool on integer");
      auto bad_int = reflect::json::get_int64(root["d"]);
      expect_failure(bad_int, error_code::type_mismatch, "expected integer",
                     "get_int64 on double");
      auto bad_double = reflect::json::get_double(root["s"]);
      expect_failure(bad_double, error_code::type_mismatch, "expected number",
                     "get_double on string");
      auto bad_string = reflect::json::get_string(root["n"]);
      expect_failure(bad_string, error_code::type_mismatch, "expected string",
                     "get_string on null");
      auto absent_string = reflect::json::get_string(root["absent"]);
      expect_failure(absent_string, error_code::type_mismatch,
                     "expected string", "get_string on missing handle");
      auto default_bool = reflect::json::get_bool(value{});
      expect_failure(default_bool, error_code::type_mismatch,
                     "expected boolean", "get_bool on default");
    }};

// @test dom_api.reflect.count_elements_matrix
[[maybe_unused]] static const registrar test_dom_api_count_elements{
    "dom_api.reflect.count_elements_matrix", [] {
      const document doc = parse_ok(
          R"({"arr":[1,2,3],"empty_arr":[],"obj":{"a":1,"b":2},)"
          R"("empty_obj":{},"str":"hello","empty_str":"","n":null,)"
          R"("b":false,"i":3,"d":1.5})");
      const value root = doc.root();
      check_eq(reflect::json::count_elements(root), std::size_t{10});
      check_eq(reflect::json::count_elements(doc), std::size_t{10});
      check_eq(reflect::json::count_elements(root["arr"]), std::size_t{3});
      check_eq(reflect::json::count_elements(root["empty_arr"]),
               std::size_t{0});
      check_eq(reflect::json::count_elements(root["obj"]), std::size_t{2});
      check_eq(reflect::json::count_elements(root["empty_obj"]),
               std::size_t{0});
      check_eq(reflect::json::count_elements(root["str"]), std::size_t{0});
      check_eq(reflect::json::count_elements(root["empty_str"]),
               std::size_t{0});
      check_eq(reflect::json::count_elements(root["n"]), std::size_t{0});
      check_eq(reflect::json::count_elements(root["b"]), std::size_t{0});
      check_eq(reflect::json::count_elements(root["i"]), std::size_t{0});
      check_eq(reflect::json::count_elements(root["d"]), std::size_t{0});
      check_eq(reflect::json::count_elements(value{}), std::size_t{0});
      const document scalar_doc = parse_ok("\"abc\"");
      check_eq(reflect::json::count_elements(scalar_doc), std::size_t{0});
      const document array_doc = parse_ok("[1,[2,3],{}]");
      check_eq(reflect::json::count_elements(array_doc), std::size_t{3});
      check_eq(reflect::json::count_elements(array_doc.root()[1]),
               std::size_t{2});
    }};

// @test dom_api.reflect.helpers_compose_with_paths
[[maybe_unused]] static const registrar test_dom_api_helpers_with_paths{
    "dom_api.reflect.helpers_compose_with_paths", [] {
      const document doc = parse_ok(
          R"({"a/b":{"x~y":[true,{"n":5}]},"":{"":9}})");
      auto resolved = reflect::json::find_path(doc, "/a~1b/x~0y");
      check(resolved.has_value(), "find escaped path");
      if (resolved) {
        auto array = reflect::json::get_array(*resolved);
        check(array.has_value(), "get_array on resolved value");
        if (array) {
          check_eq(reflect::json::count_elements(*array), std::size_t{2});
          auto boolean = reflect::json::get_bool((*array)[0]);
          check(boolean.has_value() && *boolean, "typed bool via view");
          auto object = reflect::json::get_object((*array)[1]);
          check(object.has_value(), "typed object via view");
          if (object) {
            auto number = reflect::json::get_int64((*object)["n"]);
            check(number.has_value(), "typed int via view");
            if (number) {
              check_eq(*number, std::int64_t{5});
            }
          }
        }
      }
      auto empty_key = reflect::json::get_string(doc.root()[""]);
      check(!empty_key.has_value(), "empty key is object not string");
      if (!empty_key) {
        check_eq(empty_key.error().code, error_code::type_mismatch);
        check_eq(empty_key.error().message, std::string{"expected string"});
        check_eq(empty_key.error().path, std::string{});
      }
      auto empty_key_path = reflect::json::find_path(doc, "/");
      check(empty_key_path.has_value(), "empty member path");
      if (empty_key_path) {
        auto number = reflect::json::get_int64((*empty_key_path)[""]);
        check(number.has_value(), "nested empty key int");
        if (number) {
          check_eq(*number, std::int64_t{9});
        }
      }
      auto missing = reflect::json::get_array(doc["missing"]);
      expect_failure(missing, error_code::type_mismatch, "expected array",
                     "missing keyed array");
    }};

// @test dom_api.reflect.document_overloads_and_liveness
[[maybe_unused]] static const registrar test_dom_api_document_overloads{
    "dom_api.reflect.document_overloads_and_liveness", [] {
      const document object_doc = parse_ok(
          R"({"arr":[1,2],"obj":{"k":true},"str":"a\nb\u0041"})");
      auto object = reflect::json::get_object(object_doc);
      check(object.has_value(), "get_object on document root");
      if (object) {
        check_eq((*object)["obj"]["k"].as_bool(), true);
      }
      auto array = reflect::json::get_array(object_doc.root()["arr"]);
      check(array.has_value() && array->size() == std::size_t{2},
            "get_array on value still works");
      auto object_as_array = reflect::json::get_array(object_doc);
      expect_failure(object_as_array, error_code::type_mismatch,
                     "expected array", "get_array on object document");
      auto object_as_bool = reflect::json::get_bool(object_doc);
      expect_failure(object_as_bool, error_code::type_mismatch,
                     "expected boolean", "get_bool on object document");
      auto object_as_int = reflect::json::get_int64(object_doc);
      expect_failure(object_as_int, error_code::type_mismatch,
                     "expected integer", "get_int64 on object document");
      auto object_as_double = reflect::json::get_double(object_doc);
      expect_failure(object_as_double, error_code::type_mismatch,
                     "expected number", "get_double on object document");
      auto object_as_string = reflect::json::get_string(object_doc);
      expect_failure(object_as_string, error_code::type_mismatch,
                     "expected string", "get_string on object document");
      const document array_doc = parse_ok("[1,2]");
      auto array_document = reflect::json::get_array(array_doc);
      check(array_document.has_value() &&
                array_document->size() == std::size_t{2},
            "get_array on array document");
      auto array_as_object = reflect::json::get_object(array_doc);
      expect_failure(array_as_object, error_code::type_mismatch,
                     "expected object", "get_object on array document");
      const document bool_doc = parse_ok("true");
      auto boolean = reflect::json::get_bool(bool_doc);
      check(boolean.has_value() && *boolean, "get_bool on document");
      const document int_doc = parse_ok("-42");
      auto integer = reflect::json::get_int64(int_doc);
      check(integer.has_value() && *integer == std::int64_t{-42},
            "get_int64 on document");
      const document number_doc = parse_ok("7");
      auto number = reflect::json::get_double(number_doc);
      check(number.has_value() && *number == 7.0,
            "get_double on integer document");
      const document string_doc = parse_ok("\"hello\"");
      auto text = reflect::json::get_string(string_doc);
      check(text.has_value() && *text == std::string_view{"hello"},
            "get_string on document");
      const document wrong_doc = parse_ok("1");
      auto wrong_text = reflect::json::get_string(wrong_doc);
      expect_failure(wrong_text, error_code::type_mismatch, "expected string",
                     "get_string on integer document");
      document escaped_doc;
      {
        const std::string input = R"({"esc":"a\nb\u0041"})";
        escaped_doc = parse_ok(input);
      }
      auto escaped = reflect::json::get_string(escaped_doc.root()["esc"]);
      check(escaped.has_value(), "escaped string view succeeds");
      if (escaped) {
        check_eq(*escaped, std::string_view{"a\nbA"});
      }
      auto escaped_repeat = reflect::json::get_string(
          escaped_doc.root()["esc"]);
      check(escaped_repeat.has_value(), "escaped string lookup repeatable");
      document string_root;
      {
        const std::string input = R"("a\nb\u0041")";
        string_root = parse_ok(input);
      }
      auto root_string = reflect::json::get_string(string_root);
      check(root_string.has_value(), "document overload returns root string");
      if (root_string) {
        check_eq(*root_string, std::string_view{"a\nbA"});
      }
    }};

// @test dom_api.reflect.get_double_non_finite
[[maybe_unused]] static const registrar test_dom_api_get_double_non_finite{
    "dom_api.reflect.get_double_non_finite", [] {
      const double infinity = std::numeric_limits<double>::infinity();
      reflect::engine::builder inf_builder;
      const document inf_doc =
          inf_builder.finish(inf_builder.make_double(infinity));
      auto inf_value = reflect::json::get_double(inf_doc.root());
      expect_failure(inf_value, error_code::number_out_of_range,
                     "number out of range", "get_double infinity value");
      auto inf_document = reflect::json::get_double(inf_doc);
      expect_failure(inf_document, error_code::number_out_of_range,
                     "number out of range", "get_double infinity document");
      const double nan = std::numeric_limits<double>::quiet_NaN();
      reflect::engine::builder nan_builder;
      const document nan_doc =
          nan_builder.finish(nan_builder.make_double(nan));
      auto nan_result = reflect::json::get_double(nan_doc.root());
      expect_failure(nan_result, error_code::number_out_of_range,
                     "number out of range", "get_double NaN");
      const double max = std::numeric_limits<double>::max();
      reflect::engine::builder max_builder;
      const document max_doc =
          max_builder.finish(max_builder.make_double(max));
      auto max_result = reflect::json::get_double(max_doc);
      check(max_result.has_value() && *max_result == max,
            "get_double finite max succeeds");
    }};

// @test ondemand.pointer_queries_parity
[[maybe_unused]] static const registrar test_ondemand_pointer_queries_parity{
    "ondemand.pointer_queries_parity", [] {
      namespace od = reflect::json::ondemand;
      const std::string input =
          R"json({"foo":["bar","baz"],"":0,"a/b":1,"c%d":2,"e^f":3,)json"
          R"json("g|h":4,"i\\j":5,"k\"l":6," ":7,"m~n":8,)json"
          R"json("arr":[10,20],"obj":{"0":"zero","01":"leading","-":"dash"},)json"
          R"json("\u00e9":"caf\u00e9","a\u0000b":42,"\uD83D\uDE00":4,)json"
          R"json("s":"text","n":null,"obj2":{}})json";
      const document dom = parse_ok(input);
      auto parsed = od::parse(input);
      if (!parsed) {
        fail("expected on-demand parse success for pointer parity input");
      }
      const od::document& doc = *parsed;

      auto expect_int = [&](std::string_view pointer, std::int64_t expected,
                            std::string_view what) {
        auto resolved = od::resolve(doc, pointer);
        if (!resolved) {
          fail(std::string{what} + ": resolve failed for " +
               quote(pointer) + ": " + describe(resolved.error()));
        }
        if (!resolved->is_int64() || resolved->as_int64() != expected) {
          fail(std::string{what} + ": wrong integer for " + quote(pointer));
        }
        auto found = od::find(doc, pointer);
        check(found.has_value() && found->is_int64() &&
                  found->as_int64() == expected,
              std::string{what} + ": find matches resolve");
        check(od::contains(doc, pointer),
              std::string{what} + ": contains returns true");
        auto value_resolved = od::resolve(doc.root(), pointer);
        check(value_resolved.has_value() &&
                  value_resolved->is_int64() &&
                  value_resolved->as_int64() == expected,
              std::string{what} + ": value resolve overload");
        check(od::find(doc.root(), pointer).has_value(),
              std::string{what} + ": value find overload");
        check(od::contains(doc.root(), pointer),
              std::string{what} + ": value contains overload");
      };
      auto expect_string = [&](std::string_view pointer,
                               std::string_view expected,
                               std::string_view what) {
        auto resolved = od::resolve(doc, pointer);
        if (!resolved) {
          fail(std::string{what} + ": resolve failed for " +
               quote(pointer) + ": " + describe(resolved.error()));
        }
        if (!resolved->is_string() || resolved->as_string() != expected) {
          fail(std::string{what} + ": wrong string for " + quote(pointer));
        }
        check(od::contains(doc.root(), pointer),
              std::string{what} + ": contains string");
      };

      // Root and empty pointer.
      auto root = od::resolve(doc, "");
      check(root.has_value() && root->is_object() && root->size() == 18,
            "empty pointer resolves on-demand root");
      check(od::find(doc, "").has_value(), "find empty pointer");
      check(od::contains(doc, ""), "contains empty pointer");
      check(od::resolve(doc.root(), "").has_value(),
            "root value empty pointer");
      const od::document empty_doc;
      check(!od::find(empty_doc, "").has_value(),
            "invalid document find returns nullopt");
      check(!od::contains(empty_doc, ""),
            "invalid document contains false");

      // RFC 6901 examples.
      expect_string("/foo/0", "bar", "RFC /foo/0");
      expect_string("/foo/1", "baz", "RFC /foo/1");
      expect_int("/", 0, "RFC empty key");
      expect_int("/a~1b", 1, "RFC escaped slash");
      expect_int("/m~0n", 8, "RFC escaped tilde");
      expect_string("/obj/0", "zero", "object numeric key zero string");
      expect_string("/obj/01", "leading", "object leading-zero key");
      expect_string("/obj/-", "dash", "object dash key");
      expect_int("/arr/0", 10, "array first");
      expect_int("/arr/1", 20, "array last");
      expect_string("/s", "text", "string scalar");
      auto null_value = od::resolve(doc, "/n");
      check(null_value.has_value() && null_value->valid() &&
                null_value->is_null(),
            "null target resolves to valid null handle");
      check(od::find(doc, "/n").has_value(),
            "find null target is engaged");
      check(od::contains(doc, "/n"), "contains null target");
      check(od::resolve(doc, "/obj2").has_value() &&
                od::resolve(doc, "/obj2")->is_object() &&
                od::resolve(doc, "/obj2")->size() == 0,
            "empty object target");

      // UTF-8 keys, embedded NUL, and escaped tokens.
      const std::string e_acute{"\xC3\xA9"};
      expect_string("/" + e_acute, "caf\xC3\xA9", "UTF-8 object key");
      const std::string emoji{"\xF0\x9F\x98\x80"};
      expect_int("/" + emoji, 4, "UTF-8 surrogate key");
      const std::string nul_pointer{"/a\0b", 4};
      expect_int(nul_pointer, 42, "embedded NUL key");

      // Exact error parity with reflect.json.pointer and zero location.
      auto expect_parity_error = [&](std::string_view pointer,
                                     error_code expected_code,
                                     std::string_view expected_message) {
        const auto od_result = od::resolve(doc, pointer);
        check(!od_result.has_value(),
              "ondemand resolve should fail " + quote(pointer));
        if (!od_result) {
          const auto& got = od_result.error();
          if (got.code != expected_code ||
              std::string_view{got.message} != expected_message ||
              std::string_view{got.path} != pointer || got.offset != 0 ||
              got.line != 0 || got.column != 0) {
            fail("ondemand error mismatch for " + quote(pointer) +
                 ": code " +
                 std::to_string(static_cast<unsigned int>(got.code)) +
                 " message " + quote(got.message) + " path " +
                 quote(got.path) + " offset " +
                 std::to_string(got.offset) + " line " +
                 std::to_string(got.line) + " column " +
                 std::to_string(got.column));
          }
        }
        const auto dom_result = reflect::json::pointer::resolve(dom, pointer);
        check(!dom_result.has_value(),
              "pointer resolve should fail " + quote(pointer));
        if (!dom_result) {
          const auto& expected = dom_result.error();
          const auto& got = od_result.error();
          check_eq(static_cast<unsigned int>(got.code),
                   static_cast<unsigned int>(expected.code));
          check_eq(std::string_view{got.message},
                   std::string_view{expected.message});
          check_eq(std::string_view{got.path},
                   std::string_view{expected.path});
          check_eq(got.offset, expected.offset);
          check_eq(got.line, expected.line);
          check_eq(got.column, expected.column);
        }
        check(!od::find(doc, pointer).has_value(),
              "ondemand find failure returns nullopt");
        check(!od::contains(doc, pointer),
              "ondemand contains failure returns false");
        check(!od::find(doc.root(), pointer).has_value(),
              "ondemand root find failure returns nullopt");
        check(!od::contains(doc.root(), pointer),
              "ondemand root contains failure returns false");
      };

      expect_parity_error("/missing", error_code::missing_key,
                          "missing key 'missing'");
      expect_parity_error("/obj/missing", error_code::missing_key,
                          "missing key 'missing'");
      expect_parity_error("/obj/", error_code::missing_key,
                          "missing key ''");
      expect_parity_error("/a~1b/deeper", error_code::type_mismatch,
                          "pointer step into scalar value");
      expect_parity_error("/arr/2", error_code::out_of_range,
                          "array index out of range");
      expect_parity_error("/arr/01", error_code::invalid_pointer,
                          "invalid array index in pointer");
      expect_parity_error("/arr/-", error_code::invalid_pointer,
                          "invalid array index in pointer");
      expect_parity_error("/arr/+1", error_code::invalid_pointer,
                          "invalid array index in pointer");
      expect_parity_error("/arr/", error_code::invalid_pointer,
                          "invalid array index in pointer");
      expect_parity_error("/arr/999999999999999999999999999999",
                          error_code::invalid_pointer,
                          "invalid array index in pointer");
      expect_parity_error("/foo/0/x", error_code::type_mismatch,
                          "pointer step into scalar value");
      expect_parity_error("/s/deeper", error_code::type_mismatch,
                          "pointer step into scalar value");
      expect_parity_error("/n/deeper", error_code::type_mismatch,
                          "pointer step into scalar value");
      expect_parity_error("a/0", error_code::invalid_pointer,
                          "pointer must start with '/'");
      expect_parity_error("/missing/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      expect_parity_error("/foo/99/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      expect_parity_error("/s/deeper/a~2", error_code::invalid_pointer,
                          "invalid pointer escape");
      expect_parity_error("/a~1b/~", error_code::invalid_pointer,
                          "invalid pointer escape");
      expect_parity_error("/~2", error_code::invalid_pointer,
                          "invalid pointer escape");

      const std::string missing_nul{"/a\0c", 4};
      std::string missing_nul_message = "missing key '";
      missing_nul_message.append("a\0c", 3);
      missing_nul_message += "'";
      expect_parity_error(missing_nul, error_code::missing_key,
                          missing_nul_message);

      // Invalid root parity (missing_key, "invalid root value", raw path).
      const od::document invalid_doc;
      for (const std::string& pointer :
           {std::string{}, std::string{"/a"}, std::string{"/~2"},
            std::string{"bad"}}) {
        auto od_result = od::resolve(invalid_doc, pointer);
        check(!od_result.has_value(), "invalid root ondemand fails");
        if (!od_result) {
          const auto& got = od_result.error();
          check_eq(static_cast<unsigned int>(got.code),
                   static_cast<unsigned int>(error_code::missing_key));
          check_eq(std::string_view{got.message},
                   std::string_view{"invalid root value"});
          check_eq(std::string_view{got.path}, pointer);
          check_eq(got.offset, std::size_t{0});
          check_eq(got.line, std::uint32_t{0});
          check_eq(got.column, std::uint32_t{0});
        }
        const document empty_dom;
        const auto dom_result =
            reflect::json::pointer::resolve(empty_dom, pointer);
        check(!dom_result.has_value(), "invalid root DOM fails");
        if (!dom_result && !od_result) {
          check_eq(std::string_view{od_result.error().message},
                   std::string_view{dom_result.error().message});
          check_eq(std::string_view{od_result.error().path},
                   std::string_view{dom_result.error().path});
        }
        check(!od::find(invalid_doc, pointer).has_value(),
              "invalid root find fails");
        check(!od::contains(invalid_doc, pointer),
              "invalid root contains fails");
      }

      // Scalar roots.
      const std::string null_text = "null";
      auto null_doc = od::parse(null_text);
      check(null_doc.has_value(), "parse null root");
      if (null_doc) {
        check(od::resolve(*null_doc, "").has_value() &&
                  od::resolve(*null_doc, "")->is_null(),
              "null root empty pointer");
        const auto null_error = od::resolve(*null_doc, "/0");
        check(!null_error.has_value(), "null root pointer fails");
        if (!null_error) {
          check_eq(null_error.error().code, error_code::type_mismatch);
          check_eq(null_error.error().message,
                   std::string{"pointer step into scalar value"});
          check_eq(null_error.error().path, std::string{"/0"});
        }
      }
      const std::string true_text = "true";
      auto true_doc = od::parse(true_text);
      check(true_doc.has_value(), "parse bool root");
      if (true_doc) {
        check(od::resolve(*true_doc, "").has_value() &&
                  od::resolve(*true_doc, "")->is_bool(),
              "bool root empty pointer");
        const auto bool_error = od::resolve(*true_doc, "/0");
        check(!bool_error.has_value(), "bool root pointer fails");
        if (!bool_error) {
          check_eq(bool_error.error().code, error_code::type_mismatch);
          check_eq(bool_error.error().message,
                   std::string{"pointer step into scalar value"});
          check_eq(bool_error.error().path, std::string{"/0"});
        }
      }

      // Duplicate-key policies.
      const std::string duplicate_input = R"({"a":1,"b":2,"a":3})";
      auto duplicate_last = od::parse(duplicate_input);
      check(duplicate_last.has_value(), "duplicate last_wins parse");
      if (duplicate_last) {
        auto got = od::resolve(*duplicate_last, "/a");
        check(got.has_value() && got->is_int64() &&
                  got->as_int64() == 3,
              "last_wins resolves last duplicate");
      }
      reflect::engine::format::parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto duplicate_first = od::parse(duplicate_input, first_wins);
      check(duplicate_first.has_value(), "duplicate first_wins parse");
      if (duplicate_first) {
        auto got = od::resolve(*duplicate_first, "/a");
        check(got.has_value() && got->is_int64() &&
                  got->as_int64() == 1,
              "first_wins resolves first duplicate");
      }

      // Owning document overloads.
      auto owning = od::parse_owning(std::string{input});
      check(owning.has_value(), "owning parse for pointer queries");
      if (owning) {
        auto got = od::resolve(*owning, "/foo/1");
        check(got.has_value() && got->is_string() &&
                  got->as_string() == "baz",
              "owning resolve");
        check(od::find(*owning, "/foo/1").has_value(), "owning find");
        check(od::contains(*owning, "/foo/1"), "owning contains");
        check(!od::contains(*owning, "/missing"), "owning contains miss");
      }
    }};

// @test dom_api.value.checked_integer_getters_parsed
[[maybe_unused]] static const registrar test_dom_api_checked_getters_parsed{
    "dom_api.value.checked_integer_getters_parsed", [] {
      const document doc = parse_ok(
          R"({"pos":42,"neg":-7,"u63":9223372036854775808,)"
          R"("umax":18446744073709551615,"big":99999999999999999999,)"
          R"("frac":3.5,"whole":1.0,"exp":1e2,"negzero":-0,)"
          R"("negfloat":-0.0,"arr":[1,2],"obj":{"k":3},"s":"hi",)"
          R"("b":true})");
      const value root = doc.root();
      check_eq(*root["pos"].get_int64(), std::int64_t{42});
      check_eq(*root["pos"].get_int32(), std::int32_t{42});
      check_eq(*root["pos"].get_int16(), std::int16_t{42});
      check_eq(*root["pos"].get_int8(), std::int8_t{42});
      check_eq(*root["pos"].get_uint64(), std::uint64_t{42});
      check_eq(*root["pos"].get_uint32(), std::uint32_t{42});
      check_eq(*root["pos"].get_uint16(), std::uint16_t{42});
      check_eq(*root["pos"].get_uint8(), std::uint8_t{42});
      check_eq(*root["u63"].get_uint64(),
               std::uint64_t{9223372036854775808ULL});
      check_eq(*root["umax"].get_uint64(),
               std::uint64_t{18446744073709551615ULL});
      check_eq(*root["negzero"].get_uint64(), std::uint64_t{0});
      check_eq(*root["negzero"].get_int64(), std::int64_t{0});
      expect_failure(root["u63"].get_int32(),
                     error_code::type_mismatch, "expected integer",
                     "large unsigned get_int32");
      expect_failure(root["umax"].get_int64(),
                     error_code::type_mismatch, "expected integer",
                     "uint64 max get_int64");
      expect_failure(root["umax"].get_uint32(),
                     error_code::out_of_range, "integer out of range",
                     "uint64 max get_uint32");
      expect_failure(root["big"].get_uint64(),
                     error_code::out_of_range, "integer out of range",
                     "uint64 overflow");
      expect_failure(root["neg"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "negative get_uint64");
      expect_failure(root["neg"].get_uint8(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "negative get_uint8");
      expect_failure(root["frac"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "fraction get_uint64");
      expect_failure(root["whole"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "whole float get_uint64");
      expect_failure(root["exp"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "exponent get_uint64");
      expect_failure(root["negfloat"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer",
                     "negative float get_uint64");
      expect_failure(root["s"].get_uint64(),
                     error_code::type_mismatch,
                     "expected unsigned integer", "string get_uint64");

      const auto array = root["arr"].get_array();
      check(array.has_value(), "member get_array");
      if (array) {
        check_eq(array->size(), std::size_t{2});
      }
      const auto object = root["obj"].get_object();
      check(object.has_value(), "member get_object");
      if (object) {
        check_eq((*object)["k"].as_int64(), std::int64_t{3});
      }
      expect_failure(root["obj"].get_array(), error_code::type_mismatch,
                     "expected array", "member get_array on object");
      expect_failure(root["arr"].get_object(), error_code::type_mismatch,
                     "expected object", "member get_object on array");

      const auto document_array = doc.get_array();
      expect_failure(document_array, error_code::type_mismatch,
                     "expected array", "document get_array on object");
      const auto document_object = doc.get_object();
      check(document_object.has_value(), "document get_object");
      if (document_object) {
        check_eq(document_object->size(), std::size_t{14});
      }
      check(doc.is_object(), "document is_object");
      check(!doc.is_scalar(), "object document is not scalar");
      check(doc.is_number_type(
                reflect::engine::number_type::signed_integer) == false,
            "object document has no number type");
      check(!doc.number_type().has_value(),
            "object document number_type empty");
      check_eq(doc.as_bool(), false);
      check_eq(doc.as_int64(), std::int64_t{0});
      check_eq(doc.as_double(), 0.0);
      check_eq(doc.as_string(), std::string_view{});

      const document array_doc = parse_ok("[1,2]");
      check(array_doc.is_array(), "array document is_array");
      const auto array_root = array_doc.get_array();
      check(array_root.has_value(), "array document get_array");
      if (array_root) {
        check_eq(array_root->size(), std::size_t{2});
      }
      const auto array_as_object = array_doc.get_object();
      expect_failure(array_as_object, error_code::type_mismatch,
                     "expected object", "array document get_object");

      const document string_doc = parse_ok("\"hi\"");
      check(string_doc.is_string(), "string document is_string");
      check_eq(string_doc.as_string(), std::string_view{"hi"});
      check_eq(string_doc.as_bool(), false);
      check(string_doc.is_scalar(), "string document is scalar");
      const document number_doc = parse_ok("18446744073709551615");
      check(number_doc.is_double(), "large number root is floating storage");
      check_eq(*number_doc.get_uint64(),
               std::uint64_t{18446744073709551615ULL});
      check_eq(number_doc.as_double(),
               static_cast<double>(18446744073709551615ULL));
      check(document{}.is_null(), "default document is_null");
      check_eq(document{}.as_string(), std::string_view{});
      expect_failure(document{}.get_uint64(), error_code::type_mismatch,
                     "expected unsigned integer", "default document uint64");
    }};

}  // namespace
