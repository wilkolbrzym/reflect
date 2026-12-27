#include <cstddef>
#include <cstdint>
#include <functional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::value;
using reflect::json::patch::apply_patch;
using reflect::json::patch::diff;
using reflect::json::patch::diff_json;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::describe;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {


template <class Actual, class Expected>
void expect_equal(const Actual& actual, const Expected& expected) {
  if (!(actual == expected)) {
    fail("expected equality, actual " + describe(actual) + ", expected " +
         describe(expected));
  }
}

template <class Actual, class Expected>
void expect_equal(const Actual& actual, const Expected& expected,
                  std::string_view what) {
  if (!(actual == expected)) {
    fail(std::string{what} + ": expected equality, actual " +
         describe(actual) + ", expected " + describe(expected));
  }
}

document parse_ok(std::string_view input,
                  std::source_location location =
                      std::source_location::current()) {
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    fail("expected parse success for " + quote(input) + " but got " +
             describe(parsed.error()),
         location);
  }
  return std::move(*parsed);
}

std::string render(const document& doc) {
  return reflect::json::stringify(doc);
}

document apply_ok(std::string_view target, std::string_view patch_text) {
  auto result = apply_patch(target, patch_text);
  if (!result) {
    fail("expected apply_patch success for target " + quote(target) +
         " and patch " + quote(patch_text) + " but got " +
         describe(result.error()));
  }
  return std::move(*result);
}

void expect_apply_failure(std::string_view target, std::string_view patch_text,
                          error_code expected_code,
                          std::string_view expected_path,
                          std::string_view expected_message,
                          std::string_view what) {
  auto result = apply_patch(target, patch_text);
  if (result) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(render(*result)));
  }
  const auto& error = result.error();
  if (error.code != expected_code ||
      std::string_view{error.path} != expected_path ||
      std::string_view{error.message} != expected_message ||
      error.offset != 0 || error.line != 0 || error.column != 0) {
    fail(std::string{what} + ": wrong error: got code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " message " + quote(error.message) + " path " + quote(error.path) +
         " offset " + std::to_string(error.offset) + " line " +
         std::to_string(error.line) + " column " +
         std::to_string(error.column) + ", expected code " +
         std::to_string(static_cast<unsigned int>(expected_code)) +
         " message " + quote(expected_message) + " path " +
         quote(expected_path) + " with zero location");
  }
}

void expect_apply_result_failure(const reflect::engine::result<document>& result,
                                 error_code expected_code,
                                 std::string_view expected_path,
                                 std::string_view expected_message,
                                 std::string_view what) {
  if (result) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
  const auto& error = result.error();
  if (error.code != expected_code ||
      std::string_view{error.path} != expected_path ||
      std::string_view{error.message} != expected_message ||
      error.offset != 0 || error.line != 0 || error.column != 0) {
    fail(std::string{what} + ": wrong error: got code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " message " + quote(error.message) + " path " + quote(error.path) +
         ", expected code " +
         std::to_string(static_cast<unsigned int>(expected_code)) +
         " message " + quote(expected_message) + " path " +
         quote(expected_path) + " with zero location");
  }
}

std::uint32_t make_deep_array_value(reflect::engine::builder& builder,
                                    std::size_t depth,
                                    std::int64_t leaf) {
  std::uint32_t root = builder.make_int64(leaf);
  for (std::size_t level = 0; level < depth; ++level) {
    root = builder.make_array({root});
  }
  return root;
}

std::uint32_t make_deep_object_value(reflect::engine::builder& builder,
                                     std::size_t depth,
                                     std::int64_t leaf) {
  std::uint32_t root = builder.make_int64(leaf);
  for (std::size_t level = 0; level < depth; ++level) {
    root = builder.make_object({{"k", root}});
  }
  return root;
}

std::uint32_t make_value_operation(reflect::engine::builder& builder,
                                   std::string_view op, std::string_view path,
                                   std::uint32_t value_id) {
  return builder.make_object({
      {"op", builder.make_string(op)},
      {"path", builder.make_string(path)},
      {"value", value_id}});
}

std::uint32_t make_from_operation(reflect::engine::builder& builder,
                                  std::string_view op, std::string_view from,
                                  std::string_view path) {
  return builder.make_object({
      {"op", builder.make_string(op)},
      {"path", builder.make_string(path)},
      {"from", builder.make_string(from)}});
}

std::uint32_t make_remove_operation(reflect::engine::builder& builder,
                                    std::string_view path) {
  return builder.make_object({
      {"op", builder.make_string("remove")},
      {"path", builder.make_string(path)}});
}

void expect_deep_array_at(value current, std::size_t depth,
                          std::int64_t expected, std::string_view what) {
  for (std::size_t level = 0; level < depth; ++level) {
    if (!current.is_array() || current.size() != 1) {
      fail(std::string{what} + ": expected single-element array at level " +
           std::to_string(level));
    }
    current = current[std::size_t{0}];
  }
  if (!current.is_int64() || current.as_int64() != expected) {
    fail(std::string{what} + ": expected integer leaf " +
         std::to_string(expected));
  }
}

void expect_deep_object_at(value current, std::size_t depth,
                           std::string_view key, std::int64_t expected,
                           std::string_view what) {
  for (std::size_t level = 0; level < depth; ++level) {
    if (!current.is_object() || current.size() != 1 ||
        current.key_at(0) != key) {
      fail(std::string{what} + ": expected single-member object at level " +
           std::to_string(level));
    }
    current = current[key];
  }
  if (!current.is_int64() || current.as_int64() != expected) {
    fail(std::string{what} + ": expected integer leaf " +
         std::to_string(expected));
  }
}

void expect_apply_render(std::string_view target, std::string_view patch_text,
                         std::string_view expected,
                         std::string_view what) {
  const document result = apply_ok(target, patch_text);
  if (render(result) != expected) {
    fail(std::string{what} + ": got " + quote(render(result)) +
         " expected " + quote(expected));
  }
}

document diff_ok(std::string_view left, std::string_view right) {
  auto result = diff_json(left, right);
  if (!result) {
    fail("expected diff success for " + quote(left) + " and " + quote(right) +
         " but got " + describe(result.error()));
  }
  return std::move(*result);
}

void expect_semantic_equal(const document& actual, const document& expected,
                           std::string_view what) {
  const std::string patch_text =
      std::string{"[{\"op\":\"test\",\"path\":\"\",\"value\":"} +
      render(expected) + "}]";
  const document patch_document = parse_ok(patch_text);
  auto applied = apply_patch(actual, patch_document);
  if (!applied) {
    fail(std::string{what} + ": semantic equality failed: actual " +
         quote(render(actual)) + ", expected " + quote(render(expected)) +
         ", error " + describe(applied.error()));
  }
}

void expect_diff_structure(const document& patch_document,
                           std::string_view what) {
  const value root = patch_document.root();
  if (!root.is_array()) {
    fail(std::string{what} + ": diff result is not an array");
  }
  for (std::size_t index = 0; index < root.size(); ++index) {
    const value operation = root[index];
    if (!operation.is_object()) {
      fail(std::string{what} + ": operation is not an object");
    }
    const auto name = operation.find("op");
    if (!name.has_value() || !name->is_string()) {
      fail(std::string{what} + ": operation missing op");
    }
    check(operation.key_at(0) == "op", "operation member order op first");
    check(operation.key_at(1) == "path",
          "operation member order path second");
    if (name->as_string() == "remove") {
      expect_equal(operation.size(), std::size_t{2});
      expect_equal(operation.key_at(1), "path");
    } else {
      check(name->as_string() == "add" || name->as_string() == "replace",
            "diff emits only add/remove/replace");
      expect_equal(operation.size(), std::size_t{3});
      expect_equal(operation.key_at(2), "value");
      const auto member = operation.find("value");
      check(member.has_value(), "operation has value member");
    }
  }
}

// @test patch.apply.escaped_move_copy_and_pointer_edges
[[maybe_unused]] static const registrar test_patch_apply_escaped_move_copy{
    "patch.apply.escaped_move_copy_and_pointer_edges", [] {
      expect_apply_render(
          "{\"a/b\":1,\"c~d\":2}",
          R"([{"op":"move","from":"/a~1b","path":"/c~0d"}])",
          "{\"c~d\":1}", "move escaped keys");
      expect_apply_render(
          "{\"a/b\":{\"x\":1}}",
          R"([{"op":"copy","from":"/a~1b","path":"/a~1b/c~0d"}])",
          "{\"a/b\":{\"x\":1,\"c~d\":{\"x\":1}}}",
          "copy escaped source into escaped child");
      expect_apply_render(
          "{\"a\":1}", R"([{"op":"move","from":"/a","path":"/a~1b"}])",
          "{\"a/b\":1}", "escaped destination is not a child path");
      expect_apply_render(
          "{\"arr\":[0,1]}",
          R"([{"op":"move","from":"/arr/1","path":"/arr/1"}])",
          "{\"arr\":[0,1]}", "move same array index is no-op");
      expect_apply_failure(
          "{\"a\":{\"b\":1}}",
          R"([{"op":"move","from":"/a/b","path":"/a/b/c"}])",
          error_code::conflict, "/a/b/c", "move destination is inside source",
          "escaped same prefix conflict");
      expect_apply_failure(
          "{}", R"([{"op":"move","from":"/missing","path":"/missing"}])",
          error_code::missing_key, "/missing", "missing key 'missing'",
          "same path no-op still validates source");
      expect_apply_failure("[0,1]", R"([{"op":"remove","path":"/-1"}])",
                           error_code::invalid_pointer, "/-1",
                           "invalid array index in pointer",
                           "negative array index rejected");
      expect_apply_failure(
          "[0,1]", R"([{"op":"add","path":"/999999999999999999999999999999","value":1}])",
          error_code::invalid_pointer,
          "/999999999999999999999999999999",
          "invalid array index in pointer", "overflow array index rejected");
    }};

// @test patch.apply.add_object_members
[[maybe_unused]] static const registrar test_patch_apply_add_object_members{
    "patch.apply.add_object_members", [] {
      expect_apply_render("{\"a\":1}", R"([{"op":"add","path":"/b","value":2}])",
                          "{\"a\":1,\"b\":2}", "add new object member");
      expect_apply_render(
          "{\"a\":1,\"b\":2}",
          R"([{"op":"add","path":"/a","value":9}])", "{\"a\":9,\"b\":2}",
          "add existing object member replaces in place");
      expect_apply_render("{}", R"([{"op":"add","path":"/","value":3}])",
                          "{\"\":3}", "add empty key");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"add","path":"/-","value":2}])",
                          "{\"a\":1,\"-\":2}",
                          "dash is literal object key for object parent");
      expect_apply_render(
          "{\"a\":{\"b\":1}}",
          R"([{"op":"add","path":"/a/c","value":{"d":[1,2]}}])",
          "{\"a\":{\"b\":1,\"c\":{\"d\":[1,2]}}}", "add nested member");
      expect_apply_render(
          "{\"a/b\":{\"keep\":0},\"a~b\":2,\"\":3}",
          R"([{"op":"add","path":"/a~1b/x~0y","value":4}])",
          "{\"a/b\":{\"keep\":0,\"x~y\":4},\"a~b\":2,\"\":3}",
          "add through escaped object keys");
      expect_apply_render(
          "{}", R"([{"op":"add","path":"/a~01","value":1}])",
          "{\"a~1\":1}", "pointer decode order tilde zero then one");
    }};

// @test patch.apply.add_array_elements
[[maybe_unused]] static const registrar test_patch_apply_add_array_elements{
    "patch.apply.add_array_elements", [] {
      expect_apply_render("[1,2]", R"([{"op":"add","path":"/0","value":0}])",
                          "[0,1,2]", "insert at array index zero");
      expect_apply_render("[1,2]", R"([{"op":"add","path":"/1","value":9}])",
                          "[1,9,2]", "insert at middle index");
      expect_apply_render("[1,2]", R"([{"op":"add","path":"/2","value":3}])",
                          "[1,2,3]", "insert at index equal to size");
      expect_apply_render("[1,2]", R"([{"op":"add","path":"/-","value":3}])",
                          "[1,2,3]", "append with dash");
      expect_apply_render("[]", R"([{"op":"add","path":"/-","value":1}])",
                          "[1]", "append to empty array");
      expect_apply_render(
          "{\"a\":[1]}",
          R"([{"op":"add","path":"/a/1","value":2},{"op":"add","path":"/a/-","value":3}])",
          "{\"a\":[1,2,3]}", "sequenced array inserts and append");
      expect_apply_render(
          "[[1]]", R"([{"op":"add","path":"/0/1","value":2}])", "[[1,2]]",
          "nested array insert");
    }};

// @test patch.apply.add_and_replace_root
[[maybe_unused]] static const registrar test_patch_apply_root_ops{
    "patch.apply.add_and_replace_root", [] {
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"add","path":"","value":[1,2]}])",
                          "[1,2]", "add at root replaces document");
      expect_apply_render("1", R"([{"op":"add","path":"","value":null}])",
                          "null", "add root null");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"replace","path":"","value":{"b":2}}])",
                          "{\"b\":2}", "replace root");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"replace","path":"","value":"s"}])",
                          "\"s\"", "replace root with string");
      const document target = parse_ok("{\"x\":1}");
      const document patch_document =
          parse_ok(R"([{"op":"add","path":"/y","value":2}])");
      auto applied = apply_patch(target, patch_document);
      check(applied.has_value(), "document overload add");
      if (applied) {
        expect_equal(render(*applied), std::string{"{\"x\":1,\"y\":2}"});
      }
      expect_equal(render(target), std::string{"{\"x\":1}"},
               "target document unchanged");
    }};

// @test patch.apply.remove
[[maybe_unused]] static const registrar test_patch_apply_remove{
    "patch.apply.remove", [] {
      expect_apply_render("{\"a\":1,\"b\":2}",
                          R"([{"op":"remove","path":"/a"}])",
                          "{\"b\":2}", "remove object member");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"remove","path":"/a"}])", "{}",
                          "remove last member");
      expect_apply_render("[0,1,2]", R"([{"op":"remove","path":"/1"}])",
                          "[0,2]", "remove array element shifts");
      expect_apply_render("[0,1,2]",
                          R"([{"op":"remove","path":"/2"},{"op":"remove","path":"/0"}])",
                          "[1]", "descending removals");
      expect_apply_render(
          "{\"a/b\":1,\"a~b\":2,\"\":3}",
          R"([{"op":"remove","path":"/a~1b"},{"op":"remove","path":"/"},{"op":"remove","path":"/a~0b"}])",
          "{}", "remove escaped and empty keys");
      expect_apply_render(
          "{\"a\":{\"b\":[1,2,3]}}",
          R"([{"op":"remove","path":"/a/b/1"}])",
          "{\"a\":{\"b\":[1,3]}}", "remove nested array element");
    }};

// @test patch.apply.replace
[[maybe_unused]] static const registrar test_patch_apply_replace{
    "patch.apply.replace", [] {
      expect_apply_render("{\"a\":1,\"b\":2}",
                          R"([{"op":"replace","path":"/a","value":9}])",
                          "{\"a\":9,\"b\":2}",
                          "replace object member preserves position");
      expect_apply_render("[1,2,3]",
                          R"([{"op":"replace","path":"/1","value":9}])",
                          "[1,9,3]", "replace array element");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"replace","path":"/a","value":null}])",
                          "{\"a\":null}", "replace with null");
      expect_apply_render(
          "{\"a\":{\"b\":1}}",
          R"([{"op":"replace","path":"/a/b","value":[1,2]}])",
          "{\"a\":{\"b\":[1,2]}}", "replace nested value");
    }};

// @test patch.apply.move_semantics
[[maybe_unused]] static const registrar test_patch_apply_move{
    "patch.apply.move_semantics", [] {
      expect_apply_render(
          "{\"a\":1,\"b\":2}",
          R"([{"op":"move","from":"/a","path":"/c"}])",
          "{\"b\":2,\"c\":1}", "move object member to new key");
      expect_apply_render(
          "{\"a\":1,\"b\":2}",
          R"([{"op":"move","from":"/a","path":"/b"}])", "{\"b\":1}",
          "move onto existing object member replaces it");
      expect_apply_render(
          "{\"arr\":[0,1,2]}",
          R"([{"op":"move","from":"/arr/0","path":"/arr/2"}])",
          "{\"arr\":[1,2,0]}", "move array element forward");
      expect_apply_render(
          "{\"arr\":[0,1,2]}",
          R"([{"op":"move","from":"/arr/2","path":"/arr/0"}])",
          "{\"arr\":[2,0,1]}", "move array element backward");
      expect_apply_render(
          "{\"arr\":[0,1,2],\"x\":9}",
          R"([{"op":"move","from":"/x","path":"/arr/-"}])",
          "{\"arr\":[0,1,2,9]}", "move object value appended to array");
      expect_apply_render(
          "{\"a\":{\"b\":5,\"c\":6}}",
          R"([{"op":"move","from":"/a/b","path":"/a"}])", "{\"a\":5}",
          "move child to ancestor object member");
      expect_apply_render(
          "{\"a\":{\"b\":1},\"x\":2}",
          R"([{"op":"move","from":"/a","path":""}])", "{\"b\":1}",
          "move member to document root");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"move","from":"/a","path":"/a"}])",
                          "{\"a\":1}", "move to same path is no-op");
      expect_apply_render("{\"a\":1}", R"([{"op":"move","from":"","path":""}])",
                          "{\"a\":1}", "move root to root is no-op");
      expect_apply_render("{\"a\":{\"b\":1}}",
                          R"([{"op":"move","from":"/a/b","path":"/z"}])",
                          "{\"a\":{},\"z\":1}", "move out of nested object");
    }};

// @test patch.apply.copy_semantics
[[maybe_unused]] static const registrar test_patch_apply_copy{
    "patch.apply.copy_semantics", [] {
      expect_apply_render(
          "{\"a\":1}",
          R"([{"op":"copy","from":"/a","path":"/b"}])",
          "{\"a\":1,\"b\":1}", "copy object member");
      expect_apply_render(
          "{\"a\":1,\"b\":2}",
          R"([{"op":"copy","from":"/a","path":"/b"}])",
          "{\"a\":1,\"b\":1}", "copy overwrites existing member");
      expect_apply_render(
          "{\"arr\":[1,2]}",
          R"([{"op":"copy","from":"/arr/0","path":"/arr/-"}])",
          "{\"arr\":[1,2,1]}", "copy array element append");
      expect_apply_render(
          "{\"a\":1}",
          R"([{"op":"copy","from":"","path":"/self"}])",
          "{\"a\":1,\"self\":{\"a\":1}}", "copy root into child");
      expect_apply_render(
          "{\"a\":{\"x\":1}}",
          R"([{"op":"copy","from":"/a","path":"/a/self"}])",
          "{\"a\":{\"x\":1,\"self\":{\"x\":1}}}",
          "copy into child of source uses snapshot");
      expect_apply_render(
          "{\"a\":{\"x\":1},\"b\":{\"y\":2}}",
          R"([{"op":"copy","from":"/a","path":"/b"}])",
          "{\"a\":{\"x\":1},\"b\":{\"x\":1}}", "copy nested object");
      expect_apply_render(
          "{\"a\":[1,2]}",
          R"([{"op":"copy","from":"/a","path":"/a/1"}])",
          "{\"a\":[1,[1,2],2]}", "copy into array child");
      expect_apply_render("{\"a\":1}",
                          R"([{"op":"copy","from":"/a","path":"/a"}])",
                          "{\"a\":1}", "copy to same path is no-op");
    }};

// @test patch.apply.test_equality
[[maybe_unused]] static const registrar test_patch_apply_test_equality{
    "patch.apply.test_equality", [] {
      const document target = parse_ok(
          R"({"a":1,"f":1.0,"z":0,"nz":-0.0,"obj":{"x":1,"y":2},)"
          R"("arr":[1,2,{"k":"v"}]})");
      auto passing = apply_patch(
          target,
          R"([{"op":"test","path":"/a","value":1.0},)"
          R"({"op":"test","path":"/f","value":1},)"
          R"({"op":"test","path":"/z","value":-0.0},)"
          R"({"op":"test","path":"/nz","value":0},)"
          R"({"op":"test","path":"/obj","value":{"y":2,"x":1}},)"
          R"({"op":"test","path":"/arr","value":[1.0,2,{"k":"v"}]}])");
      check(passing.has_value(), "numeric and key-order equality passes");
      if (passing) {
        expect_equal(render(*passing), render(target), "test op preserves target");
      }
      const document int_target = parse_ok("1");
      const document double_patch = parse_ok(
          R"([{"op":"test","path":"","value":1.0}])");
      check(apply_patch(int_target, double_patch).has_value(),
            "root integer equals floating one");
      const document large_target = parse_ok("9223372036854775808");
      const document large_same = parse_ok(
          R"([{"op":"test","path":"","value":9223372036854775808}])");
      const document large_near = parse_ok(
          R"([{"op":"test","path":"","value":9223372036854775807}])");
      check(apply_patch(large_target, large_same).has_value(),
            "large double-stored integer equals itself");
      check(!apply_patch(large_target, large_near).has_value(),
            "int64 max differs from double 2^63");
    }};

// @test patch.apply.test_failures
[[maybe_unused]] static const registrar test_patch_apply_test_failures{
    "patch.apply.test_failures", [] {
      expect_apply_failure(
          "{\"a\":1}", R"([{"op":"test","path":"/a","value":2}])",
          error_code::conflict, "/a", "test failed: values are not equal",
          "test scalar mismatch");
      expect_apply_failure(
          "{\"a\":[1,2]}", R"([{"op":"test","path":"/a","value":[2,1]}])",
          error_code::conflict, "/a", "test failed: values are not equal",
          "test array order mismatch");
      expect_apply_failure(
          "{\"a\":{\"x\":1}}",
          R"([{"op":"test","path":"/a","value":{"x":1,"y":2}}])",
          error_code::conflict, "/a", "test failed: values are not equal",
          "test object extra key mismatch");
      expect_apply_failure(
          "{\"a\":1}", R"([{"op":"test","path":"/a","value":"1"}])",
          error_code::conflict, "/a", "test failed: values are not equal",
          "test number vs string mismatch");
      expect_apply_failure(
          "{\"a\":2}", R"([{"op":"test","path":"","value":{"a":1}}])",
          error_code::conflict, "", "test failed: values are not equal",
          "test root mismatch");
      expect_apply_failure("{}", R"([{"op":"test","path":"/a","value":1}])",
                           error_code::missing_key, "/a", "missing key 'a'",
                           "test missing member");
      expect_apply_failure("[]", R"([{"op":"test","path":"/0","value":1}])",
                           error_code::out_of_range, "/0",
                           "array index out of range",
                           "test array index out of range");
      expect_apply_failure("[]", R"([{"op":"test","path":"/00","value":1}])",
                           error_code::invalid_pointer, "/00",
                           "invalid array index in pointer",
                           "test invalid array index");
    }};

// @test patch.apply.errors_structural
[[maybe_unused]] static const registrar test_patch_apply_errors_structural{
    "patch.apply.errors_structural", [] {
      expect_apply_failure("{}", "{}", error_code::type_mismatch, "",
                           "patch must be an array", "patch not array");
      expect_apply_failure("{}", "[1]", error_code::type_mismatch, "/0",
                           "operation must be an object", "operation scalar");
      expect_apply_failure("{}", "[null]", error_code::type_mismatch, "/0",
                           "operation must be an object", "operation null");
      expect_apply_failure("{}", "[{}]", error_code::missing_key, "/0",
                           "missing op", "missing op member");
      expect_apply_failure("{}", R"([{"op":1,"path":""}])",
                           error_code::type_mismatch, "/0",
                           "op must be a string", "non-string op");
      expect_apply_failure("{}", R"([{"op":"add"}])",
                           error_code::missing_key, "/0", "missing path",
                           "missing path member");
      expect_apply_failure("{}", R"([{"op":"add","path":1,"value":1}])",
                           error_code::type_mismatch, "/0",
                           "path must be a string", "non-string path");
      expect_apply_failure(
          "{}", R"([{"op":"bogus","path":""}])", error_code::syntax, "/0",
          "unknown patch operation 'bogus'", "unknown operation");
      expect_apply_failure("{}", R"([{"op":"add","path":""}])",
                           error_code::missing_key, "/0", "missing value",
                           "add missing value");
      expect_apply_failure("{}", R"([{"op":"replace","path":""}])",
                           error_code::missing_key, "/0", "missing value",
                           "replace missing value");
      expect_apply_failure(
          "{}", R"([{"op":"test","path":""}])", error_code::missing_key,
          "/0", "missing value", "test missing value");
      expect_apply_failure("{}", R"([{"op":"move","path":""}])",
                           error_code::missing_key, "/0", "missing from",
                           "move missing from");
      expect_apply_failure("{}", R"([{"op":"copy","path":""}])",
                           error_code::missing_key, "/0", "missing from",
                           "copy missing from");
      expect_apply_failure("{}", R"([{"op":"copy","path":"/a","from":1}])",
                           error_code::type_mismatch, "/0",
                           "from must be a string", "non-string from");
      expect_apply_failure(
          "{}",
          R"([{"op":"add","path":"/a","value":1},{"op":"remove"},{"op":"add","path":"/b","value":2}])",
          error_code::missing_key, "/1", "missing path",
          "second operation index in error path");
      expect_apply_failure("{}",
                           R"([{"op":"add","path":"/a","value":1},{"op":"nope","path":""}])",
                           error_code::syntax, "/1",
                           "unknown patch operation 'nope'",
                           "later operation unknown");
      expect_apply_failure(
          "{}", R"([{"op":"add","path":"bad"}])", error_code::missing_key,
          "/0", "missing value", "required member checked before pointer");
    }};

// @test patch.apply.errors_pointer_syntax
[[maybe_unused]] static const registrar test_patch_apply_error_pointers{
    "patch.apply.errors_pointer_syntax", [] {
      expect_apply_failure("{}", R"([{"op":"add","path":"a","value":1}])",
                           error_code::invalid_pointer, "a",
                           "pointer must start with '/'",
                           "pointer missing slash");
      expect_apply_failure("{}", R"([{"op":"remove","path":"/a~2b"}])",
                           error_code::invalid_pointer, "/a~2b",
                           "invalid pointer escape", "invalid escape digit");
      expect_apply_failure("{}", R"([{"op":"remove","path":"/a~"}])",
                           error_code::invalid_pointer, "/a~",
                           "invalid pointer escape", "trailing tilde");
      expect_apply_failure("{}", R"([{"op":"move","path":"/b","from":"bad"}])",
                           error_code::invalid_pointer, "bad",
                           "pointer must start with '/'",
                           "invalid from pointer");
      expect_apply_failure("{}", R"([{"op":"copy","path":"/b","from":"/a~"}])",
                           error_code::invalid_pointer, "/a~",
                           "invalid pointer escape", "invalid from escape");
      expect_apply_failure("[1]", R"([{"op":"remove","path":"/01"}])",
                           error_code::invalid_pointer, "/01",
                           "invalid array index in pointer",
                           "leading zero index");
      expect_apply_failure("[1]", R"([{"op":"remove","path":"/x"}])",
                           error_code::invalid_pointer, "/x",
                           "invalid array index in pointer",
                           "non-numeric index");
      expect_apply_failure("[1]", R"([{"op":"remove","path":"/-"}])",
                           error_code::invalid_pointer, "/-",
                           "invalid array index in pointer",
                           "dash invalid for remove");
      expect_apply_failure("[1]", R"([{"op":"replace","path":"/-","value":2}])",
                           error_code::invalid_pointer, "/-",
                           "invalid array index in pointer",
                           "dash invalid for replace");
      expect_apply_failure("[1]", R"([{"op":"test","path":"/-","value":1}])",
                           error_code::invalid_pointer, "/-",
                           "invalid array index in pointer",
                           "dash invalid for test");
      expect_apply_failure("[1]",
                           R"([{"op":"add","path":"/01","value":2}])",
                           error_code::invalid_pointer, "/01",
                           "invalid array index in pointer",
                           "dash add leading zero");
      expect_apply_failure(
          "{\"a\":[1]}",
          R"([{"op":"add","path":"/a/-/x","value":1}])",
          error_code::invalid_pointer, "/a/-/x",
          "invalid array index in pointer", "dash intermediate segment");
    }};

// @test patch.apply.errors_resolution
[[maybe_unused]] static const registrar test_patch_apply_error_resolution{
    "patch.apply.errors_resolution", [] {
      expect_apply_failure("{}", R"([{"op":"remove","path":"/a"}])",
                           error_code::missing_key, "/a", "missing key 'a'",
                           "remove missing object member");
      expect_apply_failure("{}", R"([{"op":"replace","path":"/a","value":1}])",
                           error_code::missing_key, "/a", "missing key 'a'",
                           "replace missing object member");
      expect_apply_failure("[1]", R"([{"op":"remove","path":"/1"}])",
                           error_code::out_of_range, "/1",
                           "array index out of range", "remove out of range");
      expect_apply_failure("[1]", R"([{"op":"replace","path":"/1","value":2}])",
                           error_code::out_of_range, "/1",
                           "array index out of range", "replace out of range");
      expect_apply_failure("[]", R"([{"op":"add","path":"/1","value":2}])",
                           error_code::out_of_range, "/1",
                           "array index out of range", "add out of range");
      expect_apply_failure("1", R"([{"op":"add","path":"/a","value":2}])",
                           error_code::type_mismatch, "/a",
                           "pointer step into scalar value",
                           "add under scalar root");
      expect_apply_failure("1", R"([{"op":"remove","path":"/a"}])",
                           error_code::type_mismatch, "/a",
                           "pointer step into scalar value",
                           "remove under scalar root");
      expect_apply_failure("{\"a\":1}",
                           R"([{"op":"add","path":"/a/b","value":2}])",
                           error_code::type_mismatch, "/a/b",
                           "pointer step into scalar value",
                           "add child of scalar member");
      expect_apply_failure("{}",
                           R"([{"op":"add","path":"/a/b","value":2}])",
                           error_code::missing_key, "/a/b", "missing key 'a'",
                           "missing intermediate member");
      expect_apply_failure("{\"a\":[]}",
                           R"([{"op":"add","path":"/a/0/b","value":2}])",
                           error_code::out_of_range, "/a/0/b",
                           "array index out of range",
                           "missing intermediate array index");
      expect_apply_failure("{\"a\":1}",
                           R"([{"op":"move","from":"/missing","path":"/b"}])",
                           error_code::missing_key, "/missing",
                           "missing key 'missing'", "move missing source");
      expect_apply_failure("{\"a\":1}",
                           R"([{"op":"copy","from":"/missing","path":"/b"}])",
                           error_code::missing_key, "/missing",
                           "missing key 'missing'", "copy missing source");
      expect_apply_failure(
          "{\"a\":1}", R"([{"op":"move","from":"/a","path":"/a/b"}])",
          error_code::conflict, "/a/b", "move destination is inside source",
          "move into child rejected");
      expect_apply_failure(
          "{\"a\":{\"b\":1}}",
          R"([{"op":"move","from":"/a","path":"/a/b/c"}])",
          error_code::conflict, "/a/b/c",
          "move destination is inside source",
          "move into deeper child rejected");
      expect_apply_failure(
          "{\"a\":1}", R"([{"op":"move","from":"","path":"/a"}])",
          error_code::conflict, "/a", "move destination is inside source",
          "move root into child rejected");
      expect_apply_failure("{\"a\":1}", R"([{"op":"remove","path":""}])",
                           error_code::invalid_pointer, "",
                           "cannot remove document root", "remove root");
      expect_apply_failure("{}", R"([{"op":"add","path":"/a/b","value":1}])",
                           error_code::missing_key, "/a/b", "missing key 'a'",
                           "parent missing before value use");
    }};

// @test patch.apply.atomicity_and_sequence
[[maybe_unused]] static const registrar test_patch_apply_atomicity{
    "patch.apply.atomicity_and_sequence", [] {
      expect_apply_render(
          "{\"a\":1}",
          R"([{"op":"add","path":"/b","value":[2,3]},{"op":"test","path":"/a","value":1},{"op":"replace","path":"/b/1","value":4},{"op":"copy","from":"/a","path":"/c"},{"op":"move","from":"/c","path":"/d"},{"op":"remove","path":"/b/0"}])",
          "{\"a\":1,\"b\":[4],\"d\":1}", "six operation sequence");
      const document target = parse_ok("{\"a\":1}");
      auto failing = apply_patch(
          target,
          R"([{"op":"add","path":"/b","value":2},{"op":"remove","path":"/missing"}])");
      check(!failing.has_value(), "later operation failure");
      if (!failing) {
        expect_equal(failing.error().code, error_code::missing_key);
        expect_equal(failing.error().path, std::string{"/missing"});
      }
      expect_equal(render(target), std::string{"{\"a\":1}"},
               "target untouched after failure");
      const document mv_target = parse_ok("{\"a\":1,\"arr\":[1]}");
      auto move_failure =
          apply_patch(mv_target,
                      R"([{"op":"move","from":"/a","path":"/arr/5"}])");
      check(!move_failure.has_value(), "move add failure");
      if (!move_failure) {
        expect_equal(move_failure.error().code, error_code::out_of_range);
        expect_equal(move_failure.error().path, std::string{"/arr/5"});
        expect_equal(move_failure.error().message,
                 std::string{"array index out of range"});
      }
      expect_equal(render(mv_target), std::string{"{\"a\":1,\"arr\":[1]}"},
               "target untouched after move failure");
      auto empty_patch = apply_patch(target, "[]");
      check(empty_patch.has_value(), "empty patch succeeds");
      if (empty_patch) {
        expect_equal(render(*empty_patch), render(target), "empty patch identity");
      }
    }};

// @test patch.apply.rfc6902_examples
[[maybe_unused]] static const registrar test_patch_apply_rfc_examples{
    "patch.apply.rfc6902_examples", [] {
      expect_apply_render(
          "{\"foo\":\"bar\"}",
          R"([{"op":"add","path":"/baz","value":"qux"}])",
          "{\"foo\":\"bar\",\"baz\":\"qux\"}", "rfc add object member");
      expect_apply_render(
          "{\"foo\":[\"bar\",\"baz\"]}",
          R"([{"op":"add","path":"/foo/1","value":"qux"}])",
          "{\"foo\":[\"bar\",\"qux\",\"baz\"]}", "rfc array insert");
      expect_apply_render(
          "{\"foo\":\"bar\"}",
          R"([{"op":"replace","path":"/foo","value":"baz"}])",
          "{\"foo\":\"baz\"}", "rfc replace");
      expect_apply_render(
          "{\"foo\":\"bar\",\"baz\":\"qux\"}",
          R"([{"op":"remove","path":"/baz"}])", "{\"foo\":\"bar\"}",
          "rfc remove");
      expect_apply_render(
          "{\"foo\":{\"bar\":\"baz\",\"waldo\":\"fred\"},\"qux\":{\"corge\":\"grault\"}}",
          R"([{"op":"move","from":"/foo/waldo","path":"/qux/thud"}])",
          "{\"foo\":{\"bar\":\"baz\"},\"qux\":{\"corge\":\"grault\",\"thud\":\"fred\"}}",
          "rfc move");
      expect_apply_render(
          "{\"foo\":{\"bar\":\"baz\",\"waldo\":\"fred\"},\"qux\":{\"corge\":\"grault\"}}",
          R"([{"op":"copy","from":"/foo/waldo","path":"/qux/thud"}])",
          "{\"foo\":{\"bar\":\"baz\",\"waldo\":\"fred\"},\"qux\":{\"corge\":\"grault\",\"thud\":\"fred\"}}",
          "rfc copy");
      expect_apply_render(
          "{\"foo\":[\"bar\",\"baz\"]}",
          R"([{"op":"test","path":"/foo/1","value":"baz"}])",
          "{\"foo\":[\"bar\",\"baz\"]}", "rfc test pass");
      expect_apply_render(
          "{\"/\":9,\"~1\":10}",
          R"([{"op":"test","path":"/~1","value":9},{"op":"test","path":"/~01","value":10}])",
          "{\"/\":9,\"~1\":10}", "rfc6901 escaped tokens");
    }};

// @test patch.apply.textual_parse_errors
[[maybe_unused]] static const registrar test_patch_apply_parse_errors{
    "patch.apply.textual_parse_errors", [] {
      const std::string bad_target = "{\n  \"a\": }";
      auto expected_target = reflect::json::parse(bad_target);
      check(!expected_target.has_value(), "bad target rejected");
      auto result = apply_patch(bad_target, "[]");
      check(!result.has_value(), "bad target apply rejected");
      if (!expected_target && !result) {
        const auto& expected = expected_target.error();
        const auto& actual = result.error();
        expect_equal(actual.offset, expected.offset);
        expect_equal(actual.message, expected.message);
        expect_equal(actual.code, expected.code);
        expect_equal(actual.line, expected.line);
        expect_equal(actual.column, expected.column);
        check(actual.line >= 2U, "line located for multiline target");
      }
      const std::string bad_patch = "[\n  {\"op\": }]";
      auto expected_patch = reflect::json::parse(bad_patch);
      check(!expected_patch.has_value(), "bad patch rejected");
      auto patch_result = apply_patch("{}", bad_patch);
      check(!patch_result.has_value(), "bad patch apply rejected");
      if (!expected_patch && !patch_result) {
        const auto& expected = expected_patch.error();
        const auto& actual = patch_result.error();
        expect_equal(actual.offset, expected.offset);
        expect_equal(actual.message, expected.message);
        expect_equal(actual.code, expected.code);
        expect_equal(actual.line, expected.line);
        expect_equal(actual.column, expected.column);
        check(actual.line >= 2U, "line located for multiline patch");
      }
      auto both_bad = apply_patch("{", "[");
      auto target_first = reflect::json::parse("{");
      check(!both_bad.has_value() && !target_first.has_value(),
            "both bad rejected");
      if (!both_bad && !target_first) {
        expect_equal(both_bad.error().offset, target_first.error().offset);
        expect_equal(both_bad.error().line, target_first.error().line);
      }
      reflect::engine::format::parse_options reject_duplicates;
      reject_duplicates.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      auto duplicate_result =
          apply_patch("{\"a\":1,\"a\":2}", "[]", reject_duplicates);
      check(!duplicate_result.has_value(), "duplicate keys rejected");
      if (!duplicate_result) {
        expect_equal(duplicate_result.error().code, error_code::duplicate_key);
        check(duplicate_result.error().line > 0U, "duplicate line located");
      }
      reflect::engine::format::parse_options depth_limit;
      depth_limit.max_depth = 2;
      auto depth_result = apply_patch("[[[1]]]", "[]", depth_limit);
      check(!depth_result.has_value(), "depth limit applied to target");
      if (!depth_result) {
        expect_equal(depth_result.error().code, error_code::max_depth);
      }
      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      auto trailing_result = apply_patch("{\"a\":1} trailing", "[]", trailing);
      check(trailing_result.has_value(), "allow_trailing forwarded");
      if (trailing_result) {
        expect_equal(render(*trailing_result), std::string{"{\"a\":1}"});
      }
      auto strict_trailing = apply_patch("{\"a\":1} trailing", "[]");
      check(!strict_trailing.has_value(), "strict trailing rejected");
    }};

// @test patch.diff.basic_shapes
[[maybe_unused]] static const registrar test_patch_diff_basic{
    "patch.diff.basic_shapes", [] {
      expect_equal(render(diff_ok("{\"a\":[1,2]}", "{\"a\":[1,2]}")),
               std::string{"[]"}, "equal object empty patch");
      expect_equal(render(diff_ok("null", "null")), std::string{"[]"},
               "equal null empty patch");
      expect_equal(render(diff_ok("1", "2")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"\",\"value\":2}]"},
               "root scalar replace");
      expect_equal(render(diff_ok("\"a\"", "null")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"\",\"value\":null}]"},
               "string to null replace");
      expect_equal(render(diff_ok("true", "false")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"\",\"value\":false}]"},
               "bool replace");
      expect_equal(render(diff_ok("[]", "{}")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"\",\"value\":{}}]"},
               "array to object replace at root");
      expect_equal(render(diff_ok("{\"a\":1}", "[1]")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"\",\"value\":[1]}]"},
               "object to array replace at root");
      expect_equal(render(diff_ok("1", "1.0")), std::string{"[]"},
               "numerically equal number kinds emit nothing");
      expect_equal(render(diff_ok("0", "-0.0")), std::string{"[]"},
               "signed zero numerically equal");
      expect_equal(render(diff_ok("{\"a\":1,\"b\":2}","{\"b\":2,\"a\":1}")),
               std::string{"[]"}, "object key order alone emits nothing");
      const document empty =
          diff_ok("{\"a\":1}", "{\"a\":1}");
      expect_diff_structure(empty, "empty diff structure");
    }};

// @test patch.diff.objects_order
[[maybe_unused]] static const registrar test_patch_diff_objects{
    "patch.diff.objects_order", [] {
      expect_equal(
          render(diff_ok("{\"a\":1,\"b\":2,\"c\":3}",
                         "{\"c\":30,\"d\":4,\"b\":2}")),
          std::string{"[{\"op\":\"remove\",\"path\":\"/a\"},"
                      "{\"op\":\"replace\",\"path\":\"/c\",\"value\":30},"
                      "{\"op\":\"add\",\"path\":\"/d\",\"value\":4}]"},
          "object ordering removes left, recurses, adds right");
      expect_equal(render(diff_ok("{\"a\":1,\"b\":2}", "{\"a\":1}")),
               std::string{"[{\"op\":\"remove\",\"path\":\"/b\"}]"},
               "remove extra object member");
      expect_equal(render(diff_ok("{\"a\":1}", "{\"a\":1,\"b\":2,\"c\":3}")),
               std::string{"[{\"op\":\"add\",\"path\":\"/b\",\"value\":2},"
                           "{\"op\":\"add\",\"path\":\"/c\",\"value\":3}]"},
               "append missing right members in right order");
      expect_equal(render(diff_ok("{\"a\":1,\"b\":2}",
                              "{\"a\":9,\"b\":8,\"c\":7}")),
               std::string{"[{\"op\":\"replace\",\"path\":\"/a\",\"value\":9},"
                           "{\"op\":\"replace\",\"path\":\"/b\",\"value\":8},"
                           "{\"op\":\"add\",\"path\":\"/c\",\"value\":7}]"},
               "object replaces then adds");
      expect_equal(render(diff_ok("{\"a/b\":1,\"a~b\":2,\"\":3}",
                              "{\"a/b\":10,\"x/y\":4}")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"/a~1b\",\"value\":10},"
                   "{\"op\":\"remove\",\"path\":\"/a~0b\"},"
                   "{\"op\":\"remove\",\"path\":\"/\"},"
                   "{\"op\":\"add\",\"path\":\"/x~1y\",\"value\":4}]"},
               "escaped member paths");
      expect_equal(render(diff_ok("{\"a\":{\"b\":{\"c\":1}}}",
                              "{\"a\":{\"b\":{\"c\":2}}}")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"/a/b/c\",\"value\":2}]"},
               "nested object path");
      expect_equal(render(diff_ok("{\"a\":{\"b\":1}}", "{\"a\":{}}")),
               std::string{"[{\"op\":\"remove\",\"path\":\"/a/b\"}]"},
               "remove nested member");
      expect_equal(render(diff_ok("{\"a\":1,\"b\":2}", "{}")),
               std::string{"[{\"op\":\"remove\",\"path\":\"/a\"},"
                           "{\"op\":\"remove\",\"path\":\"/b\"}]"},
               "clear object left order");
      expect_equal(render(diff_ok("{}", "{\"a\":1,\"b\":2}")),
               std::string{"[{\"op\":\"add\",\"path\":\"/a\",\"value\":1},"
                           "{\"op\":\"add\",\"path\":\"/b\",\"value\":2}]"},
               "fill object right order");
    }};

// @test patch.diff.arrays_order
[[maybe_unused]] static const registrar test_patch_diff_arrays{
    "patch.diff.arrays_order", [] {
      expect_equal(render(diff_ok("[1,2,3,4]", "[1,9]")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"/1\",\"value\":9},"
                   "{\"op\":\"remove\",\"path\":\"/3\"},"
                   "{\"op\":\"remove\",\"path\":\"/2\"}]"},
               "array shrink repairs prefix then removes descending");
      expect_equal(render(diff_ok("[1,2]", "[1,2,3,4]")),
               std::string{"[{\"op\":\"add\",\"path\":\"/-\",\"value\":3},"
                           "{\"op\":\"add\",\"path\":\"/-\",\"value\":4}]"},
               "array grow appends with dash");
      expect_equal(render(diff_ok("[1,2,3]", "[0,2,3,4]")),
               std::string{"[{\"op\":\"replace\",\"path\":\"/0\",\"value\":0},"
                           "{\"op\":\"add\",\"path\":\"/-\",\"value\":4}]"},
               "array replace and append");
      expect_equal(render(diff_ok("[]", "[1,2]")),
               std::string{"[{\"op\":\"add\",\"path\":\"/-\",\"value\":1},"
                           "{\"op\":\"add\",\"path\":\"/-\",\"value\":2}]"},
               "fill empty array");
      expect_equal(render(diff_ok("[1,2,3]", "[]")),
               std::string{"[{\"op\":\"remove\",\"path\":\"/2\"},"
                           "{\"op\":\"remove\",\"path\":\"/1\"},"
                           "{\"op\":\"remove\",\"path\":\"/0\"}]"},
               "clear array descending");
      expect_equal(render(diff_ok("[1]", "[1,2,3,4]")),
               std::string{"[{\"op\":\"add\",\"path\":\"/-\",\"value\":2},"
                           "{\"op\":\"add\",\"path\":\"/-\",\"value\":3},"
                           "{\"op\":\"add\",\"path\":\"/-\",\"value\":4}]"},
               "append multiple in order");
      expect_equal(render(diff_ok("[{\"a\":1},{\"b\":2}]",
                              "[{\"a\":1},{\"b\":3}]")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"/1/b\",\"value\":3}]"},
               "array element object replace");
      expect_equal(render(diff_ok("[[1,2],[3]]", "[[1,4],[3,5]]")),
               std::string{
                   "[{\"op\":\"replace\",\"path\":\"/0/1\",\"value\":4},"
                   "{\"op\":\"add\",\"path\":\"/1/-\",\"value\":5}]"},
               "nested arrays paths");
      expect_equal(render(diff_ok("{\"arr\":[1,2,3]}", "{\"arr\":[1]}")),
               std::string{"[{\"op\":\"remove\",\"path\":\"/arr/2\"},"
                           "{\"op\":\"remove\",\"path\":\"/arr/1\"}]"},
               "nested array removals descending");
    }};

// @test patch.diff.structure_and_determinism
[[maybe_unused]] static const registrar test_patch_diff_determinism{
    "patch.diff.structure_and_determinism", [] {
      const document first = diff_ok(
          "{\"a\":1,\"b\":[1,2,3],\"c\":{\"d\":1}}",
          "{\"a\":2,\"b\":[1,4],\"c\":{\"d\":1,\"e\":true}}");
      expect_diff_structure(first, "mixed diff structure");
      const std::string rendered = render(first);
      for (int repeat = 0; repeat < 3; ++repeat) {
        const document again = diff_ok(
            "{\"a\":1,\"b\":[1,2,3],\"c\":{\"d\":1}}",
            "{\"a\":2,\"b\":[1,4],\"c\":{\"d\":1,\"e\":true}}");
        expect_equal(render(again), rendered, "diff output deterministic");
      }
      const document left =
          parse_ok("{\"a\":1,\"b\":[1,2,3],\"c\":{\"d\":1}}");
      const document right =
          parse_ok("{\"a\":2,\"b\":[1,4],\"c\":{\"d\":1,\"e\":true}}");
      auto via_docs = diff(left, right);
      check(via_docs.has_value(), "document diff succeeds");
      if (via_docs) {
        expect_equal(render(*via_docs), rendered,
                 "document and textual diff agree");
      }
      auto direct = diff(left, left);
      check(direct.has_value(), "self diff succeeds");
      if (direct) {
        expect_equal(render(*direct), std::string{"[]"},
                 "self diff is empty array");
      }
      const document empty_result =
          diff_ok("{\"a\":1,\"b\":2}", "{\"a\":1,\"b\":2}");
      expect_diff_structure(empty_result, "empty result structure");
    }};

// @test patch.diff.corpus_roundtrip_property
[[maybe_unused]] static const registrar test_patch_diff_corpus_roundtrip{
    "patch.diff.corpus_roundtrip_property", [] {
      const std::vector<std::string> corpus{
          "null",
          "true",
          "false",
          "0",
          "1",
          "1.0",
          "-1",
          "1.5",
          "\"s\"",
          "\"\"",
          "[]",
          "{}",
          "[1]",
          "[1,2]",
          "[1,2,3]",
          "{\"a\":1}",
          "{\"a\":1.0}",
          "{\"a\":2}",
          "{\"a\":1,\"b\":[2]}",
          "{\"a\":1,\"b\":[2,3]}",
          "{\"a/b\":{\"x~y\":[1,{\"z\":null}]}}",
          "{\"\":{}}",
          "{\"a\":[{\"b\":1},{\"c\":2}]}",
          "{\"a\":{\"b\":{\"c\":{\"d\":[true,false,null]}}}}"};
      for (std::size_t left_index = 0; left_index < corpus.size();
           ++left_index) {
        const document left_document = parse_ok(corpus[left_index]);
        for (std::size_t right_index = 0; right_index < corpus.size();
             ++right_index) {
          const std::string label = "corpus[" +
                                    std::to_string(left_index) + "][" +
                                    std::to_string(right_index) + "]";
          const document right_document = parse_ok(corpus[right_index]);
          auto patch_result = diff(left_document, right_document);
          if (!patch_result) {
            fail(label + ": diff failed: " + describe(patch_result.error()));
          }
          const document& patch_document = *patch_result;
          expect_diff_structure(patch_document, label);
          auto applied = apply_patch(left_document, patch_document);
          if (!applied) {
            fail(label + ": apply failed: " + quote(render(patch_document)) +
                 " error " + describe(applied.error()));
          }
          expect_semantic_equal(*applied, right_document, label);
          auto again = diff(*applied, right_document);
          if (!again) {
            fail(label + ": re-diff failed: " + describe(again.error()));
          }
          if (render(*again) != "[]") {
            fail(label + ": applied document not diff-equal: " +
                 render(*again));
          }
          auto textual = diff_json(corpus[left_index], corpus[right_index]);
          if (!textual) {
            fail(label + ": textual diff failed: " +
                 describe(textual.error()));
          }
          if (render(*textual) != render(patch_document)) {
            fail(label + ": textual and document diff differ");
          }
          auto repeat = diff(left_document, right_document);
          if (!repeat || render(*repeat) != render(patch_document)) {
            fail(label + ": diff not deterministic");
          }
        }
      }
    }};

// @test patch.diff.parse_errors_and_options
[[maybe_unused]] static const registrar test_patch_diff_parse_errors{
    "patch.diff.parse_errors_and_options", [] {
      const std::string bad_left = "{\n  \"a\":\n}";
      auto expected_left = reflect::json::parse(bad_left);
      auto left_failure = diff_json(bad_left, "{}");
      check(!expected_left.has_value() && !left_failure.has_value(),
            "bad left rejected");
      if (!expected_left && !left_failure) {
        expect_equal(left_failure.error().offset, expected_left.error().offset);
        expect_equal(left_failure.error().line, expected_left.error().line);
        expect_equal(left_failure.error().column, expected_left.error().column);
        expect_equal(left_failure.error().message, expected_left.error().message);
        check(left_failure.error().line >= 2U, "left error line located");
      }
      const std::string bad_right = "{\n  \"b\":\n}";
      auto expected_right = reflect::json::parse(bad_right);
      auto right_failure = diff_json("{\"a\":1}", bad_right);
      check(!expected_right.has_value() && !right_failure.has_value(),
            "bad right rejected");
      if (!expected_right && !right_failure) {
        expect_equal(right_failure.error().offset, expected_right.error().offset);
        expect_equal(right_failure.error().line, expected_right.error().line);
        expect_equal(right_failure.error().column, expected_right.error().column);
        expect_equal(right_failure.error().message, expected_right.error().message);
      }
      reflect::engine::format::parse_options options;
      options.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto duplicate_failure =
          diff_json("{\"a\":1,\"a\":2}", "{}", options);
      check(!duplicate_failure.has_value(), "diff rejects duplicates");
      if (!duplicate_failure) {
        expect_equal(duplicate_failure.error().code, error_code::duplicate_key);
      }
      options.duplicates = reflect::engine::format::duplicate_keys::last_wins;
      options.allow_trailing = true;
      auto trailing = diff_json("{\"a\":1} trailing", "{\"a\":2} trailing",
                                options);
      check(trailing.has_value(), "diff forwards allow_trailing");
      if (trailing) {
        expect_equal(render(*trailing),
                 std::string{
                     "[{\"op\":\"replace\",\"path\":\"/a\",\"value\":2}]"});
      }
    }};

// @test patch.apply.document_model_fidelity
[[maybe_unused]] static const registrar test_patch_document_fidelity{
    "patch.apply.document_model_fidelity", [] {
      const document target = parse_ok(
          R"({"i":1,"d":2.5,"b":true,"n":null,"s":"a\"b","arr":[1],"obj":{"x":2}})");
      const document patch_document = parse_ok(
          R"([{"op":"move","from":"/i","path":"/obj/i"},)"
          R"({"op":"copy","from":"/d","path":"/arr/-"},)"
          R"({"op":"replace","path":"/s","value":"z"},)"
          R"({"op":"remove","path":"/n"}])");
      auto result = apply_patch(target, patch_document);
      check(result.has_value(), "fidelity patch succeeds");
      if (result) {
        const value root = result->root();
        expect_equal(root["obj"]["i"].as_int64(), std::int64_t{1});
        check(root["obj"]["i"].is_int64(), "integer kind preserved");
        expect_equal(root["arr"][1].as_double(), 2.5);
        check(root["arr"][1].is_double(), "double kind preserved");
        expect_equal(root["b"].as_bool(), true);
        expect_equal(root["s"].as_string(), std::string_view{"z"});
        check(!root.contains("n"), "removed member absent");
        check(!root.contains("i"), "moved member absent at source");
        check(!root["arr"][1].is_negative(), "copied double sign");
      }
      const document negative = parse_ok(
          R"([{"op":"add","path":"/x","value":-2.5},)"
          R"({"op":"add","path":"/y","value":-0.0},)"
          R"({"op":"add","path":"/z","value":-3}])");
      auto added = apply_patch(parse_ok("{}"), negative);
      check(added.has_value(), "negative values applied");
      if (added) {
        const value root = added->root();
        check(root["x"].is_negative(), "negative double kept sign");
        check(root["y"].is_negative(), "negative zero double kept sign");
        check(root["z"].is_negative(), "negative int kept sign");
        expect_equal(root["z"].as_int64(), std::int64_t{-3});
      }
    }};

// @test patch.apply.duplicate_policies_and_low_level_duplicates
[[maybe_unused]] static const registrar test_patch_apply_duplicates{
    "patch.apply.duplicate_policies_and_low_level_duplicates", [] {
      expect_apply_render("{\"a\":1,\"b\":2,\"a\":3}",
                          R"([{"op":"remove","path":"/a"}])", "{\"b\":2}",
                          "last_wins duplicate removed by key");
      expect_apply_render(
          "{\"a\":1,\"b\":2,\"a\":3}",
          R"([{"op":"replace","path":"/a","value":9}])",
          "{\"a\":9,\"b\":2}", "last_wins duplicate keeps first position");
      reflect::engine::format::parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first_target =
          apply_patch("{\"a\":1,\"a\":2}", "[]", first_wins);
      check(first_target.has_value(), "first_wins target parsed");
      if (first_target) {
        expect_equal(render(*first_target), std::string{"{\"a\":1}"},
                     "first_wins keeps first value");
      }
      auto patch_first = apply_patch(
          "{\"x\":1}",
          R"([{"op":"add","op":"remove","path":"/x","value":2}])",
          first_wins);
      check(patch_first.has_value(), "first_wins patch parsed");
      if (patch_first) {
        expect_equal(render(*patch_first), std::string{"{\"x\":2}"},
                     "first duplicate operation member wins");
      }
      reflect::engine::format::parse_options last_wins;
      last_wins.duplicates = reflect::engine::format::duplicate_keys::last_wins;
      auto patch_last = apply_patch(
          "{\"x\":1}",
          R"([{"op":"add","op":"remove","path":"/x","value":2}])",
          last_wins);
      check(patch_last.has_value(), "last_wins patch parsed");
      if (patch_last) {
        expect_equal(render(*patch_last), std::string{"{}"},
                     "last duplicate operation member wins");
      }
      reflect::engine::builder builder;
      const auto first = builder.make_int64(1);
      const auto second = builder.make_int64(1);
      const auto duplicate_root =
          builder.make_object({{"a", first}, {"a", second}});
      const document duplicate_target = builder.finish(duplicate_root);
      auto mismatch = apply_patch(
          duplicate_target,
          R"([{"op":"test","path":"","value":{"a":1,"b":2}}])");
      check(!mismatch.has_value(),
            "duplicate-key object is not equal to distinct object");
      if (!mismatch) {
        expect_equal(mismatch.error().code, error_code::conflict);
        expect_equal(mismatch.error().path, std::string{});
      }
      reflect::engine::builder left_builder;
      const auto left_value = left_builder.make_int64(1);
      const document left_doc = left_builder.finish(
          left_builder.make_object({{"a", left_value}}));
      reflect::engine::builder right_builder;
      const auto right_first = right_builder.make_int64(2);
      const auto right_second = right_builder.make_int64(2);
      const document right_doc = right_builder.finish(right_builder.make_object(
          {{"a", right_first}, {"a", right_second}}));
      auto duplicate_diff = diff(left_doc, right_doc);
      check(duplicate_diff.has_value(), "duplicate-key diff succeeds");
      if (duplicate_diff) {
        expect_equal(render(*duplicate_diff),
                     std::string{R"([{"op":"replace","path":"/a","value":2}])"},
                     "duplicate-key diff canonicalizes last value");
        auto duplicate_applied = apply_patch(left_doc, *duplicate_diff);
        check(duplicate_applied.has_value(),
              "duplicate-key diff applies to canonical result");
        if (duplicate_applied) {
          expect_equal(render(*duplicate_applied), std::string{R"({"a":2})"},
                       "duplicate-key apply canonicalizes last value");
        }
      }
      reflect::engine::builder patch_builder;
      const auto op_add = patch_builder.make_string("add");
      const auto op_remove = patch_builder.make_string("remove");
      const auto op_path = patch_builder.make_string("/x");
      const auto operation = patch_builder.make_object(
          {{"op", op_add}, {"op", op_remove}, {"path", op_path}});
      const document duplicate_patch = patch_builder.finish(
          patch_builder.make_array({operation}));
      auto applied_duplicate_patch = apply_patch(
          parse_ok(R"({"x":1})"), duplicate_patch);
      check(applied_duplicate_patch.has_value(),
            "low-level duplicate operation members canonicalize");
      if (applied_duplicate_patch) {
        expect_equal(render(*applied_duplicate_patch), std::string{"{}"},
                     "last duplicate operation member wins in patch doc");
      }
    }};

// @test patch.apply.test_numeric_exactness
[[maybe_unused]] static const registrar test_patch_apply_numeric_exactness{
    "patch.apply.test_numeric_exactness", [] {
      const document target = parse_ok(
          R"({"max":9223372036854775807,"min":-9223372036854775808,)"
          R"("odd":9007199254740993,"zero":0,"negzero":-0.0,)"
          R"("double":9223372036854775808,"umax":18446744073709551615})");
      const document passing = parse_ok(
          R"([{"op":"test","path":"/min","value":-9223372036854775808.0},)"
          R"({"op":"test","path":"/zero","value":-0.0},)"
          R"({"op":"test","path":"/negzero","value":0.0},)"
          R"({"op":"test","path":"/double","value":9223372036854775808},)"
          R"({"op":"test","path":"/umax","value":18446744073709551615.0}])");
      check(apply_patch(target, passing).has_value(),
            "exact numeric equality edge cases pass");
      const document near_max = parse_ok(
          R"([{"op":"test","path":"/max","value":9223372036854775808.0}])");
      auto max_result = apply_patch(target, near_max);
      check(!max_result.has_value(), "int64 max differs from double 2^63");
      if (!max_result) {
        expect_equal(max_result.error().code, error_code::conflict);
        expect_equal(max_result.error().path, std::string{"/max"});
      }
      const document near_odd = parse_ok(
          R"([{"op":"test","path":"/odd","value":9007199254740992.0}])");
      auto odd_result = apply_patch(target, near_odd);
      check(!odd_result.has_value(),
            "2^53+1 differs from nearest double");
      const document fraction = parse_ok(
          R"([{"op":"test","path":"/max","value":9223372036854775807.5}])");
      auto fraction_result = apply_patch(target, fraction);
      check(!fraction_result.has_value(),
            "fractional double differs from integer");
    }};

// @test patch.apply.document_patch_text_options_and_errors
[[maybe_unused]] static const registrar test_patch_apply_text_overloads{
    "patch.apply.document_patch_text_options_and_errors", [] {
      const document target = parse_ok("{\"a\":1}");
      const std::string bad_patch = "[\n  {\"op\": }]";
      auto expected = reflect::json::parse(bad_patch);
      auto result = apply_patch(target, bad_patch);
      check(!expected.has_value() && !result.has_value(),
            "document plus bad patch rejected");
      if (!expected && !result) {
        expect_equal(result.error().offset, expected.error().offset);
        expect_equal(result.error().line, expected.error().line);
        expect_equal(result.error().column, expected.error().column);
        expect_equal(result.error().message, expected.error().message);
        expect_equal(result.error().code, expected.error().code);
        check(result.error().line >= 2U, "patch error line located");
      }
      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto duplicate = apply_patch(
          target,
          R"([{"op":"add","path":"/b","value":1,"value":2}])", reject);
      check(!duplicate.has_value(), "patch duplicate key rejected");
      if (!duplicate) {
        expect_equal(duplicate.error().code, error_code::duplicate_key);
        check(duplicate.error().line > 0U, "patch duplicate located");
      }
      reflect::engine::format::parse_options trailing;
      trailing.allow_trailing = true;
      auto accepted = apply_patch(
          target, R"([{"op":"add","path":"/b","value":2}] trailing)",
          trailing);
      check(accepted.has_value(), "patch trailing option forwarded");
      if (accepted) {
        expect_equal(render(*accepted), std::string{"{\"a\":1,\"b\":2}"});
      }
    }};

// @test patch.diff.weird_keys_and_duplicate_policies
[[maybe_unused]] static const registrar test_patch_diff_weird_keys{
    "patch.diff.weird_keys_and_duplicate_policies", [] {
      const document left =
          parse_ok(R"json({"-":[1,2],"":{"a~b/c":0}})json");
      const document right =
          parse_ok(R"json({"-":[1,3,4],"b":true})json");
      auto difference = diff(left, right);
      check(difference.has_value(), "diff with dash and empty keys");
      if (!difference) {
        return;
      }
      expect_equal(
          render(*difference),
          std::string{
              "[{\"op\":\"replace\",\"path\":\"/-/1\",\"value\":3},"
              "{\"op\":\"add\",\"path\":\"/-/-\",\"value\":4},"
              "{\"op\":\"remove\",\"path\":\"/\"},"
              "{\"op\":\"add\",\"path\":\"/b\",\"value\":true}]"},
          "dash and empty key diff output");
      auto applied = apply_patch(left, *difference);
      check(applied.has_value(), "diff with dash/empty keys applies");
      if (applied) {
        expect_semantic_equal(*applied, right, "dash empty key roundtrip");
      }
      reflect::engine::format::parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto first = diff_json("{\"a\":1,\"a\":2}", "{\"a\":1}", first_wins);
      check(first.has_value(), "diff first_wins duplicates");
      if (first) {
        expect_equal(render(*first), std::string{"[]"},
                     "first_wins equal values emit nothing");
      }
      auto not_equal =
          diff_json("{\"a\":1,\"a\":2}", "{\"a\":2}", first_wins);
      check(not_equal.has_value(), "diff first_wins mismatch");
      if (not_equal) {
        expect_equal(
            render(*not_equal),
            std::string{
                "[{\"op\":\"replace\",\"path\":\"/a\",\"value\":2}]"},
            "first_wins mismatch output");
      }
      reflect::engine::format::parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto rejected =
          diff_json("{\"a\":1,\"a\":2}", "{}", reject);
      check(!rejected.has_value(), "diff rejects duplicate keys");
      if (!rejected) {
        expect_equal(rejected.error().code, error_code::duplicate_key);
      }
    }};

// @test patch.deep_nesting_safety
[[maybe_unused]] static const registrar test_patch_deep_nesting{
    "patch.deep_nesting_safety", [] {
      constexpr std::size_t depth = 4096;
      reflect::engine::builder left_builder;
      std::uint32_t left_root = left_builder.make_int64(1);
      for (std::size_t level = 0; level < depth; ++level) {
        left_root = left_builder.make_array({left_root});
      }
      const document left_doc = left_builder.finish(left_root);
      reflect::engine::builder right_builder;
      std::uint32_t right_root = right_builder.make_int64(2);
      for (std::size_t level = 0; level < depth; ++level) {
        right_root = right_builder.make_array({right_root});
      }
      const document right_doc = right_builder.finish(right_root);
      auto identity = apply_patch(left_doc, "[]");
      check(identity.has_value(), "identity patch handles deep document");
      if (identity) {
        auto same = diff(*identity, left_doc);
        check(same.has_value() && render(*same) == "[]",
              "deep identity document roundtrips");
      }
      auto difference = diff(left_doc, right_doc);
      check(difference.has_value() && difference->root().is_array(),
            "deep diff succeeds");
      if (difference) {
        const value operations = difference->root();
        check(operations.size() == std::size_t{1},
              "deep diff emits one operation");
        if (operations.size() == std::size_t{1}) {
          const value operation = operations[0];
          expect_equal(operation["path"].as_string().size(),
                       depth * 2, "deep diff path length");
          expect_equal(operation["value"].as_int64(), std::int64_t{2});
        }
        auto applied = apply_patch(left_doc, *difference);
        check(applied.has_value(), "deep diff applies");
        if (applied) {
          auto again = diff(*applied, right_doc);
          check(again.has_value() && render(*again) == "[]",
                "deep diff application matches right");
        }
        const std::string patch_text = render(*difference);
        auto parsed_patch = reflect::json::parse(patch_text);
        check(parsed_patch.has_value(), "deep diff patch parses as text");
        if (parsed_patch) {
          auto applied_text = apply_patch(left_doc, *parsed_patch);
          check(applied_text.has_value(), "deep textual patch applies");
          if (applied_text) {
            auto check_diff = diff(*applied_text, right_doc);
            check(check_diff.has_value() && render(*check_diff) == "[]",
                  "deep textual patch matches right");
          }
        }
      }
    }};

// @test patch.deep_object_nesting_safety
[[maybe_unused]] static const registrar test_patch_deep_object_nesting{
    "patch.deep_object_nesting_safety", [] {
      constexpr std::size_t depth = 2048;
      reflect::engine::builder left_builder;
      std::uint32_t left_root = left_builder.make_int64(1);
      for (std::size_t level = 0; level < depth; ++level) {
        left_root =
            left_builder.make_object({{"k", left_root}});
      }
      const document left_doc = left_builder.finish(left_root);
      reflect::engine::builder right_builder;
      std::uint32_t right_root = right_builder.make_int64(2);
      for (std::size_t level = 0; level < depth; ++level) {
        right_root =
            right_builder.make_object({{"k", right_root}});
      }
      const document right_doc = right_builder.finish(right_root);
      auto identity = apply_patch(left_doc, "[]");
      check(identity.has_value(), "identity patch handles deep object");
      auto difference = diff(left_doc, right_doc);
      check(difference.has_value() && difference->root().is_array(),
            "deep object diff succeeds");
      if (difference) {
        const value operations = difference->root();
        check(operations.size() == std::size_t{1},
              "deep object diff emits one operation");
        if (operations.size() == std::size_t{1}) {
          const value operation = operations[0];
          expect_equal(operation["path"].as_string().size(), depth * 2,
                       "deep object diff path length");
          expect_equal(operation["value"].as_int64(), std::int64_t{2});
        }
        auto applied = apply_patch(left_doc, *difference);
        check(applied.has_value(), "deep object diff applies");
        if (applied) {
          auto again = diff(*applied, right_doc);
          check(again.has_value() && render(*again) == "[]",
                "deep object diff application matches right");
        }
      }
    }};

// @test patch.wide_object_duplicate_canonicalization
[[maybe_unused]] static const registrar test_patch_wide_object_duplicates{
    "patch.wide_object_duplicate_canonicalization", [] {
      const auto make_wide = [](std::int64_t first_seventh,
                                bool append_duplicate) {
        reflect::engine::builder builder;
        std::vector<std::string> keys;
        keys.reserve(19);
        for (int index = 0; index < 19; ++index) {
          keys.push_back("k" + std::to_string(index));
        }
        std::vector<reflect::engine::builder::object_entry> members;
        members.reserve(20);
        for (int index = 0; index < 19; ++index) {
          const std::int64_t value =
              index == 7 ? first_seventh : static_cast<std::int64_t>(index);
          members.push_back({keys[static_cast<std::size_t>(index)],
                             builder.make_int64(value)});
        }
        if (append_duplicate) {
          members.push_back({keys[7], builder.make_int64(99)});
        }
        return builder.finish(builder.make_object(members));
      };
      const document duplicate = make_wide(7, true);
      const document canonical = make_wide(99, false);
      auto difference = diff(duplicate, canonical);
      check(difference.has_value(), "wide duplicate diff succeeds");
      if (difference) {
        expect_equal(render(*difference), std::string{"[]"},
                     "wide duplicate canonicalizes last value at first position");
      }
      auto applied = apply_patch(
          duplicate,
          R"([{"op":"test","path":"/k7","value":99},)"
          R"({"op":"replace","path":"/k7","value":100}])");
      if (!applied) {
        fail("wide duplicate patch apply failed: " +
             describe(applied.error()));
      }
      if (applied) {
        const value root = applied->root();
        expect_equal(root.size(), std::size_t{19}, "wide duplicate member count");
        expect_equal(root["k7"].as_int64(), std::int64_t{100},
                     "wide duplicate replacement value");
      }
    }};

// @test patch.deep_path_and_stack_boundaries
[[maybe_unused]] static const registrar test_patch_deep_boundaries{
    "patch.deep_path_and_stack_boundaries", [] {
      const auto repeat = [](std::string_view unit, std::size_t count) {
        std::string out;
        out.reserve(unit.size() * count);
        for (std::size_t index = 0; index < count; ++index) {
          out += unit;
        }
        return out;
      };
      for (const std::size_t depth :
           {std::size_t{7}, std::size_t{8}, std::size_t{9},
            std::size_t{15}, std::size_t{16}, std::size_t{17},
            std::size_t{18}}) {
        reflect::engine::builder left_builder;
        std::uint32_t left_root = left_builder.make_int64(1);
        reflect::engine::builder right_builder;
        std::uint32_t right_root = right_builder.make_int64(2);
        for (std::size_t level = 0; level < depth; ++level) {
          left_root = left_builder.make_array({left_root});
          right_root = right_builder.make_array({right_root});
        }
        const document left = left_builder.finish(left_root);
        const document right = right_builder.finish(right_root);
        auto difference = diff(left, right);
        if (!difference) {
          fail("deep array diff failed: " +
               describe(difference.error()));
        }
        const value operations = difference->root();
        expect_equal(operations.size(), std::size_t{1});
        const std::string expected_path = repeat("/0", depth);
        expect_equal(operations[0]["path"].as_string(), expected_path,
                     "deep array diff path around inline boundaries");
        expect_equal(operations[0]["value"].as_int64(), std::int64_t{2});
        auto applied = apply_patch(left, *difference);
        check(applied.has_value(), "deep array diff applies");
        if (applied) {
          auto residual = diff(*applied, right);
          check(residual.has_value() && render(*residual) == "[]",
                "deep array roundtrip has no residual diff");
        }
        auto same = diff(left, left);
        check(same.has_value() && render(*same) == "[]",
              "deep array identity diff is empty");

        reflect::engine::builder equal_builder;
        std::uint32_t equal_root = equal_builder.make_double(1.0);
        for (std::size_t level = 0; level < depth; ++level) {
          equal_root = equal_builder.make_array({equal_root});
        }
        const document numerically_equal = equal_builder.finish(equal_root);
        auto equal_diff = diff(left, numerically_equal);
        check(equal_diff.has_value() && render(*equal_diff) == "[]",
              "deep numeric equality sees int as double");

        reflect::engine::builder object_left;
        reflect::engine::builder object_right;
        std::uint32_t object_left_root = object_left.make_int64(1);
        std::uint32_t object_right_root = object_right.make_int64(2);
        for (std::size_t level = 0; level < depth; ++level) {
          object_left_root =
              object_left.make_object({{"k~", object_left_root}});
          object_right_root =
              object_right.make_object({{"k~", object_right_root}});
        }
        const document object_left_doc = object_left.finish(object_left_root);
        const document object_right_doc =
            object_right.finish(object_right_root);
        auto object_diff = diff(object_left_doc, object_right_doc);
        check(object_diff.has_value(), "deep escaped object diff succeeds");
        if (object_diff) {
          const value object_operations = object_diff->root();
          expect_equal(object_operations.size(), std::size_t{1});
          expect_equal(object_operations[0]["path"].as_string(),
                       repeat("/k~0", depth),
                       "deep escaped object path");
          auto applied_object =
              apply_patch(object_left_doc, *object_diff);
          check(applied_object.has_value(), "deep escaped object applies");
          if (applied_object) {
            auto residual = diff(*applied_object, object_right_doc);
            check(residual.has_value() && render(*residual) == "[]",
                  "deep escaped object roundtrip");
          }
        }
      }

      constexpr std::size_t branch_depth = 18;
      reflect::engine::builder branch_left;
      reflect::engine::builder branch_right;
      std::uint32_t branch_left_leaf = branch_left.make_int64(1);
      branch_left_leaf = branch_left.make_array({branch_left_leaf,
                                                 branch_left.make_int64(2)});
      std::uint32_t branch_right_leaf = branch_right.make_int64(1);
      branch_right_leaf = branch_right.make_array(
          {branch_right_leaf, branch_right.make_int64(3),
           branch_right.make_int64(4)});
      for (std::size_t level = 0; level < branch_depth; ++level) {
        branch_left_leaf = branch_left.make_array({branch_left_leaf});
        branch_right_leaf = branch_right.make_array({branch_right_leaf});
      }
      const document branch_left_doc = branch_left.finish(branch_left_leaf);
      const document branch_right_doc = branch_right.finish(branch_right_leaf);
      auto branch_diff = diff(branch_left_doc, branch_right_doc);
      check(branch_diff.has_value(), "deep branching diff succeeds");
      if (branch_diff) {
        const std::string base = repeat("/0", branch_depth);
        const value operations = branch_diff->root();
        expect_equal(operations.size(), std::size_t{2});
        expect_equal(operations[0]["op"].as_string(),
                     std::string_view{"replace"});
        expect_equal(operations[0]["path"].as_string(), base + "/1");
        expect_equal(operations[0]["value"].as_int64(), std::int64_t{3});
        expect_equal(operations[1]["op"].as_string(),
                     std::string_view{"add"});
        expect_equal(operations[1]["path"].as_string(), base + "/-");
        expect_equal(operations[1]["value"].as_int64(), std::int64_t{4});
        auto applied_branch = apply_patch(branch_left_doc, *branch_diff);
        check(applied_branch.has_value(), "deep branching diff applies");
        if (applied_branch) {
          auto residual = diff(*applied_branch, branch_right_doc);
          check(residual.has_value() && render(*residual) == "[]",
                "deep branching diff roundtrip");
        }
      }
    }};

// @test patch.deep_array_destruction_safety
[[maybe_unused]] static const registrar test_patch_deep_array_destruction{
    "patch.deep_array_destruction_safety", [] {
      constexpr std::size_t depth = 200000;
      reflect::engine::builder builder;
      const std::uint32_t root = make_deep_array_value(builder, depth, 1);
      const document deep_doc = builder.finish(root);

      auto identity = apply_patch(deep_doc, "[]");
      check(identity.has_value(), "deep array identity patch applies");
      if (identity) {
        expect_deep_array_at(identity->root(), depth, 1,
                             "deep array identity result");
        auto residual = diff(*identity, deep_doc);
        check(residual.has_value() && render(*residual) == "[]",
              "deep array identity diff is empty");
      }
      auto no_change = diff(deep_doc, deep_doc);
      check(no_change.has_value() && render(*no_change) == "[]",
            "deep array self diff is empty");
      auto failed = apply_patch(deep_doc, R"([{"op":"remove","path":""}])");
      check(!failed.has_value(), "deep array root removal rejected");
      if (!failed) {
        check(failed.error().code == error_code::invalid_pointer &&
                  std::string_view{failed.error().message} ==
                      "cannot remove document root" &&
                  std::string_view{failed.error().path}.empty() &&
                  failed.error().offset == 0 && failed.error().line == 0 &&
                  failed.error().column == 0,
              "deep array root removal error contract");
      }
    }};

// @test patch.deep_object_lifetime_safety
[[maybe_unused]] static const registrar test_patch_deep_object_lifetime{
    "patch.deep_object_lifetime_safety", [] {
      constexpr std::size_t depth = 65536;
      reflect::engine::builder builder;
      const std::uint32_t root = make_deep_object_value(builder, depth, 5);
      const document deep_doc = builder.finish(root);

      auto identity = apply_patch(deep_doc, "[]");
      check(identity.has_value(), "deep object identity patch applies");
      if (identity) {
        expect_deep_object_at(identity->root(), depth, "k", 5,
                              "deep object identity result");
        auto residual = diff(*identity, deep_doc);
        check(residual.has_value() && render(*residual) == "[]",
              "deep object identity diff is empty");
      }
      auto no_change = diff(deep_doc, deep_doc);
      check(no_change.has_value() && render(*no_change) == "[]",
            "deep object self diff is empty");
    }};

// @test patch.deep_node_copy_move_safety
[[maybe_unused]] static const registrar test_patch_deep_node_copy_move{
    "patch.deep_node_copy_move_safety", [] {
      constexpr std::size_t depth = 65536;
      {
        reflect::engine::builder patch_builder;
        const std::uint32_t deep =
            make_deep_array_value(patch_builder, depth, 2);
        const std::uint32_t operations = patch_builder.make_array({
            make_value_operation(patch_builder, "add", "/0", deep),
            make_value_operation(patch_builder, "replace", "/0", deep),
            make_value_operation(patch_builder, "add", "/-", deep),
            make_remove_operation(patch_builder, "/1"),
            make_from_operation(patch_builder, "move", "/0", "/-")});
        const document patch_doc = patch_builder.finish(operations);
        auto result = apply_patch(parse_ok("[7]"), patch_doc);
        check(result.has_value(), "deep array add/replace/move patch applies");
        if (result) {
          const value root = result->root();
          check(root.is_array() && root.size() == 2,
                "deep array copy/move result shape");
          if (root.is_array() && root.size() == 2) {
            expect_deep_array_at(root[std::size_t{0}], depth, 2,
                                 "deep array copy/move first element");
            expect_deep_array_at(root[std::size_t{1}], depth, 2,
                                 "deep array copy/move second element");
          }
        }
      }
      {
        reflect::engine::builder patch_builder;
        const std::uint32_t deep =
            make_deep_object_value(patch_builder, depth, 7);
        const std::uint32_t operations = patch_builder.make_array({
            make_value_operation(patch_builder, "add", "/a", deep),
            make_value_operation(patch_builder, "replace", "/a", deep),
            make_from_operation(patch_builder, "copy", "/a", "/b"),
            make_from_operation(patch_builder, "move", "/a", "/c"),
            make_value_operation(patch_builder, "add", "/d", deep),
            make_value_operation(patch_builder, "add", "/e", deep),
            make_remove_operation(patch_builder, "/e")});
        const document patch_doc = patch_builder.finish(operations);
        auto result =
            apply_patch(parse_ok(R"({"keep":true})"), patch_doc);
        check(result.has_value(),
              "deep object add/copy/move/remove patch applies");
        if (result) {
          const value root = result->root();
          check(root.is_object() && root.size() == 4,
                "deep object copy/move result shape");
          if (root.is_object() && root.size() == 4) {
            check(root["keep"].is_bool() && root["keep"].as_bool(),
                  "deep object copy/move keeps existing member");
            check(!root.find("a").has_value(),
                  "deep object move removes source member");
            check(!root.find("e").has_value(),
                  "deep object remove drops deep member");
            expect_deep_object_at(root["b"], depth, "k", 7,
                                  "deep object copy result");
            expect_deep_object_at(root["c"], depth, "k", 7,
                                  "deep object move result");
            expect_deep_object_at(root["d"], depth, "k", 7,
                                  "deep object add result");
          }
        }
      }
    }};

// @test patch.deep_root_and_error_cleanup_safety
[[maybe_unused]] static const registrar test_patch_deep_root_errors{
    "patch.deep_root_and_error_cleanup_safety", [] {
      constexpr std::size_t depth = 32768;
      {
        reflect::engine::builder patch_builder;
        const std::uint32_t deep =
            make_deep_array_value(patch_builder, depth, 4);
        const std::uint32_t operations = patch_builder.make_array({
            make_value_operation(patch_builder, "replace", "", deep)});
        const document patch_doc = patch_builder.finish(operations);
        auto replaced = apply_patch(parse_ok("0"), patch_doc);
        check(replaced.has_value(), "deep root replace applies");
        if (replaced) {
          expect_deep_array_at(replaced->root(), depth, 4,
                               "deep root replace result");
        }
      }
      {
        reflect::engine::builder patch_builder;
        const std::uint32_t deep =
            make_deep_object_value(patch_builder, depth, 5);
        const std::uint32_t operations = patch_builder.make_array({
            make_value_operation(patch_builder, "add", "", deep)});
        const document patch_doc = patch_builder.finish(operations);
        auto added = apply_patch(parse_ok("true"), patch_doc);
        check(added.has_value(), "deep root add applies");
        if (added) {
          expect_deep_object_at(added->root(), depth, "k", 5,
                                "deep root add result");
        }
      }
      {
        reflect::engine::builder target_builder;
        const std::uint32_t target_value =
            make_deep_object_value(target_builder, depth, 6);
        const document deep_target = target_builder.finish(target_value);

        reflect::engine::builder patch_builder;
        const std::uint32_t patch_value =
            make_deep_object_value(patch_builder, depth, 6);
        const std::uint32_t operations = patch_builder.make_array({
            make_value_operation(patch_builder, "test", "", patch_value),
            make_value_operation(patch_builder, "replace", "/missing",
                                 patch_value)});
        const document deep_patch = patch_builder.finish(operations);

        auto missing = apply_patch(deep_target, deep_patch);
        expect_apply_result_failure(missing, error_code::missing_key,
                                    "/missing", "missing key 'missing'",
                                    "deep replace missing key");
        auto mismatch = apply_patch(parse_ok("0"), deep_patch);
        expect_apply_result_failure(
            mismatch, error_code::conflict, "",
            "test failed: values are not equal", "deep test mismatch");
      }
      {
        reflect::engine::builder target_builder;
        const std::uint32_t deep =
            make_deep_array_value(target_builder, depth, 8);
        const std::uint32_t target_root = target_builder.make_object({
            {"a", deep}, {"b", target_builder.make_int64(0)}});
        const document deep_target = target_builder.finish(target_root);

        auto copy_failed = apply_patch(
            deep_target,
            R"([{"op":"copy","from":"/a","path":"/b/x"}])");
        expect_apply_result_failure(
            copy_failed, error_code::type_mismatch, "/b/x",
            "pointer step into scalar value", "deep copy failure cleanup");
        auto move_failed = apply_patch(
            deep_target,
            R"([{"op":"move","from":"/a","path":"/b/x"}])");
        expect_apply_result_failure(
            move_failed, error_code::type_mismatch, "/b/x",
            "pointer step into scalar value", "deep move failure cleanup");
      }
    }};

// @test patch.diff.large_unchanged_subtrees_and_escaped_paths
[[maybe_unused]] static const registrar test_patch_diff_large_unchanged{
    "patch.diff.large_unchanged_subtrees_and_escaped_paths", [] {
      constexpr std::size_t item_count = 1024;
      std::string left;
      left.reserve(item_count * 64);
      left += R"({"items":[)";
      for (std::size_t index = 0; index < item_count; ++index) {
        if (index != 0) {
          left.push_back(',');
        }
        left += R"({"id":)";
        left += std::to_string(index);
        left += R"(,"name":"item-)" + std::to_string(index) +
                R"(","nested":{"a/b":"x~y","value":)" +
                std::to_string(index * 2) + R"(},"tags":["a","b"]})";
      }
      left += R"(]})";
      const document left_document = parse_ok(left);
      expect_equal(render(diff_ok(left, left)), std::string{"[]"},
                   "large equal document diff is empty");

      reflect::engine::builder right_builder;
      const std::uint32_t right_root = [&] {
        reflect::engine::builder& builder = right_builder;
        const std::uint32_t items = [&] {
          std::vector<std::uint32_t> entries;
          entries.reserve(item_count);
          for (std::size_t index = 0; index < item_count; ++index) {
            const std::uint32_t id = builder.make_int64(
                static_cast<std::int64_t>(index));
            const std::uint32_t name = builder.make_string(
                "item-" + std::to_string(index));
            const std::uint32_t key_a = builder.make_string(
                index + 1 == item_count / 2 ? "changed" : "x~y");
            const std::uint32_t nested_value = builder.make_int64(
                static_cast<std::int64_t>(index * 2));
            const std::uint32_t nested = builder.make_object(
                {{"a/b", key_a}, {"value", nested_value}});
            const std::uint32_t tag_a = builder.make_string("a");
            const std::uint32_t tag_b = builder.make_string("b");
            const std::uint32_t tags =
                builder.make_array({tag_a, tag_b});
            entries.push_back(builder.make_object(
                {{"id", id}, {"name", name}, {"nested", nested},
                 {"tags", tags}}));
          }
          return builder.make_array_from(entries.data(), entries.size());
        }();
        return builder.make_object({{"items", items}});
      }();
      const document right_document = right_builder.finish(right_root);

      auto difference = diff(left_document, right_document);
      check(difference.has_value(), "large unchanged subtree diff succeeds");
      if (difference) {
        const std::string escaped =
            "/items/" + std::to_string(item_count / 2 - 1) + "/nested/a~1b";
        expect_equal(
            render(*difference),
            "[{\"op\":\"replace\",\"path\":\"" + escaped +
                "\",\"value\":\"changed\"}]",
            "only the changed escaped leaf emits an operation");
        auto applied = apply_patch(left_document, *difference);
        check(applied.has_value(), "large escaped diff applies");
        if (applied) {
          auto residual = diff(*applied, right_document);
          check(residual.has_value() && render(*residual) == "[]",
                "large escaped diff round-trip is empty");
        }
      }

      const document duplicate_document = parse_ok(
          R"({"keep":1,"dup":1,"dup":2,"tail":[1,2,3]})");
      auto duplicate_diff =
          diff(duplicate_document, parse_ok(R"({"keep":1,"dup":9,"tail":[1,2,3]})"));
      check(duplicate_diff.has_value(), "duplicate key diff succeeds");
      if (duplicate_diff) {
        expect_equal(
            render(*duplicate_diff),
            std::string{
                "[{\"op\":\"replace\",\"path\":\"/dup\",\"value\":9}]"},
            "duplicate key last value emits one replace");
        auto applied = apply_patch(duplicate_document, *duplicate_diff);
        check(applied.has_value(), "duplicate key diff applies");
        if (applied) {
          auto residual =
              diff(*applied, parse_ok(R"({"keep":1,"dup":9,"tail":[1,2,3]})"));
          check(residual.has_value() && render(*residual) == "[]",
                "duplicate key diff round-trip is empty");
        }
      }
    }};

// @test patch.diff.object_key_thresholds_and_fallbacks
[[maybe_unused]] static const registrar test_patch_diff_key_thresholds{
    "patch.diff.object_key_thresholds_and_fallbacks", [] {
      const auto make_object = [](std::size_t count, int value_offset,
                                  bool duplicate) {
        std::string out{"{"};
        for (std::size_t i = 0; i < count; ++i) {
          if (i != 0) {
            out.push_back(',');
          }
          out += "\"k";
          out += (i < 10 ? "0" : "");
          out += std::to_string(i);
          out += "\":";
          out += std::to_string(static_cast<int>(i) + value_offset);
        }
        if (duplicate) {
          out += ",\"k00\":";
          out += std::to_string(99 + value_offset);
        }
        out.push_back('}');
        return out;
      };
      for (const std::size_t count : {std::size_t{1}, std::size_t{7},
                                      std::size_t{15}, std::size_t{16},
                                      std::size_t{17}, std::size_t{24}}) {
        const std::string left = make_object(count, 0, false);
        const std::string right = make_object(count, 1, false);
        const document left_doc = parse_ok(left);
        const document right_doc = parse_ok(right);
        auto difference = diff(left_doc, right_doc);
        check(difference.has_value(), "threshold diff succeeds");
        if (!difference) {
          continue;
        }
        check_eq(difference->root().size(), count);
        for (std::size_t i = 0; i < count; ++i) {
          const value op = difference->root()[i];
          check_eq(op["op"].as_string(), std::string_view{"replace"});
          std::string path{"/k"};
          if (i < 10) {
            path.push_back('0');
          }
          path += std::to_string(i);
          check_eq(op["path"].as_string(), path);
          check_eq(op["value"].as_int64(),
                   static_cast<std::int64_t>(i) + 1);
        }
        auto applied = apply_patch(left_doc, *difference);
        check(applied.has_value(), "threshold diff applies");
        if (applied) {
          auto residual = diff(*applied, right_doc);
          check(residual.has_value() && render(*residual) == "[]",
                "threshold diff roundtrip");
        }
        auto same = diff(left_doc, left_doc);
        check(same.has_value() && render(*same) == "[]",
              "threshold self diff empty");
      }

      const document duplicate_left =
          parse_ok(make_object(16, 0, true));
      const document duplicate_right = parse_ok(
          R"({"k00":99,"k01":1,"k02":2,"k03":3,"k04":4,"k05":5,"k06":6,"k07":7,"k08":8,"k09":9,"k10":10,"k11":11,"k12":12,"k13":13,"k14":14,"k15":15})");
      auto duplicate_diff = diff(duplicate_left, duplicate_right);
      check(duplicate_diff.has_value() &&
                render(*duplicate_diff) == "[]",
            "last-wins duplicate threshold diff is empty");
      const document wide_left = parse_ok(make_object(17, 0, true));
      const document wide_right = parse_ok(make_object(17, 2, false));
      auto wide_diff = diff(wide_left, wide_right);
      check(wide_diff.has_value(), "wide duplicate diff succeeds");
      if (wide_diff) {
        auto applied = apply_patch(wide_left, *wide_diff);
        check(applied.has_value(), "wide duplicate diff applies");
        if (applied) {
          auto residual = diff(*applied, wide_right);
          check(residual.has_value() && render(*residual) == "[]",
                "wide duplicate diff roundtrip");
        }
      }

      const document order_left =
          parse_ok(R"({"a":1,"b":2,"c":3,"d":4})");
      const document order_right =
          parse_ok(R"({"d":40,"c":30,"b":20,"a":10})");
      auto order_diff = diff(order_left, order_right);
      check(order_diff.has_value(), "reordered keys diff succeeds");
      if (order_diff) {
        check(render(*order_diff) ==
                  std::string{
                      "[{\"op\":\"replace\",\"path\":\"/a\",\"value\":10},"
                      "{\"op\":\"replace\",\"path\":\"/b\",\"value\":20},"
                      "{\"op\":\"replace\",\"path\":\"/c\",\"value\":30},"
                      "{\"op\":\"replace\",\"path\":\"/d\",\"value\":40}]"},
              "reordered keys emit left order");
      }

      const document escaped_left =
          parse_ok(R"({"a/b":{"c~d":1},"plain":2})");
      const document escaped_right =
          parse_ok(R"({"a/b":{"c~d":3},"plain":2})");
      auto escaped_diff = diff(escaped_left, escaped_right);
      check(escaped_diff.has_value() &&
                render(*escaped_diff) ==
                    "[{\"op\":\"replace\",\"path\":\"/a~1b/c~0d\","
                    "\"value\":3}]",
            "escaped nested key diff path");

      const document mixed_left =
          parse_ok(R"({"a":1,"b":{"x":1},"c":[1,2],"d":null})");
      const document mixed_right =
          parse_ok(R"({"a":1.0,"b":[9],"c":{"y":2},"d":false,"e":5})");
      auto mixed_diff = diff(mixed_left, mixed_right);
      check(mixed_diff.has_value(), "mixed kind diff succeeds");
      if (mixed_diff) {
        auto applied = apply_patch(mixed_left, *mixed_diff);
        check(applied.has_value(), "mixed kind diff applies");
        if (applied) {
          auto residual = diff(*applied, mixed_right);
          check(residual.has_value() && render(*residual) == "[]",
                "mixed kind diff roundtrip");
        }
      }
    }};

// @test patch.apply.pointer_reuse_and_operation_members
[[maybe_unused]] static const registrar test_patch_pointer_reuse_members{
    "patch.apply.pointer_reuse_and_operation_members", [] {
      expect_apply_render(
          R"({"long-member-name":1,"target/key~long":2,"arr":[0,1]})",
          R"([{"op":"test","path":"/long-member-name","value":1},)"
          R"({"op":"replace","path":"/long-member-name","value":10},)"
          R"({"op":"test","path":"/target~1key~0long","value":2},)"
          R"({"op":"copy","from":"/long-member-name",)"
          R"("path":"/target~1key~0long"},)"
          R"({"op":"move","from":"/long-member-name","path":"/arr/1"}])",
          R"({"target/key~long":10,"arr":[0,10,1]})",
          "long pointer tokens reused across operations");
      expect_apply_render(
          R"({"a":1,"b":2})",
          R"([{"op":"replace","path":"/a","path":"/b",)"
          R"("value":1,"value":9}])",
          R"({"a":1,"b":9})",
          "last duplicate operation members win");
      auto failed_from = apply_patch(
          R"({"a":1})",
          R"([{"op":"test","path":"/a","value":1},)"
          R"({"op":"copy","from":"/bad~2escape","path":"/b"}])");
      expect_apply_result_failure(
          failed_from, error_code::invalid_pointer, "/bad~2escape",
          "invalid pointer escape",
          "reused pointer reports invalid from escape");
      auto failed_missing = apply_patch(
          R"({"a":1})",
          R"([{"op":"test","path":"/a","value":1},)"
          R"({"op":"replace","value":9}])");
      expect_apply_result_failure(failed_missing, error_code::missing_key,
                                  "/1", "missing path",
                                  "operation index after prior operation");
    }};

// @test patch.apply.move_copy_ownership
[[maybe_unused]] static const registrar test_patch_move_copy_ownership{
    "patch.apply.move_copy_ownership", [] {
      expect_apply_render(
          R"({"src":{"nested":[1,2,3],)"
          R"("text":"long-string-value-for-ownership"},)"
          R"("dst":[{"marker":true}]})",
          R"([{"op":"copy","from":"/src","path":"/dst/-"},)"
          R"({"op":"move","from":"/src/nested","path":"/dst/0"},)"
          R"({"op":"replace","path":"/src/text","value":"changed"},)"
          R"({"op":"test","path":"/dst/2/text",)"
          R"("value":"long-string-value-for-ownership"},)"
          R"({"op":"test","path":"/dst/0/2","value":3},)"
          R"({"op":"test","path":"/dst/1/marker","value":true}])",
          R"({"src":{"text":"changed"},)"
          R"("dst":[[1,2,3],{"marker":true},)"
          R"({"nested":[1,2,3],)"
          R"("text":"long-string-value-for-ownership"}]})",
          "copy stays isolated and move inserts nested container");
    }};

// @test patch.diff.long_paths_and_ranges
[[maybe_unused]] static const registrar test_patch_diff_long_paths{
    "patch.diff.long_paths_and_ranges", [] {
      const std::string_view left_text =
          R"({"long-key-alpha":1,"long-key-beta":[1,2],)"
          R"("deep":{"long-path-key":"old"}})";
      const std::string_view right_text =
          R"({"long-key-alpha":2,"long-key-gamma":4,)"
          R"("long-key-beta":[1,3,4],)"
          R"("deep":{"long-path-key":"new"},"extra~key":true})";
      const std::string expected =
          "[{\"op\":\"replace\",\"path\":\"/long-key-alpha\","
          "\"value\":2},"
          "{\"op\":\"replace\",\"path\":\"/long-key-beta/1\","
          "\"value\":3},"
          "{\"op\":\"add\",\"path\":\"/long-key-beta/-\","
          "\"value\":4},"
          "{\"op\":\"replace\",\"path\":\"/deep/long-path-key\","
          "\"value\":\"new\"},"
          "{\"op\":\"add\",\"path\":\"/long-key-gamma\","
          "\"value\":4},"
          "{\"op\":\"add\",\"path\":\"/extra~0key\","
          "\"value\":true}]";
      const document patch_document = diff_ok(left_text, right_text);
      expect_equal(render(patch_document), expected,
                   "long path diff output");
      const document again = diff_ok(left_text, right_text);
      expect_equal(render(again), expected, "long path diff deterministic");
      auto applied = apply_patch(parse_ok(left_text), patch_document);
      check(applied.has_value(), "long path diff applies");
      if (applied) {
        auto residual = diff(*applied, parse_ok(right_text));
        check(residual.has_value() && render(*residual) == "[]",
              "long path diff roundtrip is semantically empty");
      }
    }};

// @test patch.diff.value_duplicate_canonicalization
[[maybe_unused]] static const registrar test_patch_diff_value_duplicates{
    "patch.diff.value_duplicate_canonicalization", [] {
      reflect::engine::builder left_builder;
      const std::uint32_t left_first = left_builder.make_int64(1);
      const std::uint32_t left_nested_first =
          left_builder.make_int64(1);
      const std::uint32_t left_nested_last =
          left_builder.make_int64(2);
      const std::uint32_t left_nested_old = left_builder.make_object(
          {{"k", left_nested_first}, {"k", left_nested_last}});
      const std::uint32_t left_nested_update =
          left_builder.make_int64(9);
      const std::uint32_t left_nested_new = left_builder.make_object(
          {{"k", left_nested_update}});
      const document left = left_builder.finish(left_builder.make_object(
          {{"a", left_first},
           {"b", left_nested_old},
           {"a", left_nested_new}}));

      reflect::engine::builder right_builder;
      const std::uint32_t right_nested_update =
          right_builder.make_int64(9);
      const std::uint32_t right_nested_new = right_builder.make_object(
          {{"k", right_nested_update}});
      const std::uint32_t right_b_nested = right_builder.make_int64(3);
      const std::uint32_t right_b = right_builder.make_object(
          {{"k", right_b_nested}});
      const document right = right_builder.finish(
          right_builder.make_object({{"b", right_b}, {"a", right_nested_new}}));

      auto difference = diff(left, right);
      check(difference.has_value(), "duplicate nested diff succeeds");
      if (difference) {
        expect_equal(
            render(*difference),
            std::string{
                "[{\"op\":\"replace\",\"path\":\"/b/k\",\"value\":3}]"},
            "duplicate nested diff canonicalizes last values");
        auto applied = apply_patch(left, parse_ok(render(*difference)));
        check(applied.has_value(), "duplicate nested diff applies");
        if (applied) {
          auto residual = diff(*applied, right);
          check(residual.has_value() && render(*residual) == "[]",
                "duplicate nested diff roundtrip is empty");
        }
      }

      reflect::engine::builder duplicate_builder;
      const std::uint32_t duplicate_first =
          duplicate_builder.make_int64(1);
      const std::uint32_t duplicate_last =
          duplicate_builder.make_int64(2);
      const document duplicate_doc = duplicate_builder.finish(
          duplicate_builder.make_object(
              {{"x", duplicate_first}, {"x", duplicate_last}}));
      auto same = diff(duplicate_doc, parse_ok(R"({"x":2})"));
      check(same.has_value(), "duplicate equivalent diff succeeds");
      if (same) {
        expect_equal(render(*same), std::string{"[]"},
                     "duplicate key last value matches single key");
      }
    }};

// @test patch.diff.value_add_duplicate_emission_and_order
[[maybe_unused]] static const registrar test_patch_diff_value_emission{
    "patch.diff.value_add_duplicate_emission_and_order", [] {
      const document left = parse_ok(R"({"z":1})");
      reflect::engine::builder right_builder;
      const std::uint32_t z = right_builder.make_int64(2);
      const std::uint32_t x_first = right_builder.make_int64(1);
      const std::uint32_t y = right_builder.make_int64(2);
      const std::uint32_t x_last = right_builder.make_int64(3);
      const std::uint32_t object = right_builder.make_object(
          {{"x", x_first}, {"y", y}, {"x", x_last}});
      const std::uint32_t d_first = right_builder.make_int64(1);
      const std::uint32_t d_last = right_builder.make_int64(2);
      const std::uint32_t array_entry = right_builder.make_object(
          {{"d", d_first}, {"d", d_last}});
      const std::uint32_t array =
          right_builder.make_array({array_entry});
      const document right = right_builder.finish(right_builder.make_object(
          {{"z", z}, {"o", object}, {"a", array}}));

      auto difference = diff(left, right);
      check(difference.has_value(), "duplicate value emission diff succeeds");
      if (difference) {
        expect_equal(
            render(*difference),
            std::string{
                "[{\"op\":\"replace\",\"path\":\"/z\",\"value\":2},"
                "{\"op\":\"add\",\"path\":\"/o\","
                "\"value\":{\"x\":3,\"y\":2}},"
                "{\"op\":\"add\",\"path\":\"/a\","
                "\"value\":[{\"d\":2}]}]"},
            "added values canonicalize duplicates and preserve order");
        auto applied = apply_patch(left, *difference);
        check(applied.has_value(), "duplicate value diff applies");
        if (applied) {
          auto residual = diff(*applied, right);
          check(residual.has_value() && render(*residual) == "[]",
                "duplicate value diff roundtrip is empty");
        }
      }
    }};

// @test patch.apply.direct_nested_container_edits
[[maybe_unused]] static const registrar test_patch_apply_direct_nested{
    "patch.apply.direct_nested_container_edits", [] {
      expect_apply_render(
          R"({"outer":[[1,2],[3,4]],"obj":{"a":1,"b":2},)"
          R"("items":[{"k":1},{"k":2}]})",
          R"([{"op":"add","path":"/outer/0/0","value":0},)"
          R"({"op":"add","path":"/outer/1/-","value":5},)"
          R"({"op":"replace","path":"/outer/0/1","value":9},)"
          R"({"op":"remove","path":"/outer/1/0"},)"
          R"({"op":"add","path":"/obj/c","value":3},)"
          R"({"op":"replace","path":"/obj/a","value":10},)"
          R"({"op":"remove","path":"/obj/b"},)"
          R"({"op":"replace","path":"/items/1/k","value":20},)"
          R"({"op":"add","path":"/items/0/n","value":true},)"
          R"({"op":"add","path":"/extra","value":[]}])",
          R"({"outer":[[0,9,2],[4,5]],"obj":{"a":10,"c":3},)"
          R"("items":[{"k":1,"n":true},{"k":20}],"extra":[]})",
          "nested array and object edits propagate directly");
      expect_apply_render(
          R"({"outer":[[1,2],[3,4]]})",
          R"([{"op":"copy","from":"/outer/0","path":"/outer/1/0"},)"
          R"({"op":"replace","path":"/outer/0/0","value":9},)"
          R"({"op":"replace","path":"/outer/1/0/1","value":8}])",
          R"({"outer":[[9,2],[[1,8],3,4]]})",
          "nested copy snapshot stays isolated");
    }};

// @test patch.apply.direct_shared_nodes_and_copy_isolation
[[maybe_unused]] static const registrar test_patch_apply_direct_shared{
    "patch.apply.direct_shared_nodes_and_copy_isolation", [] {
      {
        reflect::engine::builder builder;
        const std::uint32_t number = builder.make_int64(1);
        const std::uint32_t shared =
            builder.make_object({{"n", number}});
        const std::uint32_t shared_array =
            builder.make_array({shared, shared});
        const std::uint32_t root = builder.make_object(
            {{"a", shared}, {"arr", shared_array}, {"alias", shared}});
        const document target = builder.finish(root);
        auto applied = apply_patch(
            target,
            R"([{"op":"replace","path":"/a/n","value":2},)"
            R"({"op":"copy","from":"/a","path":"/arr/1"},)"
            R"({"op":"replace","path":"/arr/0/n","value":3},)"
            R"({"op":"move","from":"/alias","path":"/arr/-"},)"
            R"({"op":"test","path":"/arr/1/n","value":2}])");
        check(applied.has_value(),
              "shared low-level nodes apply without aliasing");
        if (applied) {
          expect_equal(
              render(*applied),
              std::string{
                  R"({"a":{"n":2},"arr":[{"n":3},{"n":2},{"n":1},{"n":1}]})"},
              "shared node occurrences stay independent");
        }
      }
      {
        expect_apply_render(
            R"({"src":{"keep":[{"x":"same"}],"k":{"inner":[1]}}})",
            R"([{"op":"copy","from":"/src","path":"/dst"},)"
            R"({"op":"replace","path":"/src/keep/0/x","value":"changed"},)"
            R"({"op":"add","path":"/src/k/inner/-","value":2},)"
            R"({"op":"replace","path":"/dst/k/inner/0","value":9},)"
            R"({"op":"remove","path":"/dst/keep/0"}])",
            R"({"src":{"keep":[{"x":"changed"}],"k":{"inner":[1,2]}},)"
            R"("dst":{"keep":[],"k":{"inner":[9]}}})",
            "copied containers and strings stay independent");
      }
      {
        reflect::engine::builder builder;
        const std::uint32_t first = builder.make_int64(1);
        const std::uint32_t middle = builder.make_int64(2);
        const std::uint32_t last = builder.make_int64(3);
        const std::uint32_t root = builder.make_object(
            {{"a", first}, {"b", middle}, {"a", last}});
        const document target = builder.finish(root);
        auto applied = apply_patch(
            target,
            R"([{"op":"copy","from":"/a","path":"/c"},)"
            R"({"op":"test","path":"/a","value":3},)"
            R"({"op":"replace","path":"/b","value":4}])");
        check(applied.has_value(),
              "duplicate low-level target canonicalizes before copy");
        if (applied) {
          expect_equal(render(*applied),
                       std::string{R"({"a":3,"b":4,"c":3})"},
                       "canonical duplicate order and values");
        }
      }
    }};

// @test patch.apply.direct_deep_mutation_safety
[[maybe_unused]] static const registrar test_patch_apply_direct_deep{
    "patch.apply.direct_deep_mutation_safety", [] {
      constexpr std::size_t object_depth = 512;
      {
        reflect::engine::builder builder;
        const std::uint32_t root =
            make_deep_object_value(builder, object_depth, 5);
        const document deep_doc = builder.finish(root);
        std::string leaf_path;
        std::string inner_path;
        for (std::size_t level = 0; level < object_depth; ++level) {
          leaf_path += "/k";
          if (level + 1 < object_depth) {
            inner_path += "/k";
          }
        }
        std::string copy_leaf_path = "/copy";
        std::string copy_extra_path = "/copy";
        for (std::size_t level = 0; level + 1 < object_depth; ++level) {
          copy_leaf_path += "/k";
        }
        for (std::size_t level = 0; level + 2 < object_depth; ++level) {
          copy_extra_path += "/k";
        }
        copy_extra_path += "/extra";
        std::string patch_text = "[{\"op\":\"replace\",\"path\":\"";
        patch_text += leaf_path;
        patch_text += "\",\"value\":7},{\"op\":\"add\",\"path\":\"";
        patch_text += inner_path;
        patch_text += "/extra\",\"value\":true},{\"op\":\"copy\","
                      "\"from\":\"/k\",\"path\":\"/copy\"},"
                      "{\"op\":\"replace\",\"path\":\"";
        patch_text += copy_leaf_path;
        patch_text += "\",\"value\":9},{\"op\":\"remove\",\"path\":\"";
        patch_text += copy_extra_path;
        patch_text += "\"},{\"op\":\"test\",\"path\":\"";
        patch_text += leaf_path;
        patch_text += "\",\"value\":7},{\"op\":\"test\",\"path\":\"";
        patch_text += copy_leaf_path;
        patch_text += "\",\"value\":9},{\"op\":\"test\",\"path\":\"";
        patch_text += inner_path;
        patch_text += "/extra\",\"value\":true}]";
        auto applied = apply_patch(deep_doc, patch_text);
        check(applied.has_value(), "deep object direct mutation applies");
        if (applied) {
          const value applied_root = applied->root();
          check(applied_root.is_object() && applied_root.size() == 2 &&
                    applied_root.key_at(0) == "k" &&
                    applied_root.key_at(1) == "copy",
                "deep object direct mutation root shape");
        }
      }
      constexpr std::size_t array_depth = 256;
      {
        reflect::engine::builder builder;
        const std::uint32_t root =
            make_deep_array_value(builder, array_depth, 3);
        const document deep_doc = builder.finish(root);
        std::string inner_path;
        for (std::size_t level = 1; level < array_depth; ++level) {
          inner_path += "/0";
        }
        const std::string leaf_after_add = inner_path + "/0";
        const std::string old_leaf = inner_path + "/1";
        std::string restored_leaf;
        for (std::size_t level = 0; level < array_depth; ++level) {
          restored_leaf += "/0";
        }
        std::string patch_text = "[{\"op\":\"add\",\"path\":\"";
        patch_text += inner_path;
        patch_text += "/0\",\"value\":9},{\"op\":\"test\",\"path\":\"";
        patch_text += leaf_after_add;
        patch_text += "\",\"value\":9},{\"op\":\"test\",\"path\":\"";
        patch_text += old_leaf;
        patch_text += "\",\"value\":3},{\"op\":\"remove\",\"path\":\"";
        patch_text += leaf_after_add;
        patch_text += "\"},{\"op\":\"test\",\"path\":\"";
        patch_text += restored_leaf;
        patch_text += "\",\"value\":3}]";
        auto applied = apply_patch(deep_doc, patch_text);
        check(applied.has_value(), "deep array direct mutation applies");
        if (applied) {
          expect_deep_array_at(applied->root(), array_depth, 3,
                               "deep array direct insert/remove result");
        }
      }
    }};

// @test patch.apply.direct_error_contract
[[maybe_unused]] static const registrar test_patch_apply_direct_errors{
    "patch.apply.direct_error_contract", [] {
      const document target = parse_ok(R"({"a":[1,2],"o":{"x":1}})");
      auto failed_range = apply_patch(
          target,
          R"([{"op":"add","path":"/a/1","value":9},)"
          R"({"op":"remove","path":"/o/x"},)"
          R"({"op":"replace","path":"/a/5","value":0}])");
      expect_apply_result_failure(
          failed_range, error_code::out_of_range, "/a/5",
          "array index out of range",
          "direct rebuild state reports array bounds");
      expect_equal(render(target),
                   std::string{R"({"a":[1,2],"o":{"x":1}})"},
                   "failed direct patch leaves target untouched");
      auto failed_test = apply_patch(
          target, R"([{"op":"test","path":"/a","value":[1,3]}])");
      expect_apply_result_failure(
          failed_test, error_code::conflict, "/a",
          "test failed: values are not equal",
          "direct deep test mismatch");
      auto failed_move = apply_patch(
          target, R"([{"op":"move","from":"/o","path":"/o/x"}])");
      expect_apply_result_failure(
          failed_move, error_code::conflict, "/o/x",
          "move destination is inside source",
          "direct move into descendant rejected");
      auto failed_scalar = apply_patch(
          parse_ok("0"), R"([{"op":"add","path":"/a","value":1}])");
      expect_apply_result_failure(
          failed_scalar, error_code::type_mismatch, "/a",
          "pointer step into scalar value",
          "direct add into scalar rejected");
      auto failed_index = apply_patch(
          parse_ok(R"({"a":[1]})"),
          R"([{"op":"add","path":"/a/01","value":2}])");
      expect_apply_result_failure(
          failed_index, error_code::invalid_pointer, "/a/01",
          "invalid array index in pointer",
          "direct array index rejects leading zero");
      auto failed_append = apply_patch(
          parse_ok(R"({"a":[1]})"),
          R"([{"op":"add","path":"/a/2","value":2}])");
      expect_apply_result_failure(
          failed_append, error_code::out_of_range, "/a/2",
          "array index out of range",
          "direct array add rejects index past size");
    }};

// @test patch.apply.repeated_array_edits_reuse
[[maybe_unused]] static const registrar test_patch_apply_repeated_array_edits{
    "patch.apply.repeated_array_edits_reuse", [] {
      constexpr std::size_t element_count = 512;
      std::string target_text = "[";
      std::vector<std::int64_t> expected;
      expected.reserve(element_count);
      for (std::size_t index = 0; index < element_count; ++index) {
        if (index != 0) {
          target_text.push_back(',');
        }
        target_text += std::to_string(index);
        expected.push_back(static_cast<std::int64_t>(index));
      }
      target_text.push_back(']');

      std::string patch_text = "[";
      std::size_t operation_count = 0;
      std::size_t value_operations = 0;
      const auto append_operation = [&](std::string_view operation) {
        if (operation_count != 0) {
          patch_text.push_back(',');
        }
        patch_text += operation;
        ++operation_count;
      };
      const auto render_expected = [&]() {
        std::string text = "[";
        for (std::size_t index = 0; index < expected.size(); ++index) {
          if (index != 0) {
            text.push_back(',');
          }
          text += std::to_string(expected[index]);
        }
        text.push_back(']');
        return text;
      };

      constexpr std::size_t replace_count = 128;
      for (std::size_t index = 0; index < replace_count; ++index) {
        const std::size_t position = (index * 37U) % expected.size();
        const std::int64_t value = 1000 + static_cast<std::int64_t>(index);
        expected[position] = value;
        append_operation("{\"op\":\"replace\",\"path\":\"/" +
                         std::to_string(position) + "\",\"value\":" +
                         std::to_string(value) + "}");
        ++value_operations;
      }
      append_operation("{\"op\":\"test\",\"path\":\"\",\"value\":" +
                       render_expected() + "}");

      constexpr std::size_t remove_count = 64;
      for (std::size_t index = 0; index < remove_count; ++index) {
        const std::size_t position = (index * 7U) % expected.size();
        expected.erase(expected.begin() +
                       static_cast<std::ptrdiff_t>(position));
        append_operation("{\"op\":\"remove\",\"path\":\"/" +
                         std::to_string(position) + "\"}");
      }

      constexpr std::size_t insert_count = 64;
      for (std::size_t index = 0; index < insert_count; ++index) {
        const std::size_t position = (index * 11U) % (expected.size() + 1);
        const std::int64_t value = -1 - static_cast<std::int64_t>(index);
        expected.insert(
            expected.begin() + static_cast<std::ptrdiff_t>(position),
            value);
        append_operation("{\"op\":\"add\",\"path\":\"/" +
                         std::to_string(position) + "\",\"value\":" +
                         std::to_string(value) + "}");
        ++value_operations;
      }
      constexpr std::size_t append_count = 16;
      for (std::size_t index = 0; index < append_count; ++index) {
        const std::int64_t value = 5000 + static_cast<std::int64_t>(index);
        expected.push_back(value);
        append_operation("{\"op\":\"add\",\"path\":\"/-\",\"value\":" +
                         std::to_string(value) + "}");
        ++value_operations;
      }
      patch_text.push_back(']');

      const document target = parse_ok(target_text);
      auto applied = apply_patch(target, patch_text);
      check(applied.has_value(), "repeated array edits apply");
      if (applied) {
        expect_equal(render(*applied), render_expected(),
                     "repeated array edits result");
        expect_equal(applied->root().size(), expected.size(),
                     "repeated array edits root shape");
        check(applied->node_count() ==
                  target.node_count() + value_operations + 1,
              "repeated array edits append one final array node");
      }

      const document nested =
          parse_ok(R"({"a":[[1,2],[3,4]],"b":{"c":[5]}})");
      auto nested_applied = apply_patch(
          nested,
          R"([{"op":"add","path":"/a/0/-","value":9},)"
          R"({"op":"replace","path":"/a/0/0","value":8},)"
          R"({"op":"remove","path":"/a/1/1"},)"
          R"({"op":"replace","path":"/b/c/0","value":6},)"
          R"({"op":"test","path":"/a","value":[[8,2,9],[3]]},)"
          R"({"op":"copy","from":"/a/0","path":"/copy"},)"
          R"({"op":"replace","path":"/a/0/1","value":7},)"
          R"({"op":"move","from":"/b/c","path":"/moved"},)"
          R"({"op":"test","path":"/copy","value":[8,2,9]},)"
          R"({"op":"test","path":"/a","value":[[8,7,9],[3]]},)"
          "{\"op\":\"test\",\"path\":\"/moved\",\"value\":[6]}]");
      check(nested_applied.has_value(), "nested mutable array edits apply");
      if (nested_applied) {
        expect_equal(
            render(*nested_applied),
            std::string{
                R"({"a":[[8,7,9],[3]],"b":{},"copy":[8,2,9],"moved":[6]})"},
            "nested mutable array edits result");
      }

      const document atomic_target = parse_ok("[1,2,3]");
      auto failed = apply_patch(
          atomic_target,
          R"([{"op":"replace","path":"/0","value":9},)"
          R"({"op":"remove","path":"/5"}])");
      expect_apply_result_failure(
          failed, error_code::out_of_range, "/5",
          "array index out of range",
          "mutable array edit followed by error");
      expect_equal(render(atomic_target), std::string{"[1,2,3]"},
                   "failed mutable array patch leaves target untouched");
    }};

// @test patch.apply.repeated_object_edits_reuse
[[maybe_unused]] static const registrar test_patch_apply_repeated_object_edits{
    "patch.apply.repeated_object_edits_reuse", [] {
      constexpr std::size_t key_count = 256;
      constexpr std::size_t replace_keys = 64;
      std::string target_text = "{";
      std::vector<std::pair<std::string, std::int64_t>> expected;
      expected.reserve(key_count + replace_keys + 64);
      const auto append_member = [&](std::string_view key,
                                     std::int64_t value) {
        if (!expected.empty()) {
          target_text.push_back(',');
        }
        target_text.push_back('"');
        target_text += key;
        target_text += "\":";
        target_text += std::to_string(value);
        expected.emplace_back(std::string{key}, value);
      };
      for (std::size_t index = 0; index < key_count; ++index) {
        append_member("k" + std::to_string(index),
                      static_cast<std::int64_t>(index));
      }
      for (std::size_t index = 0; index < replace_keys; ++index) {
        append_member("r" + std::to_string(index),
                      static_cast<std::int64_t>(index) + 1000);
      }
      target_text.push_back('}');

      const auto find_expected = [&](std::string_view key) {
        for (std::size_t index = 0; index < expected.size(); ++index) {
          if (expected[index].first == key) {
            return index;
          }
        }
        fail("missing expected object key");
        return std::size_t{0};
      };
      const auto render_expected = [&]() {
        std::string text = "{";
        for (std::size_t index = 0; index < expected.size(); ++index) {
          if (index != 0) {
            text.push_back(',');
          }
          text.push_back('"');
          text += expected[index].first;
          text += "\":";
          text += std::to_string(expected[index].second);
        }
        text.push_back('}');
        return text;
      };

      std::string patch_text = "[";
      std::size_t operation_count = 0;
      std::size_t value_operations = 0;
      const auto append_operation = [&](std::string_view operation) {
        if (operation_count != 0) {
          patch_text.push_back(',');
        }
        patch_text += operation;
        ++operation_count;
      };

      for (std::size_t index = 0; index < 128; ++index) {
        const std::string key =
            "r" + std::to_string(index % replace_keys);
        const std::int64_t value = 2000 + static_cast<std::int64_t>(index);
        expected[find_expected(key)].second = value;
        append_operation("{\"op\":\"replace\",\"path\":\"/" + key +
                         "\",\"value\":" + std::to_string(value) + "}");
        ++value_operations;
      }
      {
        const std::int64_t value = 777;
        expected[find_expected("k200")].second = value;
        append_operation("{\"op\":\"add\",\"path\":\"/k200\","
                         "\"value\":" +
                         std::to_string(value) + "}");
        ++value_operations;
      }
      for (std::size_t index = 0; index < 64; ++index) {
        const std::string key = "k" + std::to_string(index);
        const std::size_t position = find_expected(key);
        expected.erase(expected.begin() +
                       static_cast<std::ptrdiff_t>(position));
        append_operation("{\"op\":\"remove\",\"path\":\"/" + key +
                         "\"}");
      }
      for (std::size_t index = 0; index < 64; ++index) {
        const std::string key = "a" + std::to_string(index);
        const std::int64_t value = 5000 + static_cast<std::int64_t>(index);
        expected.emplace_back(key, value);
        append_operation("{\"op\":\"add\",\"path\":\"/" + key +
                         "\",\"value\":" + std::to_string(value) + "}");
        ++value_operations;
      }
      append_operation("{\"op\":\"test\",\"path\":\"\",\"value\":" +
                       render_expected() + "}");
      patch_text.push_back(']');

      const document target = parse_ok(target_text);
      auto applied = apply_patch(target, patch_text);
      check(applied.has_value(), "repeated object edits apply");
      if (applied) {
        expect_equal(render(*applied), render_expected(),
                     "repeated object edits result");
        expect_equal(applied->root().size(), expected.size(),
                     "repeated object edits root shape");
        check(applied->node_count() ==
                  target.node_count() + value_operations + 1,
              "repeated object edits append one final object node");
      }

      const document nested = parse_ok(
          R"({"a":{"x":1,"y":2,"z":[1,2]},"b":{"k":3}})");
      auto nested_applied = apply_patch(
          nested,
          R"([{"op":"add","path":"/a/w","value":4},)"
          R"({"op":"remove","path":"/a/x"},)"
          R"({"op":"replace","path":"/a/y","value":9},)"
          R"({"op":"add","path":"/a/z/-","value":3},)"
          R"({"op":"remove","path":"/b/k"},)"
          R"({"op":"add","path":"/b/m","value":{"n":1}},)"
          R"({"op":"copy","from":"/a","path":"/copy"},)"
          R"({"op":"move","from":"/b","path":"/moved"}])");
      check(nested_applied.has_value(),
            "nested mutable object edits apply: " +
                (nested_applied ? std::string{}
                                : describe(nested_applied.error())));
      if (nested_applied) {
        expect_equal(
            render(*nested_applied),
            std::string{
                R"({"a":{"y":9,"z":[1,2,3],"w":4},"copy":{"y":9,"z":[1,2,3],"w":4},"moved":{"m":{"n":1}}})"},
            "nested mutable object edits result");
      }

      const document atomic_target = parse_ok(R"({"a":1})");
      auto failed = apply_patch(
          atomic_target,
          R"([{"op":"add","path":"/b","value":2},)"
          R"({"op":"remove","path":"/missing"}])");
      expect_apply_result_failure(
          failed, error_code::missing_key, "/missing",
          "missing key 'missing'",
          "mutable object edit followed by error");
      expect_equal(render(atomic_target), std::string{R"({"a":1})"},
                   "failed mutable object patch leaves target untouched");
    }};


// @test patch.apply.object_copy_snapshot_contracts
[[maybe_unused]] static const registrar test_patch_object_copy_snapshot_contracts{
    "patch.apply.object_copy_snapshot_contracts", [] {
      const document simple = parse_ok(R"({"o":{"x":1,"y":2,"arr":[3,4]}})");
      auto simple_applied = apply_patch(
          simple,
          R"([{"op":"copy","from":"/o","path":"/copy"},)"
          R"({"op":"add","path":"/o/z","value":9},)"
          R"({"op":"remove","path":"/o/arr/0"}])");
      check(simple_applied.has_value(),
            "copied mutable object applies: " +
                (simple_applied ? std::string{}
                                : describe(simple_applied.error())));
      if (simple_applied) {
        expect_equal(
            render(*simple_applied),
            std::string{
                R"({"o":{"x":1,"y":2,"arr":[4],"z":9},"copy":{"x":1,"y":2,"arr":[3,4]}})"},
            "copy snapshots mutable object before later source edits");
      }

      const document nested = parse_ok(
          R"({"o":{"x":1,"y":2,"arr":[3,4]},"p":{"k":5},"r":6})");
      const std::string nested_before = render(nested);
      auto nested_ok = apply_patch(
          nested,
          R"([{"op":"add","path":"/o/z","value":9},)"
          R"({"op":"remove","path":"/o/x"},)"
          R"({"op":"replace","path":"/o/y","value":20},)"
          R"({"op":"add","path":"/o/arr/-","value":5},)"
          R"({"op":"copy","from":"/o","path":"/copy"},)"
          R"({"op":"move","from":"/p","path":"/moved"},)"
          R"({"op":"remove","path":"/o/arr/0"},)"
          R"({"op":"add","path":"/o/new","value":7},)"
          R"({"op":"test","path":"/copy","value":{"y":20,"arr":[3,4,5],"z":9}}])");
      check(nested_ok.has_value(),
            "nested object copy/move edits apply: " +
                (nested_ok ? std::string{}
                           : describe(nested_ok.error())));
      if (nested_ok) {
        expect_equal(
            render(*nested_ok),
            std::string{
                R"({"o":{"y":20,"arr":[4,5],"z":9,"new":7},"r":6,"copy":{"y":20,"arr":[3,4,5],"z":9},"moved":{"k":5}})"},
            "nested object copy and move ordering");
      }
      expect_equal(render(nested), nested_before,
                   "nested object copy edits leave source unchanged");

      const document copy_source = parse_ok(
          R"({"o":{"x":1,"arr":[2,3],"sub":{"a":1}}})");
      auto copy_edited = apply_patch(
          copy_source,
          R"([{"op":"add","path":"/o/z","value":9},)"
          R"({"op":"add","path":"/o/sub/b","value":2},)"
          R"({"op":"copy","from":"/o","path":"/copy"},)"
          R"({"op":"replace","path":"/copy/x","value":10},)"
          R"({"op":"add","path":"/copy/arr/-","value":4},)"
          R"({"op":"add","path":"/copy/sub/c","value":3},)"
          R"({"op":"remove","path":"/o/arr/0"},)"
          R"({"op":"add","path":"/o/new","value":7}])");
      check(copy_edited.has_value(),
            "copy independence applies: " +
                (copy_edited ? std::string{}
                             : describe(copy_edited.error())));
      if (copy_edited) {
        expect_equal(
            render(*copy_edited),
            std::string{
                R"({"o":{"x":1,"arr":[3],"sub":{"a":1,"b":2},"z":9,"new":7},"copy":{"x":10,"arr":[2,3,4],"sub":{"a":1,"b":2,"c":3},"z":9}})"},
            "copy and source mutate independently");
      }

      const document move_source =
          parse_ok(R"({"a":{"x":1,"y":[2,3]},"b":2})");
      auto move_edited = apply_patch(
          move_source,
          R"([{"op":"add","path":"/a/z","value":4},)"
          R"({"op":"move","from":"/a","path":"/moved"},)"
          R"({"op":"replace","path":"/moved/x","value":9},)"
          R"({"op":"add","path":"/moved/y/-","value":4}])");
      check(move_edited.has_value(),
            "move mutable object applies: " +
                (move_edited ? std::string{}
                             : describe(move_edited.error())));
      if (move_edited) {
        expect_equal(
            render(*move_edited),
            std::string{
                R"({"b":2,"moved":{"x":9,"y":[2,3,4],"z":4}})"},
            "moved mutable object edits result");
      }

      const document array_copy_source =
          parse_ok(R"({"arr":[1,2,{"k":3}]})");
      auto array_copy = apply_patch(
          array_copy_source,
          R"([{"op":"add","path":"/arr/-","value":4},)"
          R"({"op":"copy","from":"/arr","path":"/copy"},)"
          R"({"op":"remove","path":"/arr/0"},)"
          R"({"op":"add","path":"/copy/-","value":5}])");
      check(array_copy.has_value(),
            "copy mutable array applies: " +
                (array_copy ? std::string{}
                            : describe(array_copy.error())));
      if (array_copy) {
        expect_equal(
            render(*array_copy),
            std::string{
                R"({"arr":[2,{"k":3},4],"copy":[1,2,{"k":3},4,5]})"},
            "copied mutable array stays independent");
      }

      const document remap_source =
          parse_ok(R"({"list":[{"o":{"x":1}}]})");
      auto remap_edited = apply_patch(
          remap_source,
          R"([{"op":"add","path":"/list/0/o/y","value":2},)"
          R"({"op":"copy","from":"/list/0/o","path":"/copy"},)"
          R"({"op":"remove","path":"/list/0/o/x"},)"
          R"({"op":"add","path":"/list/0/o/z","value":3}])");
      check(remap_edited.has_value(),
            "nested mutable object remap applies: " +
                (remap_edited ? std::string{}
                              : describe(remap_edited.error())));
      if (remap_edited) {
        expect_equal(
            render(*remap_edited),
            std::string{
                R"({"list":[{"o":{"y":2,"z":3}}],"copy":{"x":1,"y":2}})"},
            "nested mutable object copy and remap result");
      }
    }};

// @test patch.apply.node_count_and_shape
[[maybe_unused]] static const registrar test_patch_apply_node_count_and_shape{
    "patch.apply.node_count_and_shape", [] {
      const auto expect_nodes = [](std::string_view target_text,
                                   std::string_view patch_text,
                                   std::size_t expected_delta,
                                   std::string_view expected_result,
                                   std::string_view what) {
        const document target = parse_ok(target_text);
        const std::size_t target_nodes = target.node_count();
        auto applied = apply_patch(target, patch_text);
        check(applied.has_value(), std::string{what} + ": applies");
        if (!applied) {
          return;
        }
        expect_equal(render(*applied), std::string{expected_result}, what);
        const document expected_document = parse_ok(expected_result);
        expect_equal(applied->root().size(),
                     expected_document.root().size(),
                     std::string{what} + ": root shape");
        expect_equal(applied->node_count(),
                     target_nodes + expected_delta,
                     std::string{what} + ": stored node count");
        auto repeated = apply_patch(target, patch_text);
        check(repeated.has_value(), std::string{what} + ": repeats");
        if (repeated) {
          expect_equal(repeated->node_count(), applied->node_count(),
                       std::string{what} + ": deterministic node count");
          expect_equal(render(*repeated), render(*applied),
                       std::string{what} + ": deterministic result");
        }
        expect_equal(target.node_count(), target_nodes,
                     std::string{what} + ": target node count unchanged");
      };
      expect_nodes("[1,2,3]",
                   R"([{"op":"replace","path":"/0","value":9},)"
                   R"({"op":"add","path":"/-","value":4},)"
                   R"({"op":"remove","path":"/1"}])",
                   3, "[9,3,4]",
                   "root array edits finalize stored array once");
      expect_nodes(R"({"a":1,"b":2})",
                   R"([{"op":"add","path":"/c","value":3},)"
                   R"({"op":"replace","path":"/a","value":4},)"
                   R"({"op":"remove","path":"/b"}])",
                   3, R"({"a":4,"c":3})",
                   "root object edits finalize stored object once");
      expect_nodes(R"({"a":[[1]]})",
                   R"([{"op":"add","path":"/a/0/-","value":2},)"
                   R"({"op":"replace","path":"/a/0/0","value":9}])",
                   4, R"({"a":[[9,2]]})",
                   "nested array edits finalize edited and enclosing arrays");
      expect_nodes(R"({"list":[{"o":{"x":1}}]})",
                   R"([{"op":"add","path":"/list/0/o/y","value":2},)"
                   R"({"op":"add","path":"/list/-","value":{"z":3}}])",
                   5, R"({"list":[{"o":{"x":1,"y":2}},{"z":3}]})",
                   "nested object and array edits keep stored node count");
      expect_nodes(R"({"a":{"x":1},"arr":[1]})",
                   R"([{"op":"copy","from":"/a","path":"/b"},)"
                   R"({"op":"add","path":"/a/y","value":2},)"
                   R"({"op":"move","from":"/a","path":"/moved"}])",
                   5, R"({"arr":[1],"b":{"x":1},"moved":{"x":1,"y":2}})",
                   "copy and move edits snapshot nodes and finalize once");
      expect_nodes("[1]",
                   R"([{"op":"add","path":"/-","value":2},)"
                   R"({"op":"replace","path":"","value":{"k":3}}])",
                   3, R"({"k":3})",
                   "root array replacement keeps copied replacement nodes");
      expect_nodes(R"({"a":1})",
                   R"([{"op":"add","path":"/b","value":2},)"
                   R"({"op":"replace","path":"","value":[3]}])",
                   3, "[3]",
                   "root object replacement keeps copied replacement nodes");
      expect_nodes(R"({"a":1})",
                   R"([{"op":"add","path":"/b","value":2},)"
                   R"({"op":"replace","path":"","value":5}])",
                   2, "5",
                   "root scalar replacement drops pending finalization");
    }};

}  // namespace
