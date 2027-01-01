#include <concepts>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <ranges>
#include <source_location>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::parse_options;
using reflect::engine::kind;
using reflect::json::ondemand::field;
using reflect::json::ondemand::object_lookup;
using reflect::json::ondemand::raw_json_string;
using reflect::json::ondemand::value;
using reflect::json::stream::document_stream;
using reflect::json::stream::owning_document_stream;
using reflect::json::stream::parse_many;
using reflect::json::stream::parse_many_owning;
using reflect::json::stream::parse_many_typed;
using reflect::json::stream::stream_document;
using reflect::json::stream::stream_format;
using reflect::json::stream::stream_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

static_assert(std::input_iterator<document_stream::iterator>,
              "document_stream::iterator must model std::input_iterator");
static_assert(std::sentinel_for<document_stream::iterator,
                                document_stream::iterator>,
              "document_stream::iterator must be its own sentinel");
static_assert(std::ranges::input_range<document_stream>,
              "document_stream must model std::ranges::input_range");

namespace {

struct stream_record {
  int id = 0;
  std::string name;
  bool active = false;
};

auto reflect_fields(const stream_record&) {
  return std::tuple{
      field{"id", &stream_record::id},
      field{"name", &stream_record::name},
      field{"active", &stream_record::active},
  };
}

struct stream_tagged {
  int id = 0;
  std::vector<std::string> tags;
};

auto reflect_fields(const stream_tagged&) {
  return std::tuple{
      field{"id", &stream_tagged::id},
      field{"tags", &stream_tagged::tags},
  };
}

struct stream_snapshot {
  std::vector<std::string> slices;
  std::vector<std::size_t> offsets;
  std::vector<std::size_t> indices;
};

void expect_error(const error* got, std::size_t offset, error_code code,
                  std::uint32_t line, std::uint32_t column,
                  std::string_view path, std::string_view message,
                  std::string_view what,
                  std::source_location location =
                      std::source_location::current()) {
  if (got == nullptr) {
    fail(std::string{what} + ": expected error but stream succeeded",
         location);
  }
  if (got->offset != offset || got->code != code || got->line != line ||
      got->column != column || std::string_view{got->path} != path ||
      std::string_view{got->message} != message) {
    std::string detail = std::string{what} + ": got offset=" +
                         std::to_string(got->offset) + " code=" +
                         std::to_string(static_cast<unsigned int>(got->code)) +
                         " line=" + std::to_string(got->line) + " column=" +
                         std::to_string(got->column) + " path=" +
                         std::string{got->path} + " message=" +
                         quote(got->message);
    detail += " expected offset=" + std::to_string(offset) + " code=" +
              std::to_string(static_cast<unsigned int>(code)) + " line=" +
              std::to_string(line) + " column=" + std::to_string(column) +
              " path=" + std::string{path} + " message=" + quote(message);
    fail(detail, location);
  }
}

stream_snapshot expect_ok(
    std::string_view input, const stream_options& options,
    std::initializer_list<std::string_view> expected_slices,
    std::string_view what,
    std::source_location location = std::source_location::current()) {
  document_stream stream = parse_many(input, options);
  stream_snapshot out;
  for (;;) {
    document_stream::next_type next = stream.next();
    if (!next) {
      fail(std::string{what} + ": unexpected stream error " +
               reflect::test::describe(next.error()),
           location);
    }
    if (!*next) {
      break;
    }
    const stream_document& doc = **next;
    out.slices.emplace_back(doc.source());
    out.offsets.push_back(doc.offset());
    out.indices.push_back(doc.index());
  }
  if (stream.failed()) {
    fail(std::string{what} + ": stream reported failure", location);
  }
  check(stream.at_end(), "stream reaches end");
  check_eq(out.slices.size(), expected_slices.size());
  std::size_t cursor = 0;
  std::size_t position = 0;
  for (const std::string_view expected : expected_slices) {
    const std::size_t found = input.find(expected, cursor);
    if (found == std::string_view::npos) {
      fail(std::string{what} + ": expected slice not found: " +
               quote(expected),
           location);
    }
    if (out.offsets[position] != found || out.indices[position] != position ||
        out.slices[position] != expected) {
      fail(std::string{what} + ": document " +
               std::to_string(position) + " mismatch: got slice=" +
               quote(out.slices[position]) + " offset=" +
               std::to_string(out.offsets[position]) + " index=" +
               std::to_string(out.indices[position]) + " expected slice=" +
               quote(expected) + " offset=" + std::to_string(found),
           location);
    }
    cursor = found + expected.size();
    ++position;
  }
  return out;
}

stream_snapshot expect_ok(
    std::string_view input, stream_format format,
    std::initializer_list<std::string_view> expected_slices,
    std::string_view what,
    std::source_location location = std::source_location::current()) {
  stream_options options;
  options.format = format;
  return expect_ok(input, options, expected_slices, what, location);
}

stream_snapshot expect_ok(
    std::string_view input,
    std::initializer_list<std::string_view> expected_slices,
    std::string_view what,
    std::source_location location = std::source_location::current()) {
  return expect_ok(input, stream_options{}, expected_slices, what, location);
}

void expect_failure_at(
    std::string_view input, const stream_options& options,
    std::size_t offset, error_code code, std::uint32_t line,
    std::uint32_t column, std::string_view path, std::string_view message,
    std::string_view what,
    std::source_location location = std::source_location::current()) {
  document_stream stream = parse_many(input, options);
  document_stream::next_type next = stream.next();
  if (next) {
    fail(std::string{what} + ": expected failure but got " +
             (next->has_value()
                  ? quote((*next)->source())
                  : std::string{"end of stream"}),
         location);
  }
  check(stream.failed(), "failed stream latches failure");
  check(stream.at_end(), "failed stream is at end");
  expect_error(stream.error(), offset, code, line, column, path, message,
               what, location);
}

void expect_failure_at(
    std::string_view input, stream_format format, std::size_t offset,
    error_code code, std::uint32_t line, std::uint32_t column,
    std::string_view path, std::string_view message, std::string_view what,
    std::source_location location = std::source_location::current()) {
  stream_options options;
  options.format = format;
  expect_failure_at(input, options, offset, code, line, column, path,
                    message, what, location);
}

}  // namespace

// @test stream.whitespace.values
[[maybe_unused]] static const registrar test_stream_whitespace_values{
    "stream.whitespace.values", [] {
      const std::string input =
          " 1 \t 2\r\n true\nnull \"x\" {} [] -3.5e2  ";
      expect_ok(input,
                {"1", "2", "true", "null", "\"x\"", "{}", "[]", "-3.5e2"},
                "whitespace separated values");
      document_stream stream = parse_many(input);
      check_eq(stream.input(), std::string_view{input});
      check_eq(stream.position(), std::size_t{0});
      check(!stream.at_end(), "fresh stream not done");
      check(!stream.failed(), "fresh stream not failed");
      check(stream.error() == nullptr, "fresh stream has no error");

      std::vector<kind> kinds;
      for (const stream_document& doc : stream) {
        kinds.push_back(doc.type());
      }
      check_eq(kinds.size(), std::size_t{8});
      check(kinds[0] == kind::integer, "kind integer");
      check(kinds[1] == kind::integer, "kind integer second");
      check(kinds[2] == kind::boolean, "kind boolean");
      check(kinds[3] == kind::null_value, "kind null");
      check(kinds[4] == kind::string, "kind string");
      check(kinds[5] == kind::object, "kind object");
      check(kinds[6] == kind::array, "kind array");
      check(kinds[7] == kind::floating, "kind floating");
      check(stream.at_end(), "range-for consumes stream");
      check(!stream.failed(), "range-for stream ok");
    }};

// @test stream.whitespace.ndjson
[[maybe_unused]] static const registrar test_stream_whitespace_ndjson{
    "stream.whitespace.ndjson", [] {
      const std::string input =
          "{\"id\":1,\"name\":\"alpha\",\"active\":true}\n"
          "{\"id\":2,\"name\":\"beta\",\"active\":false}\r\n"
          "  {\"id\":3,\"name\":\"gamma \",\"active\":true}  \n";
      const std::string first =
          "{\"id\":1,\"name\":\"alpha\",\"active\":true}";
      const std::string second =
          "{\"id\":2,\"name\":\"beta\",\"active\":false}";
      const std::string third =
          "{\"id\":3,\"name\":\"gamma \",\"active\":true}";
      expect_ok(input, {first, second, third}, "ndjson records");

      document_stream stream = parse_many(input);
      int total = 0;
      int index = 0;
      for (const stream_document& doc : stream) {
        check_eq(doc.index(), static_cast<std::size_t>(index));
        auto id = doc.get<int>("id");
        check(id.has_value(), "id present");
        auto name = doc.get<std::string>("name");
        check(name.has_value(), "name present");
        auto active = doc.get<bool>("active");
        check(active.has_value(), "active present");
        total += *id;
        (void)*name;
        (void)*active;
        ++index;
      }
      check_eq(index, 3);
      check_eq(total, 6);
      check(!stream.failed(), "ndjson range iteration ok");
    }};

// @test stream.whitespace.empty
[[maybe_unused]] static const registrar test_stream_whitespace_empty{
    "stream.whitespace.empty", [] {
      expect_ok("", {}, "empty whitespace stream");
      expect_ok(" \t\r\n  \n\t", {}, "whitespace-only stream");
      document_stream stream = parse_many("   ");
      document_stream::next_type first = stream.next();
      check(first.has_value(), "empty stream next succeeds");
      check(!first->has_value(), "empty stream yields nullopt");
      check(stream.at_end(), "empty stream at end");
      check(!stream.failed(), "empty stream not failed");
      document_stream::next_type second = stream.next();
      check(second.has_value() && !second->has_value(),
            "repeated next on ended stream returns nullopt");
      std::size_t count = 0;
      for (const stream_document& doc : stream) {
        static_cast<void>(doc);
        ++count;
      }
      check_eq(count, std::size_t{0});
    }};

// @test stream.whitespace.separators
[[maybe_unused]] static const registrar test_stream_whitespace_separators{
    "stream.whitespace.separators", [] {
      expect_ok("1 2", {"1", "2"}, "space separated scalars");
      expect_ok("\"a\"\n\"b\"", {"\"a\"", "\"b\""}, "newline separated");
      expect_ok("{} {}", {"{}", "{}"}, "adjacent objects with space");
      expect_ok("[]\t[]", {"[]", "[]"}, "tab separated arrays");

      const auto fail_after_first =
          [](std::string_view input, std::string_view what) {
            document_stream stream = parse_many(input);
            auto first = stream.next();
            if (!first || !*first) {
              fail(std::string{what} + ": first document expected");
            }
            const std::size_t first_offset = (*first)->offset();
            const std::string first_slice{(*first)->source()};
            check_eq(first_offset, std::size_t{0});
            auto second = stream.next();
            if (second.has_value()) {
              fail(std::string{what} + ": separator error expected, got " +
                   quote(second->has_value() ? (*second)->source()
                                             : std::string_view{}));
            }
            check(stream.failed(), "separator failure latched");
            check(stream.error() != nullptr, "separator error present");
            check_eq(stream.error()->code, error_code::syntax);
            check_eq(std::string_view{stream.error()->path}, "/1");
            check(!first_slice.empty(), "first slice observed");
          };

      fail_after_first("1,2", "comma in whitespace stream");
      fail_after_first("{}{}", "adjacent objects");
      fail_after_first("\"a\"\"b\"", "adjacent strings");
      fail_after_first("1{}", "scalar adjacent object");
      fail_after_first("{}1", "object adjacent scalar");
      expect_ok("true false", {"true", "false"}, "literal pair with space");

      {
        document_stream stream = parse_many("1{}");
        auto first = stream.next();
        check(first.has_value() && first->has_value(), "first doc 1");
        check_eq((*first)->source(), std::string_view{"1"});
        auto second = stream.next();
        check(!second.has_value(), "missing whitespace rejected");
        expect_error(stream.error(), 1, error_code::syntax, 1, 2, "/1",
                     "expected whitespace between JSON values",
                     "adjacent object offset");
      }
      {
        document_stream stream = parse_many("{}{}");
        auto first = stream.next();
        check(first.has_value() && first->has_value(), "first {}");
        check_eq((*first)->source(), std::string_view{"{}"});
        auto second = stream.next();
        check(!second.has_value(), "adjacent {} rejected");
        expect_error(stream.error(), 2, error_code::syntax, 1, 3, "/1",
                     "expected whitespace between JSON values",
                     "adjacent braces offset");
      }
    }};

// @test stream.whitespace.strings
[[maybe_unused]] static const registrar test_stream_whitespace_strings{
    "stream.whitespace.strings", [] {
      const std::string input =
          "\"a\\\"b\" \"line\\nbreak\" \"[{}]\" \"\\u00E9\" \"tail\\\\\"";
      const stream_snapshot snapshot =
          expect_ok(input,
                    {"\"a\\\"b\"", "\"line\\nbreak\"", "\"[{}]\"",
                     "\"\\u00E9\"", "\"tail\\\\\""},
                    "escaped and bracket strings");
      document_stream stream = parse_many(input);
      std::vector<std::string> decoded;
      for (const stream_document& doc : stream) {
        auto text = doc.get<std::string>();
        if (!text) {
          fail("string get failed: " + reflect::test::describe(text.error()));
        }
        decoded.push_back(*text);
      }
      check_eq(decoded.size(), std::size_t{5});
      check_eq(decoded[0], std::string{"a\"b"});
      check_eq(decoded[1], std::string{"line\nbreak"});
      check_eq(decoded[2], std::string{"[{}]"});
      check_eq(decoded[3], std::string{"\xC3\xA9"});
      check_eq(decoded[4], std::string{"tail\\"});
      check_eq(snapshot.slices.size(), std::size_t{5});

      std::string escaped_newline = "\"a\\nb\"";
      auto only = parse_many(escaped_newline).next();
      check(only.has_value() && only->has_value(), "escaped newline doc");
      check_eq((*only)->get<std::string>().value_or(""), std::string{"a\nb"});
      check_eq((*only)->source(), std::string_view{"\"a\\nb\""});

      std::string invalid_utf8 = "\"";
      invalid_utf8.push_back(static_cast<char>(0xC3));
      invalid_utf8.push_back(static_cast<char>(0x28));
      invalid_utf8.push_back('"');
      expect_failure_at(invalid_utf8, stream_format::whitespace_delimited, 1,
                        error_code::invalid_utf8, 1, 2, "/0",
                        "invalid UTF-8 sequence", "invalid UTF-8 string");
    }};

// @test stream.whitespace.nested
[[maybe_unused]] static const registrar test_stream_whitespace_nested{
    "stream.whitespace.nested", [] {
      const std::string object_one =
          "{\"a\":[1,{\"b\":\"}]\"}]}";
      const std::string array_two = "[1,2,{\"c\":[]}]";
      const std::string object_three =
          "{\"x\":{\"y\":[true,false,null]}}";
      const std::string input =
          object_one + " " + array_two + "\n" + object_three;
      const stream_snapshot snapshot =
          expect_ok(input, {object_one, array_two, object_three},
                    "nested containers");
      check_eq(snapshot.offsets.size(), std::size_t{3});

      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "first nested doc");
      check_eq((*first)->type(), kind::object);
      auto a0 = (*first)->get_path<int>("/a/0");
      check(a0.has_value() && *a0 == 1, "nested array integer");
      auto b = (*first)->get_path<std::string>("/a/1/b");
      check(b.has_value() && *b == "}]", "string with closing delimiters");
      auto a1 = (*first)->root()["a"][1]["b"];
      check_eq(a1.as_string(), std::string_view{"}]"});
      check_eq(a1.offset(), std::size_t{13});

      auto second = stream.next();
      check(second.has_value() && second->has_value(), "second nested doc");
      check_eq((*second)->root().size(), std::size_t{3});
      auto two = (*second)->get_path<int>("/1");
      check(two.has_value() && *two == 2, "nested array element");
      auto c = (*second)->get_path<std::vector<int>>("/2/c");
      check(c.has_value() && c->empty(), "empty nested array");

      auto third = stream.next();
      check(third.has_value() && third->has_value(), "third nested doc");
      auto yes = (*third)->get_path<bool>("/x/y/0");
      check(yes.has_value() && *yes, "nested bool true");
      check_eq((*third)->root()["x"]["y"][2].is_null(), true);
      check_eq((*third)->root()["x"]["y"].size(), std::size_t{3});

      auto end = stream.next();
      check(end.has_value() && !end->has_value(), "nested stream ends");
    }};

// @test stream.whitespace.scalar_errors
[[maybe_unused]] static const registrar test_stream_whitespace_scalar_errors{
    "stream.whitespace.scalar_errors", [] {
      expect_failure_at("1true", stream_format::whitespace_delimited, 1,
                        error_code::invalid_number, 1, 2, "/0",
                        "invalid number", "attached letters after number");
      expect_failure_at("01", stream_format::whitespace_delimited, 1,
                        error_code::invalid_number, 1, 2, "/0",
                        "invalid number: leading zero", "leading zero");
      expect_failure_at("tru", stream_format::whitespace_delimited, 0,
                        error_code::invalid_literal, 1, 1, "/0",
                        "invalid literal", "truncated true");
      expect_failure_at("nul", stream_format::whitespace_delimited, 0,
                        error_code::invalid_literal, 1, 1, "/0",
                        "invalid literal", "truncated null");
      expect_failure_at("\"abc", stream_format::whitespace_delimited, 0,
                        error_code::invalid_string, 1, 1, "/0",
                        "unterminated string", "unterminated string");
      expect_failure_at("{\"a\":}", stream_format::whitespace_delimited, 5,
                        error_code::syntax, 1, 6, "/0", "unexpected token",
                        "missing object value");
      expect_failure_at("[1,]", stream_format::whitespace_delimited, 3,
                        error_code::syntax, 1, 4, "/0",
                        "trailing comma in array", "array trailing comma");
      expect_failure_at("{\"a\":1,}", stream_format::whitespace_delimited, 7,
                        error_code::syntax, 1, 8, "/0",
                        "trailing comma in object", "object trailing comma");
      expect_failure_at("+1", stream_format::whitespace_delimited, 0,
                        error_code::invalid_number, 1, 1, "/0",
                        "invalid number", "leading plus rejected");
    }};

// @test stream.whitespace.lazy_errors
[[maybe_unused]] static const registrar test_stream_whitespace_lazy_errors{
    "stream.whitespace.lazy_errors", [] {
      const std::string input = "{\"a\":1}\n{\"b\":}\n{\"c\":3}";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "first doc succeeds");
      const std::size_t first_offset = (*first)->offset();
      const std::string first_slice{(*first)->source()};
      check_eq(first_offset, std::size_t{0});
      check_eq(first_slice, std::string{"{\"a\":1}"});
      check(!stream.failed(), "not failed after first");
      check(stream.error() == nullptr, "no error after first");
      check(!stream.at_end(), "not at end after first");

      auto second = stream.next();
      check(!second.has_value(), "second doc malformed");
      check(stream.failed(), "failed after malformed second");
      check(stream.at_end(), "at end after error");
      expect_error(stream.error(), 13, error_code::syntax, 2, 6, "/1",
                   "unexpected token", "malformed second document");
      check_eq((*first)->offset(), first_offset);
      check_eq((*first)->source(), std::string_view{first_slice});
      auto field_value = (*first)->get<int>("a");
      check(field_value.has_value() && *field_value == 1,
            "earlier document still usable after later failure");

      auto third = stream.next();
      check(!third.has_value(), "next repeats latched error");
      check(stream.error() != nullptr, "latched error remains");
      expect_error(stream.error(), 13, error_code::syntax, 2, 6, "/1",
                   "unexpected token", "repeated error stable");
      std::size_t count = 0;
      for (const stream_document& doc : stream) {
        static_cast<void>(doc);
        ++count;
      }
      check_eq(count, std::size_t{0});
    }};

// @test stream.whitespace.diagnostics
[[maybe_unused]] static const registrar test_stream_whitespace_diagnostics{
    "stream.whitespace.diagnostics", [] {
      const std::string input = "1\n2\n1true\n";
      document_stream stream = parse_many(input);
      check(stream.next().has_value(), "first doc ok");
      check(stream.next().has_value(), "second doc ok");
      auto third = stream.next();
      check(!third.has_value(), "third doc invalid number");
      expect_error(stream.error(), 5, error_code::invalid_number, 3, 2, "/2",
                   "invalid number", "multi-line invalid number");
      const std::string rendered =
          reflect::engine::format_error(input, *stream.error());
      check(rendered.find("line 3") != std::string::npos, "rendered line");
      check(rendered.find("column 2") != std::string::npos, "rendered col");
      check(rendered.find("byte 5") != std::string::npos, "rendered byte");
      check(rendered.find("at /2") != std::string::npos, "rendered path");
      check(rendered.find("1true") != std::string::npos, "rendered line text");

      const std::string second_input = "{\"a\":1} truex";
      document_stream second_stream = parse_many(second_input);
      check(second_stream.next().has_value(), "first doc ok again");
      auto bad = second_stream.next();
      check(!bad.has_value(), "second doc invalid literal");
      expect_error(second_stream.error(), 8, error_code::invalid_literal, 1, 9,
                   "/1", "invalid literal", "absolute second doc error");

      const std::string crlf = "1\r\n2\r\n{\"a\":}\r\n";
      document_stream crlf_stream = parse_many(crlf);
      check(crlf_stream.next().has_value(), "crlf doc 1");
      check(crlf_stream.next().has_value(), "crlf doc 2");
      auto crlf_bad = crlf_stream.next();
      check(!crlf_bad.has_value(), "crlf doc 3 malformed");
      expect_error(crlf_stream.error(), 11, error_code::syntax, 3, 6, "/2",
                   "unexpected token", "crlf diagnostics");
    }};

// @test stream.whitespace.options
[[maybe_unused]] static const registrar test_stream_whitespace_options{
    "stream.whitespace.options", [] {
      parse_options depth_options;
      depth_options.max_depth = 2;
      stream_options options;
      options.value_options = depth_options;
      const std::string input = "[1]\n[[[1]]]";
      document_stream stream = parse_many(input, options);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "shallow doc ok");
      check_eq((*first)->source(), std::string_view{"[1]"});
      auto second = stream.next();
      check(!second.has_value(), "deep doc rejected");
      expect_error(stream.error(), 6, error_code::max_depth, 2, 3, "/1",
                   "maximum nesting depth exceeded", "stream max depth");

      parse_options utf8_options;
      utf8_options.validate_utf8 = false;
      options = stream_options{};
      options.value_options = utf8_options;
      std::string invalid_utf8 = "\"";
      invalid_utf8.push_back(static_cast<char>(0xFF));
      invalid_utf8.push_back('"');
      document_stream lenient = parse_many(invalid_utf8, options);
      auto doc = lenient.next();
      check(doc.has_value() && doc->has_value(), "utf8 disabled accepts");
      auto text = (*doc)->get<std::string>();
      check(text.has_value(), "string get under utf8 disabled");
      check_eq(text->size(), std::size_t{1});
      check_eq(static_cast<unsigned char>((*text)[0]), 0xFFU);

      parse_options reject_options;
      reject_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      options.value_options = reject_options;
      const std::string duplicates = "{\"a\":1,\"a\":2}\n{\"b\":3}";
      document_stream rejecting = parse_many(duplicates, options);
      auto duplicate_doc = rejecting.next();
      check(!duplicate_doc.has_value(), "duplicate rejected");
      expect_error(rejecting.error(), 7, error_code::duplicate_key, 1, 8,
                   "/0", "duplicate object key", "stream duplicate reject");

      parse_options first_options;
      first_options.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      options.value_options = first_options;
      document_stream first_wins = parse_many("{\"a\":1,\"a\":2}", options);
      auto first_doc = first_wins.next();
      check(first_doc.has_value() && first_doc->has_value(), "first wins parse");
      auto first_value = (*first_doc)->get<int>("a");
      check(first_value.has_value() && *first_value == 1,
            "first wins value");
      options.value_options.duplicates =
          reflect::engine::format::duplicate_keys::last_wins;
      document_stream last_wins = parse_many("{\"a\":1,\"a\":2}", options);
      auto last_doc = last_wins.next();
      check(last_doc.has_value() && last_doc->has_value(), "last wins parse");
      auto last_value = (*last_doc)->get<int>("a");
      check(last_value.has_value() && *last_value == 2, "last wins value");
    }};

// @test stream.whitespace.large
[[maybe_unused]] static const registrar test_stream_whitespace_large{
    "stream.whitespace.large", [] {
      std::string input;
      input.reserve(5000);
      constexpr int count = 500;
      for (int i = 0; i < count; ++i) {
        input += "{\"id\":";
        input += std::to_string(i);
        input += ",\"name\":\"n";
        input += std::to_string(i);
        input += "\"}\n";
      }
      document_stream stream = parse_many(input);
      long long total = 0;
      int seen = 0;
      for (const stream_document& doc : stream) {
        auto id = doc.get<int>("id");
        if (!id) {
          fail("large id failed");
        }
        auto name = doc.get<std::string>("name");
        if (!name) {
          fail("large name failed");
        }
        check(*name == "n" + std::to_string(*id), "large name matches id");
        total += *id;
        ++seen;
      }
      check_eq(seen, count);
      check_eq(total, 124750LL);
      check(!stream.failed(), "large stream no failure");
      check(stream.at_end(), "large stream ended");
    }};

// @test stream.newline.basic
[[maybe_unused]] static const registrar test_stream_newline_basic{
    "stream.newline.basic", [] {
      const std::string input =
          "\n\n  {\"a\":1}\n\t[1,2]  \r\n\"x\"\n  42";
      expect_ok(input, stream_format::newline_delimited,
                {"{\"a\":1}", "[1,2]", "\"x\"", "42"},
                "newline delimited documents");
      expect_ok("1\r\n2\r\n3\r\n", stream_format::newline_delimited,
                {"1", "2", "3"}, "crlf newline stream");
      expect_ok("  \n \t\n", stream_format::newline_delimited, {},
                "newline blank lines only");
      expect_ok("", stream_format::newline_delimited, {},
                "newline empty stream");
      expect_ok("  true  \n  false", stream_format::newline_delimited,
                {"true", "false"}, "scalars with surrounding spaces");

      document_stream stream =
          parse_many("1\n2\n3", stream_format::newline_delimited);
      check_eq(stream.options().format, stream_format::newline_delimited);
      std::vector<std::string> lines;
      for (const stream_document& doc : stream) {
        lines.emplace_back(doc.source());
      }
      check_eq(lines.size(), std::size_t{3});
      check_eq(lines[0], std::string{"1"});
      check_eq(lines[1], std::string{"2"});
      check_eq(lines[2], std::string{"3"});
    }};

// @test stream.newline.errors
[[maybe_unused]] static const registrar test_stream_newline_errors{
    "stream.newline.errors", [] {
      {
        document_stream stream =
            parse_many("1 2\n", stream_format::newline_delimited);
        auto first = stream.next();
        check(first.has_value() && first->has_value(), "first line ok");
        auto second = stream.next();
        check(!second.has_value(), "second value on same line rejected");
        expect_error(stream.error(), 2, error_code::syntax, 1, 3, "/1",
                     "expected newline after JSON value",
                     "same-line second value");
      }
      {
        document_stream stream =
            parse_many("1\n2 3\n", stream_format::newline_delimited);
        check(stream.next().has_value(), "line 1 ok");
        check(stream.next().has_value(), "line 2 scalar ok");
        auto third = stream.next();
        check(!third.has_value(), "extra value on line 2 rejected");
        expect_error(stream.error(), 4, error_code::syntax, 2, 3, "/2",
                     "expected newline after JSON value",
                     "second value on later line");
      }
      expect_failure_at("{\"a\":\n1}", stream_format::newline_delimited, 5,
                        error_code::syntax, 1, 6, "/0",
                        "unexpected newline inside newline_delimited document",
                        "embedded newline in container");
      {
        document_stream stream =
            parse_many("1\n{\n\"a\":1}\n",
                       stream_format::newline_delimited);
        check(stream.next().has_value(), "newline object first doc");
        auto second = stream.next();
        check(!second.has_value(), "embedded newline object rejected");
        expect_error(stream.error(), 3, error_code::syntax, 2, 2, "/1",
                     "unexpected newline inside newline_delimited document",
                     "embedded newline object");
      }
      {
        document_stream stream =
            parse_many("1\ntruex\n", stream_format::newline_delimited);
        check(stream.next().has_value(), "newline literal first doc");
        auto second = stream.next();
        check(!second.has_value(), "invalid literal line two rejected");
        expect_error(stream.error(), 2, error_code::invalid_literal, 2, 1,
                     "/1", "invalid literal", "invalid literal on line two");
      }
      {
        document_stream stream =
            parse_many("1\n2\n,3\n", stream_format::newline_delimited);
        check(stream.next().has_value(), "newline comma doc 1");
        check(stream.next().has_value(), "newline comma doc 2");
        auto third = stream.next();
        check(!third.has_value(), "leading comma line rejected");
        expect_error(stream.error(), 4, error_code::syntax, 3, 1, "/2",
                     "expected JSON value", "leading comma line");
      }
      expect_failure_at("bad\n", stream_format::newline_delimited, 0,
                        error_code::invalid_literal, 1, 1, "/0",
                        "invalid literal", "bad first line");
    }};

// @test stream.newline.containers
[[maybe_unused]] static const registrar test_stream_newline_containers{
    "stream.newline.containers", [] {
      expect_ok("{\"a\":[1,2]}\n[]\n{}\n",
                stream_format::newline_delimited,
                {"{\"a\":[1,2]}", "[]", "{}"},
                "containers per line");
      document_stream stream = parse_many(
          "{\"id\":1,\"tags\":[\"a\",\"b\"]}\n"
          "{\"id\":2,\"tags\":[]}\n",
          stream_format::newline_delimited);
      auto values = [&stream]() {
        std::vector<stream_tagged> out;
        for (const stream_document& doc : stream) {
          auto parsed = doc.get<stream_tagged>();
          if (!parsed) {
            fail("tagged parse failed: " +
                 reflect::test::describe(parsed.error()));
          }
          out.push_back(std::move(*parsed));
        }
        return out;
      }();
      check_eq(values.size(), std::size_t{2});
      check_eq(values[0].id, 1);
      check_eq(values[0].tags.size(), std::size_t{2});
      check_eq(values[0].tags[0], std::string{"a"});
      check_eq(values[1].id, 2);
      check_eq(values[1].tags.size(), std::size_t{0});
      check(!stream.failed(), "tagged newline stream ok");
    }};

// @test stream.comma.basic
[[maybe_unused]] static const registrar test_stream_comma_basic{
    "stream.comma.basic", [] {
      expect_ok("1,2,3", stream_format::comma_delimited, {"1", "2", "3"},
                "comma scalars");
      const std::string input =
          " {\"a\":1} , [1,2] ,\n\"x,y\" ,\t{\"b\":[3]} ";
      expect_ok(input, stream_format::comma_delimited,
                {"{\"a\":1}", "[1,2]", "\"x,y\"", "{\"b\":[3]}"},
                "comma mixed values");
      const std::string empty;
      expect_ok(empty, stream_format::comma_delimited, {},
                "empty comma stream");
      expect_ok("   \n\t", stream_format::comma_delimited, {},
                "whitespace-only comma stream");
      expect_ok("true,false,null", stream_format::comma_delimited,
                {"true", "false", "null"}, "comma literals");
      document_stream stream =
          parse_many("1,2,3", stream_format::comma_delimited);
      int sum = 0;
      for (const stream_document& doc : stream) {
        auto value = doc.get<int>();
        if (!value) {
          fail("comma int failed");
        }
        sum += *value;
      }
      check_eq(sum, 6);
      check(!stream.failed(), "comma range iteration ok");
    }};

// @test stream.comma.errors
[[maybe_unused]] static const registrar test_stream_comma_errors{
    "stream.comma.errors", [] {
      {
        document_stream stream =
            parse_many("1,", stream_format::comma_delimited);
        check(stream.next().has_value(), "first comma doc ok");
        auto next = stream.next();
        check(!next.has_value(), "trailing comma rejected");
        expect_error(stream.error(), 2, error_code::unexpected_eof, 1, 3, "/1",
                     "unexpected end of input after ','",
                     "comma trailing eof");
      }
      expect_failure_at(",1", stream_format::comma_delimited, 0,
                        error_code::syntax, 1, 1, "/0", "expected JSON value",
                        "leading comma");
      {
        document_stream stream =
            parse_many("1,,2", stream_format::comma_delimited);
        check(stream.next().has_value(), "repeated comma doc 1");
        check(!stream.next().has_value(), "repeated comma rejected");
        expect_error(stream.error(), 2, error_code::syntax, 1, 3, "/1",
                     "expected JSON value", "repeated comma offset");
      }
      {
        document_stream stream =
            parse_many("1,]", stream_format::comma_delimited);
        check(stream.next().has_value(), "comma bracket doc 1");
        check(!stream.next().has_value(), "comma bracket rejected");
        expect_error(stream.error(), 2, error_code::syntax, 1, 3, "/1",
                     "expected JSON value", "comma bracket offset");
      }
      {
        document_stream stream =
            parse_many("1 2", stream_format::comma_delimited);
        check(stream.next().has_value(), "missing comma doc 1");
        check(!stream.next().has_value(), "missing comma rejected");
        expect_error(stream.error(), 2, error_code::syntax, 1, 3, "/1",
                     "expected ',' between JSON values", "missing comma offset");
      }
      {
        document_stream stream =
            parse_many("{} {}", stream_format::comma_delimited);
        check(stream.next().has_value(), "missing comma object 1");
        check(!stream.next().has_value(), "missing comma object rejected");
        expect_error(stream.error(), 3, error_code::syntax, 1, 4, "/1",
                     "expected ',' between JSON values",
                     "missing comma containers offset");
      }
      {
        document_stream stream =
            parse_many("1,2 x", stream_format::comma_delimited);
        check(stream.next().has_value(), "comma doc 1");
        check(stream.next().has_value(), "comma doc 2");
        check(!stream.next().has_value(), "comma doc 3 missing separator");
        expect_error(stream.error(), 4, error_code::syntax, 1, 5, "/2",
                     "expected ',' between JSON values",
                     "garbage after second comma doc");
      }
      {
        document_stream stream = parse_many("1, 2, {\"a\":}",
                                            stream_format::comma_delimited);
        check(stream.next().has_value(), "comma malformed doc 1");
        check(stream.next().has_value(), "comma malformed doc 2");
        check(!stream.next().has_value(), "comma malformed doc 3");
        expect_error(stream.error(), 11, error_code::syntax, 1, 12, "/2",
                     "unexpected token", "malformed third comma document");
      }
    }};

// @test stream.comma.nested
[[maybe_unused]] static const registrar test_stream_comma_nested{
    "stream.comma.nested", [] {
      const std::string input =
          "[1,2],{\"a\":1,\"b\":[3,4]},\"c,d\",{\"e\":{\"f\":5}}";
      const stream_snapshot snapshot =
          expect_ok(input, stream_format::comma_delimited,
                    {"[1,2]", "{\"a\":1,\"b\":[3,4]}", "\"c,d\"",
                     "{\"e\":{\"f\":5}}"},
                    "comma nested");
      check_eq(snapshot.slices.size(), std::size_t{4});
      document_stream stream =
          parse_many(input, stream_format::comma_delimited);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "first comma nested");
      check_eq((*first)->get_path<int>("/1").value_or(-1), 2);
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "second comma nested");
      check_eq((*second)->get_path<int>("/b/1").value_or(-1), 4);
      auto third = stream.next();
      check(third.has_value() && third->has_value(), "third comma nested");
      check_eq((*third)->get<std::string>().value_or(""), std::string{"c,d"});
      auto fourth = stream.next();
      check(fourth.has_value() && fourth->has_value(), "fourth comma nested");
      check_eq((*fourth)->get_path<int>("/e/f").value_or(-1), 5);
      auto end = stream.next();
      check(end.has_value() && !end->has_value(), "comma nested ends");
    }};

// @test stream.array.basic
[[maybe_unused]] static const registrar test_stream_array_basic{
    "stream.array.basic", [] {
      const std::string input =
          " [1, {\"a\":2}, [3,4], \"x,y\", true] ";
      const stream_snapshot snapshot =
          expect_ok(input, stream_format::comma_delimited_array,
                    {"1", "{\"a\":2}", "[3,4]", "\"x,y\"", "true"},
                    "array stream elements");
      check_eq(snapshot.indices.size(), std::size_t{5});
      document_stream stream =
          parse_many(input, stream_format::comma_delimited_array);
      auto docs = [&stream]() {
        std::vector<std::string> slices;
        for (const stream_document& doc : stream) {
          slices.emplace_back(doc.source());
        }
        return slices;
      }();
      check_eq(docs.size(), std::size_t{5});
      check_eq(docs[0], std::string{"1"});
      check_eq(docs[2], std::string{"[3,4]"});
      check_eq(docs[4], std::string{"true"});
      check(!stream.failed(), "array range stream ok");

      expect_ok("[]", stream_format::comma_delimited_array, {},
                "empty array stream");
      expect_ok(" [ \n\t ] ", stream_format::comma_delimited_array, {},
                "whitespace empty array stream");
      expect_ok("[1,2,3]", stream_format::comma_delimited_array,
                {"1", "2", "3"}, "simple array stream");
      expect_ok("[[1,2],[3]]", stream_format::comma_delimited_array,
                {"[1,2]", "[3]"}, "nested array elements");
      expect_ok("[{\"a\":\"],\"},{\"b\":2}]",
                stream_format::comma_delimited_array,
                {"{\"a\":\"],\"}", "{\"b\":2}"},
                "delimiters inside strings in array stream");
    }};

// @test stream.array.empty
[[maybe_unused]] static const registrar test_stream_array_empty{
    "stream.array.empty", [] {
      document_stream stream =
          parse_many("  [  ]  ", stream_format::comma_delimited_array);
      auto next = stream.next();
      check(next.has_value(), "empty array next succeeds");
      check(!next->has_value(), "empty array yields nullopt");
      check(stream.at_end(), "empty array at end");
      check(!stream.failed(), "empty array not failed");
      check(stream.error() == nullptr, "empty array no error");
      std::size_t count = 0;
      for (const stream_document& doc : stream) {
        static_cast<void>(doc);
        ++count;
      }
      check_eq(count, std::size_t{0});
    }};

// @test stream.array.errors
[[maybe_unused]] static const registrar test_stream_array_errors{
    "stream.array.errors", [] {
      expect_failure_at("1 2", stream_format::comma_delimited_array, 0,
                        error_code::syntax, 1, 1, "/0",
                        "expected '[' at start of comma_delimited_array stream",
                        "non-array prefix");
      expect_failure_at("", stream_format::comma_delimited_array, 0,
                        error_code::unexpected_eof, 1, 1, "/0",
                        "unexpected end of input, expected '['",
                        "empty array input");
      expect_failure_at("   ", stream_format::comma_delimited_array, 3,
                        error_code::unexpected_eof, 1, 4, "/0",
                        "unexpected end of input, expected '['",
                        "whitespace array input");
      expect_failure_at("[", stream_format::comma_delimited_array, 1,
                        error_code::unexpected_eof, 1, 2, "/0",
                        "unexpected end of input in comma_delimited_array "
                        "stream",
                        "unclosed array start");
      expect_failure_at("[,1]", stream_format::comma_delimited_array, 1,
                        error_code::syntax, 1, 2, "/0",
                        "expected JSON value in comma_delimited_array stream",
                        "leading comma array");
      {
        document_stream stream =
            parse_many("[1,]", stream_format::comma_delimited_array);
        check(stream.next().has_value(), "trailing comma array doc 1");
        check(!stream.next().has_value(), "trailing comma array rejected");
        expect_error(stream.error(), 3, error_code::syntax, 1, 4, "/1",
                     "trailing comma in comma_delimited_array stream",
                     "trailing comma array offset");
      }
      {
        document_stream stream =
            parse_many("[1 2]", stream_format::comma_delimited_array);
        check(stream.next().has_value(), "missing comma array doc 1");
        check(!stream.next().has_value(), "missing comma array rejected");
        expect_error(stream.error(), 3, error_code::syntax, 1, 4, "/1",
                     "expected ',' or ']' in comma_delimited_array stream",
                     "missing comma array offset");
      }
      {
        document_stream stream =
            parse_many("[1", stream_format::comma_delimited_array);
        check(stream.next().has_value(), "first array element ok");
        check(!stream.next().has_value(), "unterminated array error");
        expect_error(stream.error(), 2, error_code::unexpected_eof, 1, 3, "/1",
                     "unexpected end of input in comma_delimited_array stream",
                     "unclosed array after element");
      }
      {
        document_stream stream =
            parse_many("[1] x", stream_format::comma_delimited_array);
        check(stream.next().has_value(), "array element ok");
        auto end = stream.next();
        check(!end.has_value(), "trailing content rejected");
        expect_error(stream.error(), 4, error_code::trailing_data, 1, 5, "/1",
                     "trailing data after comma_delimited_array",
                     "array trailing content");
      }
      expect_failure_at("[] x", stream_format::comma_delimited_array, 3,
                        error_code::trailing_data, 1, 4, "/0",
                        "trailing data after comma_delimited_array",
                        "empty array trailing content");
      expect_failure_at("[{\"a\":}, 2]", stream_format::comma_delimited_array,
                        6, error_code::syntax, 1, 7, "/0",
                        "unexpected token", "malformed array element");
      {
        document_stream stream =
            parse_many("[1, 2", stream_format::comma_delimited_array);
        check(stream.next().has_value(), "unclosed array doc 1");
        check(stream.next().has_value(), "unclosed array doc 2");
        check(!stream.next().has_value(), "unclosed array rejected");
        expect_error(stream.error(), 5, error_code::unexpected_eof, 1, 6, "/2",
                     "unexpected end of input in comma_delimited_array "
                     "stream",
                     "unclosed array after two elements");
      }
    }};

// @test stream.array.nested
[[maybe_unused]] static const registrar test_stream_array_nested{
    "stream.array.nested", [] {
      const std::string input =
          "[{\"id\":1,\"tags\":[\"x\"]},{\"id\":2,\"tags\":[]}]";
      document_stream stream =
          parse_many(input, stream_format::comma_delimited_array);
      std::vector<stream_tagged> values;
      for (const stream_document& doc : stream) {
        auto parsed = doc.get<stream_tagged>();
        if (!parsed) {
          fail("array tagged parse failed: " +
               reflect::test::describe(parsed.error()));
        }
        values.push_back(std::move(*parsed));
      }
      check_eq(values.size(), std::size_t{2});
      check_eq(values[0].id, 1);
      check_eq(values[0].tags.size(), std::size_t{1});
      check_eq(values[0].tags[0], std::string{"x"});
      check_eq(values[1].id, 2);
      check_eq(values[1].tags.size(), std::size_t{0});
      check(!stream.failed(), "array nested stream ok");
    }};

// @test stream.sequence.basic
[[maybe_unused]] static const registrar test_stream_sequence_basic{
    "stream.sequence.basic", [] {
      const std::string input =
          "\x1e{\"a\":1}\n\x1e 2\n\x1e\"x\"\n";
      const stream_snapshot snapshot =
          expect_ok(input, stream_format::json_sequence,
                    {"{\"a\":1}", "2", "\"x\""}, "json sequence records");
      check_eq(snapshot.offsets.size(), std::size_t{3});
      expect_ok("\x1e" "1\x1e" "2", stream_format::json_sequence, {"1", "2"},
                "adjacent sequence scalars");
      expect_ok("\x1etrue\x1e[]", stream_format::json_sequence,
                {"true", "[]"}, "sequence literal and array");
      expect_ok("", stream_format::json_sequence, {}, "empty sequence");
      expect_ok("\n \t", stream_format::json_sequence, {},
                "whitespace-only sequence");
      expect_ok(" \n\x1e" "42\n\x1e" "{\"b\":[1,2]}\n",
                stream_format::json_sequence, {"42", "{\"b\":[1,2]}"},
                "padded sequence");

      document_stream stream =
          parse_many(input, stream_format::json_sequence);
      std::vector<int> ints;
      for (const stream_document& doc : stream) {
        if (doc.type() == kind::integer) {
          auto value = doc.get<int>();
          if (!value) {
            fail("sequence int get failed");
          }
          ints.push_back(*value);
        }
      }
      check_eq(ints.size(), std::size_t{1});
      check_eq(ints[0], 2);
      check(!stream.failed(), "sequence range iteration ok");
    }};

// @test stream.sequence.errors
[[maybe_unused]] static const registrar test_stream_sequence_errors{
    "stream.sequence.errors", [] {
      expect_failure_at("1", stream_format::json_sequence, 0,
                        error_code::syntax, 1, 1, "/0",
                        "expected record separator (0x1E) before JSON text",
                        "sequence missing leading rs");
      expect_failure_at("\x1e", stream_format::json_sequence, 1,
                        error_code::unexpected_eof, 1, 2, "/0",
                        "unexpected end of input after record separator",
                        "sequence rs eof");
      expect_failure_at("\x1e\x1e", stream_format::json_sequence, 1,
                        error_code::syntax, 1, 2, "/0",
                        "expected JSON value after record separator",
                        "sequence double rs");
      expect_failure_at("\x1e tru", stream_format::json_sequence, 2,
                        error_code::invalid_literal, 1, 3, "/0",
                        "invalid literal", "sequence invalid document");
      {
        document_stream stream =
            parse_many("\x1e" "1 x", stream_format::json_sequence);
        check(stream.next().has_value(), "sequence first doc ok");
        auto second = stream.next();
        check(!second.has_value(), "sequence missing rs before next doc");
        expect_error(stream.error(), 3, error_code::syntax, 1, 4, "/1",
                     "expected record separator (0x1E) before JSON text",
                     "sequence trailing garbage");
      }
      {
        document_stream stream =
            parse_many("\x1e" "{\"a\":}\n\x1e" "2", stream_format::json_sequence);
        auto first = stream.next();
        check(!first.has_value(), "sequence first malformed");
        expect_error(stream.error(), 6, error_code::syntax, 1, 7, "/0",
                     "unexpected token", "sequence malformed first");
      }
      {
        document_stream stream =
            parse_many("\x1e" "1\n\x1e" "2\nx", stream_format::json_sequence);
        check(stream.next().has_value(), "sequence doc 1");
        check(stream.next().has_value(), "sequence doc 2");
        auto third = stream.next();
        check(!third.has_value(), "sequence trailing invalid text");
        expect_error(stream.error(), 6, error_code::syntax, 3, 1, "/2",
                     "expected record separator (0x1E) before JSON text",
                     "sequence trailing non-rs");
      }
    }};

// @test stream.iterator.range_for
[[maybe_unused]] static const registrar test_stream_iterator_range_for{
    "stream.iterator.range_for", [] {
      const std::string input = "{\"a\":1}\n[2,3]\n\"txt\"\n";
      document_stream stream =
          parse_many(input, stream_format::whitespace_delimited);
      std::vector<std::size_t> indices;
      std::vector<std::size_t> offsets;
      std::vector<std::string> slices;
      for (auto it = stream.begin(); it != stream.end(); ++it) {
        const stream_document& doc = *it;
        indices.push_back(doc.index());
        offsets.push_back(doc.offset());
        slices.emplace_back(doc.source());
      }
      check_eq(indices.size(), std::size_t{3});
      check_eq(indices[0], std::size_t{0});
      check_eq(indices[1], std::size_t{1});
      check_eq(indices[2], std::size_t{2});
      check_eq(slices[0], std::string{"{\"a\":1}"});
      check_eq(slices[1], std::string{"[2,3]"});
      check_eq(slices[2], std::string{"\"txt\""});
      check_eq(offsets[0], input.find("{\"a\":1}"));
      check_eq(offsets[1], input.find("[2,3]"));
      check_eq(offsets[2], input.find("\"txt\""));
      check(stream.at_end(), "explicit iterator reaches end");

      document_stream arrow_stream = parse_many("1 2");
      auto it = arrow_stream.begin();
      check(it != arrow_stream.end(), "arrow iterator not end");
      check_eq(it->source(), std::string_view{"1"});
      check_eq(it->get<int>().value_or(-1), 1);
      ++it;
      check_eq(it->source(), std::string_view{"2"});
      check(it->get<int>().value_or(-1) == 2, "arrow second value");
      ++it;
      check(it == arrow_stream.end(), "arrow iterator at end");
      ++it;
      check(it == arrow_stream.end(), "increment at end stays end");

      document_stream postfix_stream = parse_many("10 20");
      auto postfix = postfix_stream.begin();
      check(postfix != postfix_stream.end(), "postfix iterator start");
      auto previous = postfix++;
      check_eq((*previous).source(), std::string_view{"10"});
      check_eq((*previous).get<int>().value_or(-1), 10);
      check_eq(postfix->source(), std::string_view{"20"});
      check_eq(postfix->get<int>().value_or(-1), 20);
      auto last_previous = postfix++;
      check_eq((*last_previous).source(), std::string_view{"20"});
      check_eq((*last_previous).get<int>().value_or(-1), 20);
      check(postfix == postfix_stream.end(), "postfix reaches end");
    }};

// @test stream.iterator.errors
[[maybe_unused]] static const registrar test_stream_iterator_errors{
    "stream.iterator.errors", [] {
      const std::string input = "1\n2\n1true\n4\n";
      document_stream stream = parse_many(input);
      std::vector<std::string> slices;
      for (const stream_document& doc : stream) {
        slices.emplace_back(doc.source());
      }
      check_eq(slices.size(), std::size_t{2});
      check_eq(slices[0], std::string{"1"});
      check_eq(slices[1], std::string{"2"});
      check(stream.failed(), "range-for latched error");
      check(stream.at_end(), "range-for stopped at error");
      check(stream.error() != nullptr, "range-for error accessible");
      expect_error(stream.error(), 5, error_code::invalid_number, 3, 2, "/2",
                   "invalid number", "range-for error details");
      auto after = stream.next();
      check(!after.has_value(), "next after range error returns error");

      document_stream empty = parse_many("  \n\t");
      std::size_t count = 0;
      for (const stream_document& doc : empty) {
        static_cast<void>(doc);
        ++count;
      }
      check_eq(count, std::size_t{0});
      check(!empty.failed(), "empty range no failure");
      check(empty.error() == nullptr, "empty range no error");
      check(empty.begin() == empty.end(), "empty begin equals end");
    }};

// @test stream.document.metadata
[[maybe_unused]] static const registrar test_stream_document_metadata{
    "stream.document.metadata", [] {
      const std::string input = "  {\"a\": 42}\n [1, 2]\n";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "meta first doc");
      const stream_document& doc = **first;
      check(doc.valid(), "doc valid");
      check(static_cast<bool>(doc), "doc bool true");
      check_eq(doc.index(), std::size_t{0});
      check_eq(doc.offset(), std::size_t{2});
      check_eq(doc.source(), std::string_view{"{\"a\": 42}"});
      check_eq(doc.source().size(), std::size_t{9});
      check_eq(doc.document().input(), std::string_view{"{\"a\": 42}"});
      check_eq(doc.type(), kind::object);
      check_eq(doc.root().offset(), std::size_t{0});
      check_eq(doc.absolute_offset(0), doc.offset());
      check_eq(doc.root()["a"].offset(), std::size_t{6});
      check_eq(doc.absolute_offset(doc.root()["a"].offset()), std::size_t{8});
      check_eq(input.substr(doc.absolute_offset(6), 2),
               std::string_view{"42"});
      const std::size_t document_end = doc.offset() + doc.source().size();
      check_eq(doc.absolute_offset(doc.source().size()), document_end);
      check_eq(doc.absolute_offset(doc.source().size() + 1U), document_end);
      const std::size_t max_offset =
          std::numeric_limits<std::size_t>::max();
      check_eq(doc.absolute_offset(max_offset), document_end);
      check_eq(doc.absolute_offset(max_offset - 1U), document_end);
      check_eq(doc.absolute_offset(max_offset - 2U), document_end);

      auto second = stream.next();
      check(second.has_value() && second->has_value(), "meta second doc");
      check_eq((*second)->index(), std::size_t{1});
      check_eq((*second)->offset(), input.find("[1, 2]"));
      check_eq((*second)->source(), std::string_view{"[1, 2]"});
      check_eq((*second)->get_path<int>("/1").value_or(-1), 2);
      check_eq((*second)->root().size(), std::size_t{2});
    }};

// @test stream.document.dynamic_access
[[maybe_unused]] static const registrar test_stream_document_dynamic_access{
    "stream.document.dynamic_access", [] {
      const std::string input =
          "{\"user\":{\"name\":\"ann\",\"age\":31},\"tags\":[\"a\",\"b\"]}\n"
          "[10,20,30]\n";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "dynamic first");
      const stream_document& doc = **first;
      const auto root = doc.root();
      check(root.is_object(), "root object");
      check_eq(root["user"].key_at(0), std::string_view{"name"});
      check_eq(root["user"]["name"].as_string(), std::string_view{"ann"});
      check_eq(root["user"]["age"].as_int64(), std::int64_t{31});
      check_eq(root["tags"].size(), std::size_t{2});
      check_eq(root["tags"][1].as_string(), std::string_view{"b"});
      check(root.contains("user"), "contains key");
      check(!root.contains("missing"), "missing key");
      auto missing = doc.get<int>("missing");
      check(!missing.has_value(), "missing get error");
      expect_error(&missing.error(), 0, error_code::missing_key, 1, 1,
                   "/0/missing", "missing key 'missing'",
                   "dynamic missing key error");
      auto wrong = root["user"]["age"].get<std::string>();
      check(!wrong.has_value(), "wrong type error");
      check_eq(wrong.error().code, error_code::type_mismatch);
      check_eq(wrong.error().offset, root["user"]["age"].offset());

      auto second = stream.next();
      check(second.has_value() && second->has_value(), "dynamic second");
      check_eq((*second)->type(), kind::array);
      auto array = (*second)->root();
      std::int64_t total = 0;
      for (const auto& element : array.elements()) {
        total += element.as_int64();
      }
      check_eq(total, std::int64_t{60});
      check_eq(array[2].as_int64(), std::int64_t{30});
    }};

// @test stream.document.typed
[[maybe_unused]] static const registrar test_stream_document_typed{
    "stream.document.typed", [] {
      const std::string input =
          "{\"id\":1,\"name\":\"one\",\"active\":true}\n"
          "{\"id\":2,\"name\":\"two\",\"active\":false}\n";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "typed first doc");
      auto direct = (*first)->get<stream_record>();
      check(direct.has_value(), "typed get<T> record");
      check_eq(direct->id, 1);
      check_eq(direct->name, std::string{"one"});
      check_eq(direct->active, true);
      auto via_to = (*first)->to<stream_record>();
      check(via_to.has_value(), "typed to<T> record");
      check_eq(via_to->id, 1);
      check_eq((*first)->get<int>("id").value_or(-1), 1);
      check_eq((*first)->get<std::string>("name").value_or(""),
               std::string{"one"});
      check_eq((*first)->get<bool>("active").value_or(false), true);
      check_eq((*first)->get_path<std::string>("/name").value_or(""),
               std::string{"one"});

      auto second = stream.next();
      check(second.has_value() && second->has_value(), "typed second doc");
      auto record = (*second)->get<stream_record>();
      check(record.has_value(), "typed second record");
      check_eq(record->id, 2);
      check_eq(record->name, std::string{"two"});
      check_eq(record->active, false);
      check(!stream.failed(), "typed stream ok");
    }};

// @test stream.document.typed_errors
[[maybe_unused]] static const registrar test_stream_document_typed_errors{
    "stream.document.typed_errors", [] {
      const std::string input =
          "{\"id\":1,\"name\":\"ok\",\"active\":true}\n"
          "{\"id\":\"bad\",\"name\":\"two\",\"active\":false}\n";
      const std::size_t second_start = input.find('\n') + 1;
      const std::size_t bad_offset = input.find("\"bad\"");
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "typed error first ok");
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "typed error second ok");
      auto bad = (*second)->get<stream_record>();
      check(!bad.has_value(), "typed bad integer rejected");
      check_eq(bad.error().code, error_code::type_mismatch);
      check_eq(bad.error().offset, bad_offset);
      check_eq(bad.error().line, std::uint32_t{2});
      check_eq(bad.error().column,
               static_cast<std::uint32_t>(bad_offset - second_start + 1));
      check_eq(std::string_view{bad.error().path}, "/1/id");
      check_eq(std::string_view{bad.error().message},
               "field 'id': expected integer");

      auto keyed = (*second)->get<int>("name");
      check(!keyed.has_value(), "typed keyed mismatch");
      check_eq(keyed.error().code, error_code::type_mismatch);
      check_eq(keyed.error().offset, input.find("\"two\""));
      check_eq(std::string_view{keyed.error().path}, "/1/name");
      check_eq(std::string_view{keyed.error().message}, "expected integer");

      auto missing = (*second)->get<int>("missing");
      check(!missing.has_value(), "typed missing field");
      check_eq(missing.error().code, error_code::missing_key);
      check_eq(missing.error().offset, second_start);
      check_eq(missing.error().line, std::uint32_t{2});
      check_eq(missing.error().column, std::uint32_t{1});
      check_eq(std::string_view{missing.error().path}, "/1/missing");
      check_eq(std::string_view{missing.error().message},
               "missing key 'missing'");

      auto pointer = (*second)->get_path<int>("/id/extra");
      check(!pointer.has_value(), "typed pointer into scalar");
      check_eq(pointer.error().code, error_code::type_mismatch);
      check_eq(pointer.error().offset, bad_offset);
      check_eq(std::string_view{pointer.error().path}, "/1/id/extra");
      check_eq(std::string_view{pointer.error().message},
               "pointer step into scalar value");

      auto overflow = parse_many("999999999999999999999999\n").next();
      check(overflow.has_value() && overflow->has_value(), "overflow doc");
      auto big = (*overflow)->get<std::int64_t>();
      check(!big.has_value(), "int64 overflow");
      check_eq(big.error().code, error_code::out_of_range);
      check_eq(big.error().offset, std::size_t{0});
      check_eq(std::string_view{big.error().path}, "/0");
      check_eq(std::string_view{big.error().message}, "integer out of range");
    }};

// @test stream.document.pointer_paths
[[maybe_unused]] static const registrar test_stream_document_pointer_paths{
    "stream.document.pointer_paths", [] {
      const std::string input =
          "{\"a\":{\"b\":1}} {\"a\":{\"b\":2}}";
      const std::size_t second_start = input.find('{', input.find(' '));
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "pointer path first");
      auto second = stream.next();
      check(second.has_value() && second->has_value(),
            "pointer path second");

      auto first_bad = (*first)->get_path<int>("a/b");
      check(!first_bad.has_value(), "non-slash pointer first rejected");
      check_eq(first_bad.error().code, error_code::invalid_pointer);
      check_eq(std::string_view{first_bad.error().path}, "/0/a/b");
      check_eq(first_bad.error().offset, std::size_t{0});
      check_eq(first_bad.error().line, std::uint32_t{1});
      check_eq(first_bad.error().column, std::uint32_t{1});
      check_eq(std::string_view{first_bad.error().message},
               "pointer must start with '/'");

      auto second_bad = (*second)->get_path<int>("foo");
      check(!second_bad.has_value(), "non-slash pointer second rejected");
      check_eq(second_bad.error().code, error_code::invalid_pointer);
      check_eq(std::string_view{second_bad.error().path}, "/1/foo");
      check_eq(second_bad.error().offset, second_start);
      check_eq(second_bad.error().line, std::uint32_t{1});
      check_eq(second_bad.error().column,
               static_cast<std::uint32_t>(second_start + 1));
      check_eq(std::string_view{second_bad.error().message},
               "pointer must start with '/'");

      check_eq((*second)->get_path<int>("/a/b").value_or(-1), 2);
      auto missing = (*second)->get_path<int>("/a/missing");
      check(!missing.has_value(), "missing pointer key rejected");
      check_eq(missing.error().code, error_code::missing_key);
      check_eq(std::string_view{missing.error().path}, "/1/a/missing");
    }};

// @test stream.document.typed_struct_errors
[[maybe_unused]] static const registrar test_stream_document_typed_struct_errors{
    "stream.document.typed_struct_errors", [] {
      const std::string input =
          "{\"id\":1,\"name\":\"ok\",\"active\":true}\n"
          "{\"id\":2,\"active\":false}\n";
      document_stream stream = parse_many(input);
      check(stream.next().has_value(), "struct error doc 1");
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "struct error doc 2");
      auto missing = (*second)->get<stream_record>();
      check(!missing.has_value(), "missing reflected field");
      check_eq(missing.error().code, error_code::missing_field);
      check_eq(missing.error().offset, input.find("{\"id\":2"));
      check_eq(missing.error().line, std::uint32_t{2});
      check_eq(missing.error().column, std::uint32_t{1});
      check_eq(std::string_view{missing.error().path}, "/1/name");
      check_eq(std::string_view{missing.error().message},
               "missing field 'name'");

      const std::string nested_input =
          "{\"id\":1,\"name\":\"ok\",\"active\":\"yes\"}\n";
      document_stream nested = parse_many(nested_input);
      auto doc = nested.next();
      check(doc.has_value() && doc->has_value(), "nested error doc");
      auto bad = (*doc)->get<stream_record>();
      check(!bad.has_value(), "nested reflected type error");
      check_eq(bad.error().code, error_code::type_mismatch);
      check_eq(bad.error().offset, std::size_t{29});
      check(bad.error().line == 1 && bad.error().column == 30,
            "nested reflected line column");
      check_eq(std::string_view{bad.error().path}, "/0/active");
      check_eq(std::string_view{bad.error().message},
               "field 'active': expected boolean");
    }};

// @test stream.document.string_view
[[maybe_unused]] static const registrar test_stream_document_string_view{
    "stream.document.string_view", [] {
      const std::string input = "\"plain\" \"esc\\tape\"\n";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "string_view first");
      auto plain = (*first)->get<std::string_view>();
      check(plain.has_value(), "string_view plain get");
      check_eq(*plain, std::string_view{"plain"});
      check_eq(plain->data(), input.data() + 1);
      check_eq((*first)->get<std::string_view>("").has_value(), false);

      auto second = stream.next();
      check(second.has_value() && second->has_value(), "string_view second");
      auto escaped = (*second)->get<std::string_view>();
      check(escaped.has_value(), "string_view escaped get");
      check_eq(*escaped, std::string_view{"esc\tape"});
      check_eq((*first)->get<std::string_view>().value_or(""),
               std::string_view{"plain"});
      check_eq((*second)->source(), std::string_view{"\"esc\\tape\""});
    }};

// @test stream.owning.basic
[[maybe_unused]] static const registrar test_stream_owning_basic{
    "stream.owning.basic", [] {
      owning_document_stream owned =
          parse_many_owning("1\n2\n{\"id\":3,\"name\":\"three\",\"active\":"
                            "true}\n",
                            stream_format::newline_delimited);
      check_eq(owned.input(),
               std::string_view{
                   "1\n2\n{\"id\":3,\"name\":\"three\",\"active\":true}\n"});
      check(!owned.empty(), "owned stream not empty");
      check_eq(owned.options().format, stream_format::newline_delimited);
      std::vector<std::string> slices;
      for (const stream_document& doc : owned) {
        slices.emplace_back(doc.source());
      }
      check_eq(slices.size(), std::size_t{3});
      check_eq(slices[0], std::string{"1"});
      check_eq(slices[1], std::string{"2"});
      check_eq(slices[2],
               std::string{"{\"id\":3,\"name\":\"three\",\"active\":true}"});
      check(!owned.failed(), "owned stream ok");
      check(owned.at_end(), "owned stream ended");

      owning_document_stream empty = parse_many_owning("");
      check(empty.empty(), "owned empty stream");
      auto next = empty.next();
      check(next.has_value() && !next->has_value(), "owned empty next");
      check(empty.input().empty(), "owned empty input");

      owning_document_stream direct{std::string{"1 2"}};
      check_eq(direct.size(), std::size_t{3});
      check(direct.next().has_value(), "owned direct doc 1");
      check(direct.next().has_value(), "owned direct doc 2");
      auto end = direct.next();
      check(end.has_value() && !end->has_value(), "owned direct end");
      check(direct.stream().at_end(), "owned direct stream at end");
    }};

// @test stream.owning.moves
[[maybe_unused]] static const registrar test_stream_owning_moves{
    "stream.owning.moves", [] {
      auto make_owned = []() {
        return parse_many_owning(std::string{"\"alpha\""});
      };
      owning_document_stream returned = make_owned();
      auto doc = returned.next();
      check(doc.has_value() && doc->has_value(), "returned owned doc");
      check_eq((*doc)->source(), std::string_view{"\"alpha\""});
      check_eq((*doc)->get<std::string>().value_or(""), std::string{"alpha"});
      check_eq((*doc)->offset(), std::size_t{0});
      auto end = returned.next();
      check(end.has_value() && !end->has_value(), "returned owned end");

      owning_document_stream source =
          parse_many_owning("{\"id\":7,\"name\":\"seven\",\"active\":true} ");
      owning_document_stream moved = std::move(source);
      std::vector<stream_record> records;
      for (const stream_document& item : moved) {
        auto record = item.get<stream_record>();
        if (!record) {
          fail("moved owning typed get failed");
        }
        records.push_back(std::move(*record));
      }
      check_eq(records.size(), std::size_t{1});
      check_eq(records[0].id, 7);
      check_eq(records[0].name, std::string{"seven"});
      check(moved.at_end(), "iterated moved stream at end");

      owning_document_stream target;
      target = parse_many_owning(
          std::string{"{\"id\":7,\"name\":\"seven\",\"active\":true}"});
      auto moved_doc = target.next();
      check(moved_doc.has_value() && moved_doc->has_value(),
            "move-assigned owned doc");
      check_eq((*moved_doc)->source(),
               std::string_view{"{\"id\":7,\"name\":\"seven\",\"active\":true}"});
      check_eq((*moved_doc)->get<std::string>("name").value_or(""),
               std::string{"seven"});

      owning_document_stream small = parse_many_owning(std::string{"\"xy\""});
      owning_document_stream small_moved = std::move(small);
      auto small_doc = small_moved.next();
      check(small_doc.has_value() && small_doc->has_value(),
            "sso owned doc after move");
      check_eq((*small_doc)->source(), std::string_view{"\"xy\""});
      check_eq((*small_doc)->get<std::string>().value_or(""),
               std::string{"xy"});
    }};

// @test stream.owning.move_stability
[[maybe_unused]] static const registrar test_stream_owning_move_stability{
    "stream.owning.move_stability", [] {
      {
        auto make_moved = [] {
          owning_document_stream source = parse_many_owning(std::string{
              "\"sso\" {\"nested\":[1,\"deep\"]} \"tail\""});
          auto first = source.next();
          auto second = source.next();
          auto third = source.next();
          if (!first.has_value() || !first->has_value() ||
              !second.has_value() || !second->has_value() ||
              !third.has_value() || !third->has_value()) {
            fail("owning move setup failed");
          }
          owning_document_stream moved = std::move(source);
          return std::tuple{std::move(moved), std::move(**first),
                            std::move(**second), std::move(**third)};
        };
        auto [moved, first_doc, second_doc, third_doc] = make_moved();
        check_eq(first_doc.source(), std::string_view{"\"sso\""});
        check_eq(first_doc.get<std::string>().value_or(""),
                 std::string{"sso"});
        check_eq(first_doc.get<std::string_view>().value_or(""),
                 std::string_view{"sso"});
        check_eq(second_doc.source(),
                 std::string_view{"{\"nested\":[1,\"deep\"]}"});
        check_eq(second_doc.get_path<int>("/nested/0").value_or(-1), 1);
        check_eq(second_doc.get_path<std::string>("/nested/1").value_or(""),
                 std::string{"deep"});
        auto nested_view =
            second_doc.get_path<std::string_view>("/nested/1");
        check(nested_view.has_value(), "nested string_view survives move");
        check_eq(*nested_view, std::string_view{"deep"});
        check_eq(third_doc.get<std::string>().value_or(""),
                 std::string{"tail"});
        check_eq(moved.input(),
                 std::string_view{
                     "\"sso\" {\"nested\":[1,\"deep\"]} \"tail\""});
        auto finished = moved.next();
        check(finished.has_value() && !finished->has_value(),
              "moved stream ends after consumed docs");
      }

      {
        auto make_long_moved = [] {
          std::string text(256, 'L');
          std::string input = "\"" + text + "\"";
          owning_document_stream source =
              parse_many_owning(std::move(input));
          auto parsed = source.next();
          if (!parsed.has_value() || !parsed->has_value()) {
            fail("long owning setup failed");
          }
          stream_document doc = std::move(**parsed);
          owning_document_stream moved = std::move(source);
          return std::tuple{std::move(moved), std::move(doc)};
        };
        auto [moved, doc] = make_long_moved();
        const std::string long_expected(256, 'L');
        check_eq(doc.get<std::string>().value_or(""), long_expected);
        check_eq(doc.get<std::string_view>().value_or(""),
                 std::string_view{long_expected});
        check_eq(moved.stream().position(), std::size_t{258});
      }

      {
        owning_document_stream target =
            parse_many_owning(std::string{"0"});
        stream_document saved;
        owning_document_stream source =
            parse_many_owning(std::string{"\"ab\" \"cd\""});
        auto first = source.next();
        if (!first.has_value() || !first->has_value()) {
          fail("move assignment setup failed");
        }
        saved = std::move(**first);
        target = std::move(source);
        check_eq(target.input(), std::string_view{"\"ab\" \"cd\""});
        check_eq(saved.source(), std::string_view{"\"ab\""});
        check_eq(saved.get<std::string>().value_or(""), std::string{"ab"});
        auto second = target.next();
        check(second.has_value() && second->has_value(),
              "move-assigned stream continues");
        check_eq((*second)->source(), std::string_view{"\"cd\""});
        check_eq((*second)->get<std::string>().value_or(""),
                 std::string{"cd"});
        owning_document_stream* target_alias = &target;
        target = std::move(*target_alias);
        check_eq(target.input(), std::string_view{"\"ab\" \"cd\""});
      }

      {
        owning_document_stream self =
            parse_many_owning(std::string{"\"x\" \"y\""});
        auto first = self.next();
        if (!first.has_value() || !first->has_value()) {
          fail("self move setup failed");
        }
        owning_document_stream* alias = &self;
        self = std::move(*alias);
        check_eq(self.input(), std::string_view{"\"x\" \"y\""});
        check_eq((*first)->get<std::string>().value_or(""), std::string{"x"});
        auto second = self.next();
        check(second.has_value() && second->has_value(),
              "self-moved stream continues");
        check_eq((*second)->source(), std::string_view{"\"y\""});
      }
    }};

// @test stream.owning.document_input_ownership
[[maybe_unused]] static const registrar test_stream_owning_document_input_ownership{
    "stream.owning.document_input_ownership", [] {
      owning_document_stream target =
          parse_many_owning(std::string{"\"old\" \"tail\""});
      auto old_next = target.next();
      check(old_next.has_value() && old_next->has_value(),
            "owning old target setup");
      if (!old_next || !old_next->has_value()) {
        return;
      }
      stream_document saved = std::move(**old_next);
      const value saved_root = saved.root();
      const std::string_view saved_raw = saved_root.raw();
      check_eq(saved_raw, std::string_view{"\"old\""});

      owning_document_stream replacement =
          parse_many_owning(std::string{"\"new\""});
      target = std::move(replacement);
      check(saved.valid(), "overwritten target document remains valid");
      check_eq(saved.source(), std::string_view{"\"old\""});
      check_eq(saved.get<std::string>().value_or(""), std::string{"old"});
      auto saved_view = saved.get<std::string_view>();
      check(saved_view.has_value(), "overwritten target string view");
      if (saved_view) {
        check_eq(*saved_view, std::string_view{"old"});
      }
      check(saved_root.valid(), "overwritten target root handle valid");
      check_eq(saved_root.as_string(), std::string_view{"old"});
      check_eq(saved_raw, std::string_view{"\"old\""});
      auto next = target.next();
      check(next.has_value() && next->has_value(), "replacement document");
      if (next && next->has_value()) {
        check_eq((*next)->get<std::string>().value_or(""),
                 std::string{"new"});
      }

      stream_document survivor;
      {
        owning_document_stream scoped =
            parse_many_owning(std::string{"{\"kept\":\"alive\"}"});
        auto parsed = scoped.next();
        check(parsed.has_value() && parsed->has_value(),
              "owning scoped setup");
        if (!parsed || !parsed->has_value()) {
          return;
        }
        survivor = std::move(**parsed);
      }
      check(survivor.valid(), "document survives owning stream destruction");
      check_eq(survivor.source(),
               std::string_view{"{\"kept\":\"alive\"}"});
      check_eq(survivor.get<std::string>("kept").value_or(""),
               std::string{"alive"});
      auto kept_view = survivor.get<std::string_view>("kept");
      check(kept_view.has_value() && *kept_view == "alive",
            "survivor string_view remains readable");
    }};

// @test stream.owning.formats
[[maybe_unused]] static const registrar test_stream_owning_formats{
    "stream.owning.formats", [] {
      owning_document_stream commas = parse_many_owning(
          std::string{"1, 2, 3"}, stream_format::comma_delimited);
      std::vector<int> comma_values;
      for (const stream_document& doc : commas) {
        comma_values.push_back(doc.get<int>().value_or(-1));
      }
      check_eq(comma_values.size(), std::size_t{3});
      check_eq(comma_values[0], 1);
      check_eq(comma_values[1], 2);
      check_eq(comma_values[2], 3);

      owning_document_stream array = parse_many_owning(
          std::string{"[4,5]"}, stream_format::comma_delimited_array);
      std::vector<int> array_values;
      for (const stream_document& doc : array) {
        array_values.push_back(doc.get<int>().value_or(-1));
      }
      check_eq(array_values.size(), std::size_t{2});
      check_eq(array_values[0], 4);
      check_eq(array_values[1], 5);

      parse_options options;
      options.max_depth = 1;
      owning_document_stream deep = parse_many_owning(
          std::string{"[[1]]"}, stream_format::whitespace_delimited, options);
      auto bad = deep.next();
      check(!bad.has_value(), "owned max depth failure");
      check(deep.failed(), "owned failure latched");
      check(deep.error() != nullptr, "owned error present");
      check_eq(deep.error()->code, error_code::max_depth);
      expect_error(deep.error(), 1, error_code::max_depth, 1, 2, "/0",
                   "maximum nesting depth exceeded", "owned depth details");

      owning_document_stream sequence = parse_many_owning(
          std::string{"\x1e" "1\n\x1e" "2"}, stream_format::json_sequence);
      auto first = sequence.next();
      check(first.has_value() && first->has_value(), "owned sequence doc 1");
      check_eq((*first)->offset(), std::size_t{1});
      auto second = sequence.next();
      check(second.has_value() && second->has_value(), "owned sequence doc 2");
      check_eq((*second)->offset(), std::size_t{4});
      check_eq((*second)->get<int>().value_or(-1), 2);
    }};

// @test stream.typed.collection
[[maybe_unused]] static const registrar test_stream_typed_collection{
    "stream.typed.collection", [] {
      const std::string input =
          "{\"id\":1,\"name\":\"a\",\"active\":true}\n"
          "{\"id\":2,\"name\":\"b\",\"active\":false}\n"
          "{\"id\":3,\"name\":\"c\",\"active\":true}\n";
      auto records = parse_many_typed<stream_record>(input);
      check(records.has_value(), "parse_many_typed records");
      check_eq(records->size(), std::size_t{3});
      check_eq((*records)[0].id, 1);
      check_eq((*records)[1].name, std::string{"b"});
      check_eq((*records)[2].active, true);

      auto ints = parse_many_typed<int>("1 2 3 4");
      check(ints.has_value(), "parse_many_typed ints");
      check_eq(ints->size(), std::size_t{4});
      check_eq((*ints)[0], 1);
      check_eq((*ints)[3], 4);

      auto strings = parse_many_typed<std::string>("\"x\" \"y\"");
      check(strings.has_value(), "parse_many_typed strings");
      check_eq(strings->size(), std::size_t{2});
      check_eq((*strings)[0], std::string{"x"});
      check_eq((*strings)[1], std::string{"y"});

      auto tagged = parse_many_typed<stream_tagged>(
          "[{\"id\":9,\"tags\":[\"p\",\"q\"]}]",
          stream_format::comma_delimited_array);
      check(tagged.has_value(), "parse_many_typed array format");
      check_eq(tagged->size(), std::size_t{1});
      check_eq((*tagged)[0].id, 9);
      check_eq((*tagged)[0].tags.size(), std::size_t{2});
      check_eq((*tagged)[0].tags[1], std::string{"q"});

      auto empty = parse_many_typed<int>("");
      check(empty.has_value(), "parse_many_typed empty");
      check(empty->empty(), "parse_many_typed empty result");
    }};

// @test stream.typed.formats_and_errors
[[maybe_unused]] static const registrar test_stream_typed_formats_and_errors{
    "stream.typed.formats_and_errors", [] {
      auto comma = parse_many_typed<int>("1,2,3", stream_format::comma_delimited);
      check(comma.has_value(), "typed comma");
      check_eq(comma->size(), std::size_t{3});
      check_eq((*comma)[2], 3);

      auto lines = parse_many_typed<int>("10\n20\n", stream_format::newline_delimited);
      check(lines.has_value(), "typed newline");
      check_eq(lines->size(), std::size_t{2});
      check_eq((*lines)[1], 20);

      auto sequence =
          parse_many_typed<std::string>("\x1e\"a\"\n\x1e\"b\"",
                                        stream_format::json_sequence);
      check(sequence.has_value(), "typed sequence");
      check_eq(sequence->size(), std::size_t{2});
      check_eq((*sequence)[0], std::string{"a"});
      check_eq((*sequence)[1], std::string{"b"});

      parse_options duplicate_options;
      duplicate_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      stream_options options;
      options.value_options = duplicate_options;
      auto duplicate = parse_many_typed<int>("{\"a\":1,\"a\":2}", options);
      check(!duplicate.has_value(), "typed duplicate rejected");
      check_eq(duplicate.error().code, error_code::duplicate_key);
      check_eq(duplicate.error().offset, std::size_t{7});
      check_eq(std::string_view{duplicate.error().path}, "/0");

      const std::string bad_input =
          "{\"id\":1,\"name\":\"a\",\"active\":true}\n"
          "{\"id\":\"oops\",\"name\":\"b\",\"active\":false}\n";
      auto bad = parse_many_typed<stream_record>(bad_input);
      check(!bad.has_value(), "typed record error propagated");
      check_eq(bad.error().code, error_code::type_mismatch);
      check_eq(bad.error().offset, bad_input.find("\"oops\""));
      check_eq(bad.error().line, std::uint32_t{2});
      check_eq(std::string_view{bad.error().path}, "/1/id");
      check_eq(std::string_view{bad.error().message},
               "field 'id': expected integer");

      auto malformed = parse_many_typed<int>("1 2 x");
      check(!malformed.has_value(), "typed malformed second value");
      check_eq(malformed.error().code, error_code::invalid_literal);
      check_eq(malformed.error().offset, std::size_t{4});
      check_eq(std::string_view{malformed.error().path}, "/2");
    }};

// @test stream.options.overloads
[[maybe_unused]] static const registrar test_stream_options_overloads{
    "stream.options.overloads", [] {
      stream_options options;
      check_eq(options.format, stream_format::whitespace_delimited);
      check_eq(options.value_options.max_depth, std::size_t{512});
      check(options.value_options.validate_utf8, "default utf8 true");
      check(!options.value_options.allow_trailing, "default trailing false");
      check(options.value_options.duplicates ==
                reflect::engine::format::duplicate_keys::last_wins,
            "default duplicate policy");

      auto stream = parse_many("1, 2", stream_format::comma_delimited);
      check_eq(stream.options().format, stream_format::comma_delimited);
      check_eq(stream.options().value_options.max_depth, std::size_t{512});
      check(!stream.failed(), "format overload has no eager failure");
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "comma format overload");
      check_eq((*first)->source(), std::string_view{"1"});
      check_eq((*first)->get<int>().value_or(-1), 1);
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "comma format second");
      check_eq((*second)->source(), std::string_view{"2"});
      auto end = stream.next();
      check(end.has_value() && !end->has_value(), "comma format end");
      check(stream.at_end(), "comma format at end");

      stream_options custom;
      custom.format = stream_format::newline_delimited;
      custom.value_options.max_depth = 1;
      auto custom_stream = parse_many("[]\n[1]\n[[2]]\n", custom);
      check(custom_stream.options().format ==
                stream_format::newline_delimited,
            "custom stream options stored");
      check(custom_stream.options().value_options.max_depth == 1,
            "custom parse options stored");
      check(custom_stream.next().has_value(), "custom line 1 ok");
      check(custom_stream.next().has_value(), "custom line 2 ok");
      auto bad = custom_stream.next();
      check(!bad.has_value(), "custom line 3 exceeds depth");
      expect_error(custom_stream.error(), 8, error_code::max_depth, 3, 2,
                   "/2", "maximum nesting depth exceeded",
                   "custom depth failure on third line");
    }};

// @test stream.lifetime.moves
[[maybe_unused]] static const registrar test_stream_lifetime_moves{
    "stream.lifetime.moves", [] {
      document_stream original = parse_many("1 2 3");
      document_stream moved = std::move(original);
      std::vector<std::string> slices;
      for (const stream_document& doc : moved) {
        slices.emplace_back(doc.source());
      }
      check_eq(slices.size(), std::size_t{3});
      check_eq(slices[0], std::string{"1"});
      check_eq(slices[2], std::string{"3"});

      document_stream assigned = parse_many("\"a\"");
      assigned = parse_many("true false");
      std::vector<std::string> assigned_slices;
      for (const stream_document& doc : assigned) {
        assigned_slices.emplace_back(doc.source());
      }
      check_eq(assigned_slices.size(), std::size_t{2});
      check_eq(assigned_slices[0], std::string{"true"});
      check_eq(assigned_slices[1], std::string{"false"});
    }};

// @test stream.lifetime.document_move
[[maybe_unused]] static const registrar test_stream_lifetime_document_move{
    "stream.lifetime.document_move", [] {
      const std::string input = "{\"a\":1}\n{\"b\":2}\n";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "move first parsed");
      stream_document moved_doc = std::move(**first);
      check(moved_doc.valid(), "moved doc valid");
      check_eq(moved_doc.source(), std::string_view{"{\"a\":1}"});
      check_eq(moved_doc.offset(), std::size_t{0});
      check_eq(moved_doc.get<int>("a").value_or(0), 1);
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "move second parsed");
      check_eq(moved_doc.get<int>("a").value_or(0), 1);
      check_eq((*second)->get<int>("b").value_or(0), 2);
      stream_document assigned_doc;
      check(!assigned_doc.valid(), "default stream_document invalid");
      check(!static_cast<bool>(assigned_doc), "default bool false");
      assigned_doc = std::move(moved_doc);
      check(assigned_doc.valid(), "move assigned doc valid");
      check_eq(assigned_doc.get<int>("a").value_or(0), 1);
      check_eq(assigned_doc.source(), std::string_view{"{\"a\":1}"});
    }};

// @test stream.api.top_level_aliases
[[maybe_unused]] static const registrar test_stream_api_top_level_aliases{
    "stream.api.top_level_aliases", [] {
      reflect::json::stream_format format =
          reflect::json::stream_format::whitespace_delimited;
      reflect::json::stream_options options;
      options.format = format;
      reflect::json::document_stream stream =
          reflect::json::parse_many("1 2", options);
      reflect::json::stream_document saved;
      std::size_t count = 0;
      auto next = stream.next();
      check(next.has_value() && next->has_value(), "alias first");
      saved = std::move(**next);
      check_eq(saved.get<int>().value_or(-1), 1);
      ++count;
      auto second = stream.next();
      check(second.has_value() && second->has_value(), "alias second");
      ++count;
      check_eq(count, std::size_t{2});

      reflect::json::owning_document_stream owned =
          reflect::json::parse_many_owning(std::string{"7"}, format);
      auto owned_next = owned.next();
      check(owned_next.has_value() && owned_next->has_value(),
            "alias owned next");
      check_eq((*owned_next)->get<int>().value_or(-1), 7);

      auto typed = reflect::json::parse_many_typed<int>("8 9");
      check(typed.has_value(), "alias typed");
      check_eq(typed->size(), std::size_t{2});
      check_eq((*typed)[1], 9);

      document_stream namespaced = reflect::json::stream::parse_many("[]");
      auto array_doc = namespaced.next();
      check(array_doc.has_value() && array_doc->has_value(), "namespaced");
      check_eq((*array_doc)->type(), kind::array);
    }};

// @test stream.framing.paths
[[maybe_unused]] static const registrar test_stream_framing_paths{
    "stream.framing.paths", [] {
      const auto fail_after_two = [](
          std::string_view input, stream_format format, std::size_t offset,
          error_code code, std::uint32_t line, std::uint32_t column,
          std::string_view message, std::string_view what) {
        document_stream stream = parse_many(input, format);
        auto first = stream.next();
        auto second = stream.next();
        check(first.has_value() && first->has_value() &&
                  second.has_value() && second->has_value(),
              std::string{what} + ": first two docs expected");
        auto third = stream.next();
        check(!third.has_value(), std::string{what} + ": failure expected");
        expect_error(stream.error(), offset, code, line, column, "/2",
                     message, what);
      };
      fail_after_two("1 2,3", stream_format::whitespace_delimited, 3,
                     error_code::syntax, 1, 4,
                     "expected whitespace between JSON values",
                     "whitespace framing next index");
      fail_after_two("1,2,}", stream_format::comma_delimited, 4,
                     error_code::syntax, 1, 5, "expected JSON value",
                     "comma framing next index");
      fail_after_two("1\n2 3\n", stream_format::newline_delimited, 4,
                     error_code::syntax, 2, 3,
                     "expected newline after JSON value",
                     "newline framing next index");
      fail_after_two("[1,2,", stream_format::comma_delimited_array, 5,
                     error_code::unexpected_eof, 1, 6,
                     "unexpected end of input after ','",
                     "array framing next index");
    }};

// @test stream.errors.repeat_and_end
[[maybe_unused]] static const registrar test_stream_errors_repeat_and_end{
    "stream.errors.repeat_and_end", [] {
      const std::string input = "1\n,2";
      document_stream stream = parse_many(input);
      auto first = stream.next();
      check(first.has_value() && first->has_value(), "repeat first ok");
      auto failure = stream.next();
      check(!failure.has_value(), "repeat failure");
      expect_error(stream.error(), 2, error_code::syntax, 2, 1, "/1",
                   "expected JSON value", "comma without value fails");
      for (int i = 0; i < 3; ++i) {
        auto again = stream.next();
        check(!again.has_value(), "repeated next remains error");
        check(stream.failed(), "repeated failed latch");
        check(stream.at_end(), "repeated at end");
      }
    }};

// @test stream.boundary.chunks
[[maybe_unused]] static const registrar test_stream_boundary_chunks{
    "stream.boundary.chunks", [] {
      const auto check_stream =
          [](std::string_view input, const stream_options& options,
             const std::vector<std::string>& expected,
             std::string_view what) {
            document_stream stream = parse_many(input, options);
            std::size_t index = 0;
            std::size_t cursor = 0;
            for (const stream_document& doc : stream) {
              if (index >= expected.size()) {
                fail(std::string{what} + ": unexpected extra document");
              }
              const std::string_view want = expected[index];
              if (doc.source() != want || doc.index() != index) {
                fail(std::string{what} + ": document " +
                     std::to_string(index) + " mismatch: got slice=" +
                     quote(doc.source()) + " index=" +
                     std::to_string(doc.index()));
              }
              const std::size_t found = input.find(want, cursor);
              if (found == std::string_view::npos ||
                  doc.offset() != found) {
                fail(std::string{what} + ": document " +
                     std::to_string(index) + " offset mismatch");
              }
              cursor = found + want.size();
              ++index;
            }
            if (stream.failed()) {
              fail(std::string{what} + ": stream failed: " +
                   reflect::test::describe(*stream.error()));
            }
            check_eq(index, expected.size());
            check(stream.at_end(), "boundary stream ended");
          };

      stream_options newline;
      newline.format = stream_format::newline_delimited;
      stream_options whitespace;
      for (std::size_t pad = 0; pad < 72; ++pad) {
        std::string doc1 = "{\"k\":\"";
        doc1.append(pad, 'a');
        doc1 += "\\\"q\\\\b\",\"n\":";
        doc1 += std::to_string(pad);
        doc1 += ",\"a\":[1,2,{\"z\":true}]}";
        std::string doc2 = "[";
        doc2.append(pad % 5, ' ');
        doc2 += "1,2,3]";
        std::string doc3 = "\"";
        doc3.append(pad, 'b');
        doc3 += "\\n\\u00e9\"";
        std::string doc4 = std::to_string(pad);

        std::string input = " \t";
        input += doc1;
        input += "   \r\n \t\n";
        input += "  ";
        input += doc2;
        input += "\r\n";
        input += doc3;
        input += "\n";
        input += doc4;
        input += " \t\r";
        const std::vector<std::string> expected{doc1, doc2, doc3, doc4};
        check_stream(input, newline, expected, "newline boundary chunks");

        std::string ws_input = doc1;
        ws_input += " \t\n";
        ws_input += doc2;
        ws_input += "\r\n  ";
        ws_input += doc3;
        ws_input += "\t";
        ws_input += doc4;
        check_stream(ws_input, whitespace, expected,
                     "whitespace boundary chunks");

        document_stream parsed = parse_many(input, newline);
        auto first = parsed.next();
        if (!first || !*first) {
          fail("boundary first document missing");
        }
        auto number = (*first)->get<int>("n");
        if (!number || *number != static_cast<int>(pad)) {
          fail("boundary first document field mismatch");
        }
      }

      const std::string long_gap(200, ' ');
      const std::string long_tabs(130, '\t');
      std::string spaced = "1";
      spaced += long_gap;
      spaced += "\r\n\n";
      spaced += long_tabs;
      spaced += "[true]";
      spaced += long_tabs;
      check_stream(spaced, whitespace, {"1", "[true]"}, "long ws gap");
      check_stream(spaced, newline, {"1", "[true]"}, "long nl ws gap");

      const std::string long_doc =
          "{\"payload\":\"" + std::string(300, 'x') + "\\\"t\\\\u\"}";
      stream_options comma;
      comma.format = stream_format::comma_delimited;
      check_stream("1 , " + long_doc + " , [2,3]", comma,
                   {"1", long_doc, "[2,3]"}, "comma boundary chunks");
      stream_options array;
      array.format = stream_format::comma_delimited_array;
      check_stream("[ \n" + long_doc + " , [1,2] , 4 ]", array,
                   {long_doc, "[1,2]", "4"}, "array boundary chunks");
      stream_options sequence;
      sequence.format = stream_format::json_sequence;
      check_stream("\x1e " + long_doc + "\n\x1e\t[1]\n", sequence,
                   {long_doc, "[1]"}, "sequence boundary chunks");
    }};

// @test stream.boundary.malformed
[[maybe_unused]] static const registrar test_stream_boundary_malformed{
    "stream.boundary.malformed", [] {
      const std::size_t targets[] = {63, 64, 65, 126, 127, 128, 191, 192};
      stream_options newline;
      newline.format = stream_format::newline_delimited;
      for (const std::size_t target : targets) {
        std::string raw = "{\"s\":\"";
        raw.append(target - raw.size(), 'a');
        raw.push_back('\n');
        raw += "\"}\n";
        document_stream raw_stream = parse_many(raw, newline);
        auto raw_next = raw_stream.next();
        check(!raw_next.has_value(), "raw lf string rejected");
        expect_error(raw_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "raw lf in string boundary");

        std::string escaped = "{\"s\":\"";
        escaped.append(target - 1 - escaped.size(), 'a');
        escaped += "\\\n\"}\n";
        document_stream escaped_stream = parse_many(escaped, newline);
        auto escaped_next = escaped_stream.next();
        check(!escaped_next.has_value(), "escaped lf string rejected");
        expect_error(escaped_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "backslash lf in string boundary");

        std::string doubled = "{\"s\":\"";
        doubled.append(target - 2 - doubled.size(), 'a');
        doubled += "\\\\";
        doubled.push_back('\n');
        doubled += "\"}\n";
        document_stream doubled_stream = parse_many(doubled, newline);
        auto doubled_next = doubled_stream.next();
        check(!doubled_next.has_value(), "doubled backslash lf rejected");
        expect_error(doubled_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "doubled backslash lf boundary");

        std::string container = "[1,";
        container.append(target - container.size(), ' ');
        container.push_back('\n');
        container += "2]\n";
        document_stream container_stream = parse_many(container, newline);
        auto container_next = container_stream.next();
        check(!container_next.has_value(), "container lf rejected");
        expect_error(container_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "container newline boundary");

        std::string later = "1\n{\"s\":\"";
        later.append(target - later.size(), 'a');
        later.push_back('\n');
        later += "\"}\n";
        document_stream later_stream = parse_many(later, newline);
        auto first = later_stream.next();
        check(first.has_value() && first->has_value(), "later first doc");
        auto second = later_stream.next();
        check(!second.has_value(), "later embedded newline rejected");
        expect_error(later_stream.error(), target, error_code::syntax, 2,
                     static_cast<std::uint32_t>(target - 1), "/1",
                     "unexpected newline inside newline_delimited document",
                     "later newline boundary");

        std::string ws_raw = "{\"s\":\"";
        ws_raw.append(target - ws_raw.size(), 'a');
        ws_raw.push_back('\n');
        ws_raw += "\"}\n";
        document_stream ws_stream = parse_many(ws_raw);
        auto ws_next = ws_stream.next();
        check(!ws_next.has_value(), "whitespace raw lf rejected");
        expect_error(ws_stream.error(), target, error_code::invalid_string, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "invalid control character in string",
                     "whitespace raw lf boundary");
      }

      document_stream literal =
          parse_many("truex\n", stream_format::newline_delimited);
      check(!literal.next().has_value(), "invalid literal before lf");
      expect_error(literal.error(), 0, error_code::invalid_literal, 1, 1, "/0",
                   "invalid literal", "literal precedence over lf");

      document_stream unclosed =
          parse_many("{\"a\":\n", stream_format::newline_delimited);
      check(!unclosed.next().has_value(), "unclosed container lf");
      expect_error(unclosed.error(), 5, error_code::syntax, 1, 6, "/0",
                   "unexpected newline inside newline_delimited document",
                   "unclosed container lf");

      {
        std::string input = "1";
        input.append(70, ' ');
        input += "2\n";
        document_stream stream = parse_many(input, newline);
        check(stream.next().has_value(), "long spaces first doc");
        check(!stream.next().has_value(), "long spaces missing newline");
        expect_error(stream.error(), 71, error_code::syntax, 1, 72, "/1",
                     "expected newline after JSON value",
                     "long spaces newline error");
      }
      {
        std::string input = "1";
        input.append(70, ' ');
        input += "2";
        stream_options comma;
        comma.format = stream_format::comma_delimited;
        document_stream stream = parse_many(input, comma);
        check(stream.next().has_value(), "long spaces comma first");
        check(!stream.next().has_value(), "long spaces missing comma");
        expect_error(stream.error(), 71, error_code::syntax, 1, 72, "/1",
                     "expected ',' between JSON values",
                     "long spaces comma error");
      }
      {
        std::string input = "1";
        input.append(100, ' ');
        input.push_back(',');
        input.append(100, ' ');
        stream_options comma;
        comma.format = stream_format::comma_delimited;
        document_stream stream = parse_many(input, comma);
        check(stream.next().has_value(), "comma eof first");
        check(!stream.next().has_value(), "comma eof trailing");
        expect_error(stream.error(), input.size(), error_code::unexpected_eof,
                     1, static_cast<std::uint32_t>(input.size() + 1), "/1",
                     "unexpected end of input after ','",
                     "long spaces comma eof");
      }
      {
        std::string input = "[1]";
        input.append(80, ' ');
        input += "x";
        stream_options array;
        array.format = stream_format::comma_delimited_array;
        document_stream stream = parse_many(input, array);
        check(stream.next().has_value(), "array first");
        check(!stream.next().has_value(), "array trailing data");
        expect_error(stream.error(), 83, error_code::trailing_data, 1, 84,
                     "/1", "trailing data after comma_delimited_array",
                     "long spaces array trailing");
      }
      {
        std::string input = "\x1e" "1";
        input.append(70, ' ');
        input += "2";
        stream_options sequence;
        sequence.format = stream_format::json_sequence;
        document_stream stream = parse_many(input, sequence);
        check(stream.next().has_value(), "sequence first");
        check(!stream.next().has_value(), "sequence missing separator");
        expect_error(stream.error(), 72, error_code::syntax, 1, 73, "/1",
                     "expected record separator (0x1E) before JSON text",
                     "long spaces sequence error");
      }
    }};

// @test stream.container.swar_boundaries
[[maybe_unused]] static const registrar test_stream_container_swar_boundaries{
    "stream.container.swar_boundaries", [] {
      const auto make_object_doc = [](std::size_t pad) {
        std::string doc = "{\"n\":";
        doc += std::to_string(pad);
        doc += ",\"pad\":\"";
        doc.append(pad, 'a');
        doc += "\",\"q\":\"";
        doc.append(pad % 13, 'b');
        doc += "\\\"}\\\\][\\n\\\"x";
        doc += "\",\"nested\":[{\"k\":\"";
        doc.append(pad % 9, 'c');
        doc += "\",\"m\":[true,{\"z\":\"";
        doc.append((pad * 3) % 17, 'd');
        doc += "\"}]},2],\"end\":null}";
        return doc;
      };
      const auto make_array_doc = [](std::size_t pad) {
        std::string doc = "[";
        doc.append(pad % 7, ' ');
        doc += "{\"s\":\"";
        doc.append(pad, 'e');
        doc += "\\\"q\\\\\"},[1,2,{\"b\":\"";
        doc.append(pad % 11, 'f');
        doc += "\"}]]";
        return doc;
      };
      const auto make_string_doc = [](std::size_t pad) {
        std::string doc = "\"";
        doc.append(pad, 'g');
        doc += "\\\"}\\\\][\\n";
        doc += "\"";
        return doc;
      };

      for (std::size_t pad = 0; pad <= 80; ++pad) {
        const std::string doc1 = make_object_doc(pad);
        const std::string doc2 = make_array_doc(pad);
        const std::string doc3 = make_string_doc(pad);
        const std::string doc4 = std::to_string(pad);

        std::string ws;
        ws += doc1;
        ws += (pad % 2 == 0 ? " \t" : "\r\n ");
        ws += doc2;
        ws += "\n";
        ws += doc3;
        ws += " \t\r\n";
        ws += doc4;
        ws += "  \t";
        expect_ok(ws, stream_format::whitespace_delimited,
                  {doc1, doc2, doc3, doc4},
                  "swar whitespace container boundaries");

        std::string nl = "\n";
        nl += doc1;
        nl += (pad % 2 == 0 ? "\r\n" : "  \t\n");
        nl += doc2;
        nl += "\n";
        nl += doc3;
        nl += "\r\n\n  ";
        nl += doc4;
        nl += "\r\n";
        expect_ok(nl, stream_format::newline_delimited,
                  {doc1, doc2, doc3, doc4},
                  "swar newline container boundaries");

        std::string comma = "  ";
        comma += doc1;
        comma += " ,\n";
        comma += doc2;
        comma += ", \t\r\n";
        comma += doc3;
        comma += "\r\n,\t";
        comma += doc4;
        comma += " \n";
        expect_ok(comma, stream_format::comma_delimited,
                  {doc1, doc2, doc3, doc4},
                  "swar comma container boundaries");

        std::string array = " [\n";
        array += doc1;
        array += " , ";
        array += doc2;
        array += ",\r\n";
        array += doc3;
        array += "\t, ";
        array += doc4;
        array += " \n] ";
        expect_ok(array, stream_format::comma_delimited_array,
                  {doc1, doc2, doc3, doc4},
                  "swar array container boundaries");

        std::string sequence = "\x1e ";
        sequence += doc1;
        sequence += "\n\x1e\t";
        sequence += doc2;
        sequence += "\r\n\x1e";
        sequence += doc3;
        sequence += "\x1e  ";
        sequence += doc4;
        sequence += "\n";
        expect_ok(sequence, stream_format::json_sequence,
                  {doc1, doc2, doc3, doc4},
                  "swar sequence container boundaries");
      }

      const std::size_t pad = 37;
      const std::string first_doc = make_object_doc(pad);
      document_stream stream =
          parse_many(first_doc, stream_format::whitespace_delimited);
      auto next = stream.next();
      if (!next || !*next) {
        fail("swar container first document missing");
      }
      check_eq((*next)->get<int>("n").value_or(-1),
               static_cast<int>(pad));
      check_eq((*next)->get_path<std::string>("/nested/0/k").value_or(""),
               std::string(pad % 9, 'c'));
      check_eq((*next)->get_path<std::string>("/nested/0/m/1/z").value_or(""),
               std::string((pad * 3) % 17, 'd'));
    }};

// @test stream.container.swar_truncated_parity
[[maybe_unused]] static const registrar test_stream_container_swar_truncated_parity{
    "stream.container.swar_truncated_parity", [] {
      const auto check_parity = [](std::string_view input,
                                   const stream_options& options,
                                   std::string_view what) {
        document_stream stream = parse_many(input, options);
        std::size_t count = 0;
        bool failed = false;
        error streamed;
        for (;;) {
          auto next = stream.next();
          if (!next) {
            streamed = next.error();
            failed = true;
            break;
          }
          if (!*next) {
            break;
          }
          ++count;
        }
        auto validated = reflect::json::validate_many(input, options);
        if (validated.has_value() != !failed) {
          fail(std::string{what} + " validity parity mismatch");
        }
        if (validated) {
          check_eq(count, *validated);
          return;
        }
        const error& got = validated.error();
        check_eq(got.offset, streamed.offset);
        check_eq(got.code, streamed.code);
        check_eq(got.line, streamed.line);
        check_eq(got.column, streamed.column);
        check(std::string_view{got.path} == std::string_view{streamed.path},
              "container parity path");
        check(std::string_view{got.message} ==
                  std::string_view{streamed.message},
              "container parity message");
      };
      const auto options_for = [](stream_format format) {
        stream_options options;
        options.format = format;
        return options;
      };

      const std::string document =
          R"doc({"a":[1,{"b":"}]\"\\"}],"c":"x"})doc";
      const stream_format formats[] = {
          stream_format::whitespace_delimited,
          stream_format::newline_delimited,
          stream_format::comma_delimited,
          stream_format::comma_delimited_array,
          stream_format::json_sequence,
      };
      for (const stream_format format : formats) {
        const stream_options options = options_for(format);
        std::string input;
        if (format == stream_format::comma_delimited_array) {
          input = "[";
          input += document;
          input += "]";
        } else if (format == stream_format::json_sequence) {
          input = "\x1e";
          input += document;
          input += "\n";
        } else {
          input = document;
        }
        expect_ok(input, options, {document},
                  "container wrapped valid document");

        const std::string_view full{document};
        for (std::size_t length = 0; length <= full.size(); ++length) {
          const std::string_view prefix = full.substr(0, length);
          std::string truncated;
          if (format == stream_format::comma_delimited_array) {
            truncated = "[";
            truncated.append(prefix);
          } else if (format == stream_format::json_sequence) {
            truncated = "\x1e";
            truncated.append(prefix);
          } else {
            truncated = prefix;
          }
          check_parity(truncated, options, "container truncated prefix");
        }
      }

      const auto make_nested = [](std::size_t depth) {
        std::string nested(depth, '[');
        nested += "\"deep\"";
        nested.append(depth, ']');
        return nested;
      };
      const std::size_t depths[] = {1,  2,  7,  8,  9,  15, 16, 17,
                                    63, 64, 65, 127, 128, 129, 256};
      for (const std::size_t depth : depths) {
        const std::string nested = make_nested(depth);
        for (const stream_format format : formats) {
          const stream_options options = options_for(format);
          std::string input;
          if (format == stream_format::comma_delimited_array) {
            input = "[";
            input += nested;
            input += "]";
          } else if (format == stream_format::json_sequence) {
            input = "\x1e";
            input += nested;
          } else {
            input = nested;
          }
          expect_ok(input, options, {nested},
                    "container deep nesting boundaries");
          auto validated = reflect::json::validate_many(input, options);
          if (!validated) {
            fail("container deep validate_many failed: " +
                 reflect::test::describe(validated.error()));
          }
          check_eq(*validated, std::size_t{1});
        }
      }

      // Duplicate-key rejection, strict UTF-8, and allow_trailing keep exact
      // container framing diagnostics and stream/validate parity.
      const std::string duplicate = "{\"o\":{\"a\":1,\"a\":2}}";
      parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      std::string invalid_utf8 = "{\"s\":\"";
      invalid_utf8.push_back(static_cast<char>(0xC3));
      invalid_utf8.push_back('(');
      invalid_utf8 += "\"}";
      const std::size_t invalid_offset = invalid_utf8.find("\xC3(");
      for (const stream_format format : formats) {
        const stream_options options = options_for(format);
        std::string dup_input;
        std::string utf8_input;
        if (format == stream_format::comma_delimited_array) {
          dup_input = "[" + duplicate + "]";
          utf8_input = "[" + invalid_utf8 + "]";
        } else if (format == stream_format::json_sequence) {
          dup_input = "\x1e" + duplicate + "\n";
          utf8_input = "\x1e" + invalid_utf8 + "\n";
        } else {
          dup_input = duplicate;
          utf8_input = invalid_utf8;
        }
        stream_options duplicate_options = options;
        duplicate_options.value_options = reject;
        check_parity(dup_input, duplicate_options,
                     "container duplicate reject parity");
        document_stream dup_stream = parse_many(dup_input, duplicate_options);
        auto dup_next = dup_stream.next();
        check(!dup_next.has_value(), "container duplicate reject error");
        check_eq(dup_stream.error()->code, error_code::duplicate_key);
        check_eq(dup_stream.error()->offset, dup_input.rfind("\"a\""));
        check_eq(std::string_view{dup_stream.error()->path},
                 std::string_view{"/0"});

        check_parity(utf8_input, options, "container strict utf8 parity");
        document_stream utf8_stream = parse_many(utf8_input, options);
        auto utf8_next = utf8_stream.next();
        check(!utf8_next.has_value(), "container strict utf8 error");
        check_eq(utf8_stream.error()->code, error_code::invalid_utf8);
        const std::size_t expected_utf8_offset =
            format == stream_format::comma_delimited_array ||
                    format == stream_format::json_sequence
                ? invalid_offset + 1
                : invalid_offset;
        check_eq(utf8_stream.error()->offset, expected_utf8_offset);

        stream_options lenient = options;
        lenient.value_options.validate_utf8 = false;
        document_stream lenient_stream = parse_many(utf8_input, lenient);
        auto lenient_next = lenient_stream.next();
        check(lenient_next.has_value() && lenient_next->has_value(),
              "container lenient utf8 accepted");
        check_eq((*lenient_next)->source(),
                 std::string_view{invalid_utf8});

        stream_options trailing = options;
        trailing.value_options.allow_trailing = true;
        std::string trailing_input;
        if (format == stream_format::comma_delimited_array) {
          trailing_input = "[{\"a\":1}]x";
        } else if (format == stream_format::json_sequence) {
          trailing_input = "\x1e{\"a\":1}x";
        } else {
          trailing_input = "{\"a\":1}x";
        }
        check_parity(trailing_input, trailing,
                     "container allow_trailing precedence parity");
      }
    }};

// @test stream.large.parity
[[maybe_unused]] static const registrar test_stream_large_parity{
    "stream.large.parity", [] {
      std::string input;
      constexpr int documents = 1500;
      input.reserve(static_cast<std::size_t>(documents) * 48);
      long long expected_sum = 0;
      for (int i = 0; i < documents; ++i) {
        if (i % 5 == 0) {
          input += "\n \t";
        }
        input += "{\"id\":";
        input += std::to_string(i);
        input += ",\"pad\":\"";
        const std::size_t pad =
            i == 500 ? std::size_t{10000}
                     : static_cast<std::size_t>((i * 29) % 200);
        input.append(pad, 'x');
        input += "\",\"flags\":[";
        input += (i % 2 == 0 ? "true" : "null");
        input += "]}";
        input += (i % 7 == 0 ? "  \r\n" : "\n");
        expected_sum += i;
      }

      document_stream stream =
          parse_many(input, stream_format::newline_delimited);
      std::size_t seen = 0;
      long long sum = 0;
      for (const stream_document& doc : stream) {
        auto id = doc.get<int>("id");
        if (!id) {
          fail("large stream id field failed");
        }
        sum += *id;
        ++seen;
      }
      check(!stream.failed(), "large stream no failure");
      check_eq(seen, static_cast<std::size_t>(documents));
      check_eq(sum, expected_sum);
      auto validated =
          reflect::json::validate_many(input, stream_format::newline_delimited);
      if (!validated) {
        fail("large stream validate_many failed");
      }
      check_eq(*validated, static_cast<std::size_t>(documents));

      std::string malformed = input + "{\"id\":1500,\"bad\":}\n";
      document_stream bad_stream =
          parse_many(malformed, stream_format::newline_delimited);
      std::size_t accepted = 0;
      for (;;) {
        auto next = bad_stream.next();
        if (!next) {
          break;
        }
        if (!*next) {
          break;
        }
        ++accepted;
      }
      check_eq(accepted, static_cast<std::size_t>(documents));
      expect_error(bad_stream.error(), malformed.size() - 2,
                   error_code::syntax, 1801, 18, "/1500",
                   "unexpected token", "large stream malformed tail");
      auto bad_validated = reflect::json::validate_many(
          malformed, stream_format::newline_delimited);
      if (bad_validated) {
        fail("large malformed validate_many unexpectedly succeeded");
      }
      const error& got = bad_validated.error();
      const error* streamed = bad_stream.error();
      check(streamed != nullptr, "large malformed stream error present");
      if (streamed != nullptr) {
        check_eq(got.offset, streamed->offset);
        check_eq(got.code, streamed->code);
        check_eq(got.line, streamed->line);
        check_eq(got.column, streamed->column);
        check(std::string_view{got.path} == std::string_view{streamed->path},
              "large malformed path parity");
        check(std::string_view{got.message} ==
                  std::string_view{streamed->message},
              "large malformed message parity");
      }
    }};

// @test stream.parity.malformed
[[maybe_unused]] static const registrar test_stream_parity_malformed{
    "stream.parity.malformed", [] {
      const auto check_parity = [](std::string_view input,
                                   const stream_options& options,
                                   std::string_view what) {
        document_stream stream = parse_many(input, options);
        std::size_t count = 0;
        bool failed = false;
        error streamed;
        for (;;) {
          auto next = stream.next();
          if (!next) {
            streamed = next.error();
            failed = true;
            break;
          }
          if (!*next) {
            break;
          }
          ++count;
        }
        auto validated = reflect::json::validate_many(input, options);
        if (validated.has_value() != !failed) {
          fail(std::string{what} + " validity parity mismatch");
        }
        if (validated) {
          check_eq(count, *validated);
          return;
        }
        const error& got = validated.error();
        check_eq(got.offset, streamed.offset);
        check_eq(got.code, streamed.code);
        check_eq(got.line, streamed.line);
        check_eq(got.column, streamed.column);
        check(std::string_view{got.path} == std::string_view{streamed.path},
              "parity path");
        check(std::string_view{got.message} ==
                  std::string_view{streamed.message},
              "parity message");
      };

      stream_options ws;
      check_parity("1 2 \"x\"", ws, "ws valid");
      check_parity("1 2 x", ws, "ws malformed third");
      check_parity("{}x", ws, "ws adjacent");
      stream_options nl;
      nl.format = stream_format::newline_delimited;
      check_parity("1\r\n2\r\n", nl, "nl valid");
      check_parity("1\r\n{\"a\":\n1}\r\n", nl, "nl embedded");
      check_parity("1\n2 3\n", nl, "nl same line");
      check_parity("1\n{\"a\":}\n", nl, "nl malformed second");
      stream_options comma;
      comma.format = stream_format::comma_delimited;
      check_parity("1, [2], true", comma, "comma valid");
      check_parity("1, [2],", comma, "comma trailing");
      check_parity("1, {\"a\":}", comma, "comma malformed");
      stream_options array;
      array.format = stream_format::comma_delimited_array;
      check_parity("[1, {\"a\":2}]", array, "array valid");
      check_parity("[1, 2, ]", array, "array trailing comma");
      check_parity("[1 2]", array, "array missing comma");
      check_parity("[1] x", array, "array trailing data");
      stream_options sequence;
      sequence.format = stream_format::json_sequence;
      check_parity("\x1e" "1\n\x1e" "{\"a\":2}\n", sequence,
                   "sequence valid");
      check_parity("\x1e" "1\n\x1e" "truex\n", sequence,
                   "sequence malformed second");
      check_parity("1", sequence, "sequence missing prefix");

      parse_options depth;
      depth.max_depth = 1;
      stream_options deep;
      deep.format = stream_format::newline_delimited;
      deep.value_options = depth;
      check_parity("[]\n[1]\n", deep, "depth valid");
      check_parity("[]\n[1]\n[[2]]\n", deep, "depth malformed third");
    }};

// @test stream.edge.controls_and_rebind
[[maybe_unused]] static const registrar test_stream_edge_controls_and_rebind{
    "stream.edge.controls_and_rebind", [] {
      {
        stream_options unknown;
        unknown.format = static_cast<stream_format>(99);
        document_stream stream = parse_many("1", unknown);
        auto next = stream.next();
        check(!next.has_value(), "unknown stream format rejected");
        expect_error(stream.error(), 0, error_code::custom, 1, 1, "/0",
                     "unknown stream format", "unknown stream format error");
        auto validated =
            reflect::json::validate_many("1", unknown);
        check(!validated.has_value(), "unknown format validate_many");
        if (!validated) {
          const error& got = validated.error();
          check_eq(got.offset, std::size_t{0});
          check_eq(got.code, error_code::custom);
          check_eq(std::string_view{got.path}, std::string_view{"/0"});
          check_eq(std::string_view{got.message},
                   std::string_view{"unknown stream format"});
        }
      }
      {
        const std::string input = std::string{"[1,\0 2]", 7};
        stream_options array;
        array.format = stream_format::comma_delimited_array;
        document_stream stream = parse_many(input, array);
        auto first = stream.next();
        check(first.has_value() && first->has_value(),
              "nul container first element");
        check_eq((*first)->source(), std::string_view{"1"});
        auto second = stream.next();
        check(!second.has_value(), "nul container rejected");
        check(stream.failed(), "nul container failure latched");
        check_eq(stream.error()->offset, std::size_t{3});
        check_eq(stream.error()->code, error_code::syntax);
        check_eq(std::string_view{stream.error()->message},
                 std::string_view{"invalid control character"});
        check_eq(std::string_view{stream.error()->path},
                 std::string_view{"/1"});
        auto validated =
            reflect::json::validate_many(input, array);
        check(!validated.has_value(), "nul validate_many fails");
        if (!validated) {
          check_eq(validated.error().offset, stream.error()->offset);
          check_eq(validated.error().code, stream.error()->code);
          check_eq(validated.error().line, stream.error()->line);
          check_eq(validated.error().column, stream.error()->column);
          check_eq(std::string_view{validated.error().path},
                   std::string_view{stream.error()->path});
          check_eq(std::string_view{validated.error().message},
                   std::string_view{stream.error()->message});
        }
      }
      {
        const std::string input = std::string{"1\0 2", 4};
        document_stream stream = parse_many(input);
        auto next = stream.next();
        check(!next.has_value(), "nul scalar rejected");
        check(stream.error() != nullptr, "nul scalar error present");
        check_eq(stream.error()->offset, std::size_t{1});
        check_eq(stream.error()->code, error_code::syntax);
        check_eq(std::string_view{stream.error()->message},
                 std::string_view{"invalid control character"});
        auto validated = reflect::json::validate_many(input);
        check(!validated.has_value(), "nul scalar validate_many fails");
        if (!validated) {
          check_eq(validated.error().offset, stream.error()->offset);
          check_eq(validated.error().code, stream.error()->code);
          check_eq(std::string_view{validated.error().path},
                   std::string_view{"/0"});
        }
      }
      {
        std::string first = "\"alpha\" {\"a\":1} {\"b\":}";
        document_stream stream = parse_many(first);
        auto it = stream.begin();
        check(it != stream.end(), "rebind iterator not end");
        check_eq(it->source(), std::string_view{"\"alpha\""});
        auto view = it->get<std::string_view>();
        check(view.has_value() && *view == "alpha", "rebind initial view");
        check(view->data() == first.data() + 1, "rebind initial data");
        std::string relocated = first;
        stream.rebind_input(relocated);
        check_eq(it->source(), std::string_view{"\"alpha\""});
        auto moved_view = it->get<std::string_view>();
        check(moved_view.has_value() && *moved_view == "alpha",
              "rebind moved view");
        check(moved_view->data() == relocated.data() + 1,
              "rebind view points into relocated storage");
        ++it;
        check(it != stream.end(), "rebind second doc");
        check_eq(it->source(), std::string_view{"{\"a\":1}"});
        check_eq(it->get<int>("a").value_or(-1), 1);
        ++it;
        check(it == stream.end(), "rebind malformed at end");
        check(stream.failed(), "rebind malformed latched");
        check(stream.error() != nullptr, "rebind error present");
        check_eq(stream.error()->offset, std::size_t{21});
        check_eq(stream.error()->line, std::uint32_t{1});
        check_eq(stream.error()->column, std::uint32_t{22});
        check_eq(std::string_view{stream.error()->path},
                 std::string_view{"/2"});
      }
      {
        std::string document(50000, 'x');
        std::string input = "{\"s\":\"" + document + "\"}\n";
        document_stream stream =
            parse_many(input, stream_format::newline_delimited);
        auto next = stream.next();
        check(next.has_value() && next->has_value(),
              "huge newline-free doc accepted");
        check_eq((*next)->source().size(), input.size() - 1);
        check_eq((*next)->get<std::string>("s").value_or(""), document);
        check_eq(
            reflect::json::validate_many(
                input, stream_format::newline_delimited)
                .value_or(0),
            std::size_t{1});
      }
      {
        parse_options maxed;
        maxed.max_depth = 4096;
        std::string deep(4096, '[');
        deep += "1";
        deep.append(4096, ']');
        deep.push_back('\n');
        stream_options options;
        options.format = stream_format::newline_delimited;
        options.value_options = maxed;
        document_stream stream = parse_many(deep, options);
        auto next = stream.next();
        check(next.has_value() && next->has_value(),
              "4096 depth newline doc accepted");
        check_eq((*next)->source().size(), deep.size() - 1);
        std::string too_deep(4097, '[');
        document_stream over = parse_many(too_deep, options);
        check(!over.next().has_value(), "4097 opens rejected");
        check_eq(over.error()->code, error_code::max_depth);
        check_eq(over.error()->offset, std::size_t{4096});
        check_eq(std::string_view{over.error()->path},
                 std::string_view{"/0"});
      }
    }};

// @test stream.newline.line_fast_fallback
[[maybe_unused]] static const registrar test_stream_newline_line_fast_fallback{
    "stream.newline.line_fast_fallback", [] {
      stream_options newline;
      newline.format = stream_format::newline_delimited;

      document_stream scalars = parse_many("  1 2\n", newline);
      auto first = scalars.next();
      if (!first || !*first) {
        fail("line fast first scalar missing");
      }
      const std::string_view first_source = (*first)->source();
      check_eq(first_source, std::string_view{"1"});
      check_eq((*first)->offset(), std::size_t{2});
      check_eq((*first)->index(), std::size_t{0});
      auto second = scalars.next();
      check(!second.has_value(), "second value on same line must error");
      expect_error(scalars.error(), 4, error_code::syntax, 1, 5, "/1",
                   "expected newline after JSON value",
                   "line fast trailing scalar fallback");

      document_stream padded = parse_many("\r\n\n  {\"a\":1} \t\r\n2", newline);
      auto padded_first = padded.next();
      if (!padded_first || !*padded_first) {
        fail("padded first document missing");
      }
      check_eq((*padded_first)->source(), std::string_view{"{\"a\":1}"});
      check_eq((*padded_first)->offset(), std::size_t{5});
      auto padded_second = padded.next();
      if (!padded_second || !*padded_second) {
        fail("padded second document missing");
      }
      check_eq((*padded_second)->source(), std::string_view{"2"});
      check_eq((*padded_second)->index(), std::size_t{1});
      auto padded_end = padded.next();
      check(padded_end.has_value() && !padded_end->has_value(),
            "padded stream ended");

      document_stream malformed = parse_many("{\"a\":1} x\n", newline);
      auto good = malformed.next();
      if (!good || !*good) {
        fail("malformed line first document missing");
      }
      check_eq((*good)->source(), std::string_view{"{\"a\":1}"});
      auto bad = malformed.next();
      check(!bad.has_value(), "trailing junk must error");
      expect_error(malformed.error(), 8, error_code::syntax, 1, 9, "/1",
                   "expected newline after JSON value",
                   "line fast framing error precedence");

      std::string raw = "{\"s\":\"";
      raw.append(70, 'a');
      raw.push_back('\n');
      raw += "\"}\n";
      document_stream embedded = parse_many(raw, newline);
      auto embedded_next = embedded.next();
      check(!embedded_next.has_value(), "raw newline must error");
      expect_error(embedded.error(), 76, error_code::syntax, 1, 77, "/0",
                   "unexpected newline inside newline_delimited document",
                   "line fast raw newline fallback");

      parse_options allow;
      allow.allow_trailing = true;
      stream_options trailing;
      trailing.format = stream_format::newline_delimited;
      trailing.value_options = allow;
      document_stream trailing_stream = parse_many("1 2\n", trailing);
      auto trailing_first = trailing_stream.next();
      if (!trailing_first || !*trailing_first) {
        fail("allow_trailing first document missing");
      }
      check_eq((*trailing_first)->source(), std::string_view{"1"});
      auto trailing_second = trailing_stream.next();
      check(!trailing_second.has_value(),
            "allow_trailing keeps newline framing errors");
      expect_error(trailing_stream.error(), 2, error_code::syntax, 1, 3, "/1",
                   "expected newline after JSON value",
                   "allow_trailing framing fallback");
    }};

namespace {

constexpr std::string_view small_record =
    R"({"name":"John Doe","age":30,"active":true,"balance":12345.67})";
constexpr std::string_view escaped_record =
    R"({"msg":"line\nbreak","uni":"\u00e9","nul":"a\u0000b"})";
constexpr stream_format small_formats[] = {
    stream_format::whitespace_delimited,
    stream_format::newline_delimited,
    stream_format::comma_delimited,
    stream_format::comma_delimited_array,
    stream_format::json_sequence,
};

std::string frame_single(stream_format format, std::string_view record) {
  switch (format) {
    case stream_format::comma_delimited_array: {
      std::string out{"["};
      out += record;
      out += "]";
      return out;
    }
    case stream_format::json_sequence: {
      std::string out;
      out.push_back('\x1e');
      out += record;
      return out;
    }
    case stream_format::whitespace_delimited:
    case stream_format::newline_delimited:
    case stream_format::comma_delimited:
      break;
  }
  return std::string{record};
}

std::string frame_many(stream_format format,
                       std::initializer_list<std::string_view> records) {
  std::string out;
  std::size_t position = 0;
  for (const std::string_view record : records) {
    if (format == stream_format::comma_delimited_array) {
      out.push_back(position == 0 ? '[' : ',');
    } else if (format == stream_format::json_sequence) {
      out.push_back('\x1e');
    } else if (position != 0) {
      if (format == stream_format::whitespace_delimited) {
        out.push_back(' ');
      } else if (format == stream_format::newline_delimited) {
        out.push_back('\n');
      } else {
        out.push_back(',');
      }
    }
    out += record;
    ++position;
  }
  if (format == stream_format::comma_delimited_array) {
    out.push_back(']');
  }
  if (format == stream_format::newline_delimited) {
    out.push_back('\n');
  }
  return out;
}

void check_matches_direct_parse(const stream_document& doc,
                                const parse_options& value_options,
                                std::string_view what,
                                std::source_location location =
                                    std::source_location::current()) {
  reflect::engine::result<reflect::json::ondemand::document> direct =
      reflect::json::ondemand::parse(doc.source(), value_options);
  if (!direct) {
    fail(std::string{what} + ": direct ondemand parse failed", location);
  }
  check(doc.type() == direct->type(), what, location);
  check_eq(doc.root().size(), direct->root().size());
  check_eq(doc.document().raw(), direct->raw());
  check_eq(doc.document().token_count(), direct->token_count());
  reflect::engine::result<reflect::engine::document> dom =
      reflect::json::parse(doc.source(), value_options);
  if (!dom) {
    fail(std::string{what} + ": direct DOM parse failed", location);
  }
  check(doc.type() == dom->root().type(), what, location);
}

void expect_rebased_document_error(std::string_view input,
                                   stream_format format,
                                   std::string_view bad_record,
                                   std::size_t bad_index,
                                   const parse_options& value_options,
                                   std::string_view what,
                                   std::source_location location =
                                       std::source_location::current()) {
  stream_options options;
  options.format = format;
  options.value_options = value_options;
  document_stream stream = parse_many(input, options);
  for (std::size_t index = 0; index < bad_index; ++index) {
    auto next = stream.next();
    if (!next || !*next) {
      fail(std::string{what} + ": expected valid document", location);
    }
    check_matches_direct_parse(**next, value_options, what, location);
  }
  auto failed = stream.next();
  if (failed) {
    fail(std::string{what} + ": expected stream error", location);
  }
  const error* got = stream.error();
  if (got == nullptr) {
    fail(std::string{what} + ": missing latched error", location);
  }
  check(stream.failed() && stream.at_end(), what, location);
  reflect::engine::result<reflect::json::ondemand::document> direct =
      reflect::json::ondemand::parse(bad_record, value_options);
  if (direct) {
    fail(std::string{what} + ": direct parse unexpectedly succeeded",
         location);
  }
  const std::size_t base = input.find(bad_record);
  if (base == std::string_view::npos) {
    fail(std::string{what} + ": bad record not found in input", location);
  }
  check_eq(got->offset, base + direct.error().offset);
  check(got->code == direct.error().code, what, location);
  check_eq(std::string_view{got->message},
           std::string_view{direct.error().message});
  std::string expected_path{"/"};
  expected_path += std::to_string(bad_index);
  if (!direct.error().path.empty()) {
    if (direct.error().path.front() != '/') {
      expected_path.push_back('/');
    }
    expected_path += direct.error().path;
  }
  check_eq(std::string_view{got->path}, std::string_view{expected_path});
}

void check_clean_sources(std::string_view input, stream_format format,
                         const std::vector<std::string_view>& expected,
                         const parse_options& value_options,
                         std::string_view what,
                         std::source_location location =
                             std::source_location::current()) {
  stream_options options;
  options.format = format;
  options.value_options = value_options;
  document_stream stream = parse_many(input, options);
  std::size_t count = 0;
  for (;;) {
    auto next = stream.next();
    if (!next) {
      fail(std::string{what} + ": unexpected stream error", location);
    }
    if (!*next) {
      break;
    }
    if (count >= expected.size()) {
      fail(std::string{what} + ": too many documents", location);
    }
    check_eq((*next)->source(), expected[count]);
    check_eq((*next)->index(), count);
    check_eq((*next)->offset(),
             static_cast<std::size_t>(input.find(expected[count])));
    check_matches_direct_parse(**next, value_options, what, location);
    ++count;
  }
  check_eq(count, expected.size());
  check(stream.at_end() && !stream.failed(), what, location);
}

// @test stream.document.error_location_scaling
[[maybe_unused]] static const registrar
    test_stream_document_error_location_scaling{
        "stream.document.error_location_scaling", [] {
          constexpr std::size_t count = 65536U;
          std::string input;
          input.reserve(count * 3U + 2U);
          input.push_back('[');
          for (std::size_t index = 0; index < count; ++index) {
            input.push_back('\n');
            input.push_back('0');
            if (index + 1U < count) {
              input.push_back(',');
            }
          }
          input.push_back(']');
          document_stream stream = parse_many(
              input, stream_format::comma_delimited_array);
          std::size_t seen = 0;
          for (const stream_document& item : stream) {
            const auto keyed = item.get<int>("a");
            check(!keyed.has_value(), "large stream keyed access fails");
            if (!keyed) {
              check_eq(keyed.error().code, error_code::type_mismatch);
              check_eq(keyed.error().line,
                       static_cast<std::uint32_t>(seen + 2U));
              check_eq(keyed.error().column, std::uint32_t{1});
              check_eq(keyed.error().path,
                       "/" + std::to_string(seen) + "/a");
            }
            const auto pointer = item.get_path<int>("/a/0");
            check(!pointer.has_value(), "large stream pointer access fails");
            if (!pointer) {
              check_eq(pointer.error().line,
                       static_cast<std::uint32_t>(seen + 2U));
              check_eq(pointer.error().column, std::uint32_t{1});
            }
            ++seen;
          }
          check_eq(seen, count);
          check(!stream.failed(), "large stream ends cleanly");
        }};

}  // namespace

// @test stream.small_record.framings
[[maybe_unused]] static const registrar test_stream_small_record_framings{
    "stream.small_record.framings", [] {
      for (const stream_format format : small_formats) {
        for (const std::string_view record : {small_record, escaped_record}) {
          const std::string input = frame_single(format, record);
          const std::size_t base =
              format == stream_format::comma_delimited_array ||
                      format == stream_format::json_sequence
                  ? 1
                  : 0;
          document_stream stream = parse_many(input, format);
          auto next = stream.next();
          if (!next || !*next) {
            fail("single framed record missing");
          }
          check_eq((*next)->source(), record);
          check_eq((*next)->offset(), base);
          check_eq((*next)->index(), std::size_t{0});
          check_matches_direct_parse(**next, parse_options{}, "framing");
          if (record.data() == small_record.data()) {
            const auto root = (*next)->root();
            check_eq(root.size(), std::size_t{4});
            check_eq(root["name"].as_string(), std::string_view{"John Doe"});
            check(root["balance"].as_double() == 12345.67, "balance value");
          } else {
            const auto root = (*next)->root();
            check_eq(root["msg"].as_string(),
                     std::string_view{"line\nbreak"});
            check_eq(root["uni"].as_string(), std::string_view{"\xC3\xA9"});
            check_eq(root["nul"].as_string(),
                     std::string_view{"a\0b", std::size_t{3}});
            auto nul = (*next)->get<std::string>("nul");
            if (!nul) {
              fail("nul string get failed");
            }
            check_eq(nul->size(), std::size_t{3});
            check_eq(static_cast<unsigned char>((*nul)[1]), 0U);
          }
          auto end = stream.next();
          check(end.has_value() && !end->has_value(), "single stream end");
          check(stream.at_end() && !stream.failed(), "single stream clean");
        }
      }

      // Decoded string cache survives document moves and later decodes.
      const std::string cache_input =
          frame_single(stream_format::whitespace_delimited, escaped_record);
      document_stream cache_stream = parse_many(cache_input);
      auto cache_next = cache_stream.next();
      if (!cache_next || !*cache_next) {
        fail("escaped single record missing");
      }
      const std::string_view before =
          (*cache_next)->root()["msg"].as_string();
      stream_document moved = std::move(**cache_next);
      const std::string_view after = moved.root()["msg"].as_string();
      check_eq(after, std::string_view{"line\nbreak"});
      check(before.data() == after.data(),
            "decoded view stable across move");
      const std::string_view uni = moved.root()["uni"].as_string();
      check_eq(uni, std::string_view{"\xC3\xA9"});
      check(before.data() == moved.root()["msg"].as_string().data(),
            "decoded view stable after more decodes");

      const std::vector<std::string_view> records = {
          small_record, escaped_record, "\"scalar\""};
      for (const stream_format format : small_formats) {
        const std::string input =
            frame_many(format, {small_record, escaped_record, "\"scalar\""});
        document_stream many = parse_many(input, format);
        std::size_t index = 0;
        for (;;) {
          auto next = many.next();
          if (!next) {
            fail("multi framed stream error");
          }
          if (!*next) {
            break;
          }
          if (index >= records.size()) {
            fail("too many framed documents");
          }
          const std::string single_input =
              frame_single(format, records[index]);
          document_stream single = parse_many(single_input, format);
          auto only = single.next();
          if (!only || !*only) {
            fail("single counterpart missing");
          }
          check_eq((*next)->source(), records[index]);
          check_eq((*next)->source(), (*only)->source());
          check_eq((*next)->index(), index);
          check_eq((*only)->index(), std::size_t{0});
          check_eq((*next)->document().raw(), (*only)->document().raw());
          check_eq((*next)->root().size(), (*only)->root().size());
          check_eq((*next)->offset(),
                   static_cast<std::size_t>(input.find(records[index])));
          auto single_end = single.next();
          check(single_end.has_value() && !single_end->has_value(),
                "single counterpart ended");
          ++index;
        }
        check_eq(index, std::size_t{3});
        auto many_end = many.next();
        check(many_end.has_value() && !many_end->has_value(),
              "multi framed stream ended");
      }
    }};

// @test stream.small_record.differential
[[maybe_unused]] static const registrar test_stream_small_record_differential{
    "stream.small_record.differential", [] {
      const parse_options defaults{};
      check_clean_sources(
          std::string{" \t"} + std::string{small_record} + "\r\n ",
          stream_format::whitespace_delimited, {small_record}, defaults,
          "padded whitespace");
      check_clean_sources(
          std::string{"\r\n  "} + std::string{small_record} + " \t\r\n",
          stream_format::newline_delimited, {small_record}, defaults,
          "CRLF padded newline");
      check_clean_sources(
          std::string{" \t"} + std::string{small_record} + " \t\r\n",
          stream_format::comma_delimited, {small_record}, defaults,
          "padded comma");
      check_clean_sources(
          std::string{" \t["} + std::string{small_record} + "] \r\n",
          stream_format::comma_delimited_array, {small_record}, defaults,
          "padded array");
      check_clean_sources(
          std::string{" \t\x1e "} + std::string{small_record} + " \r\n",
          stream_format::json_sequence, {small_record}, defaults,
          "padded sequence");
      check_clean_sources(
          std::string{small_record} + "\r\n" + std::string{escaped_record} +
              "\r\n",
          stream_format::newline_delimited, {small_record, escaped_record},
          defaults, "CRLF records");

      check_clean_sources("1 2", stream_format::whitespace_delimited,
                          {"1", "2"}, defaults, "whitespace scalars");
      check_clean_sources("1\n2\n", stream_format::newline_delimited,
                          {"1", "2"}, defaults, "newline scalars");
      check_clean_sources("1,2", stream_format::comma_delimited, {"1", "2"},
                          defaults, "comma scalars");
      check_clean_sources("[1,2]", stream_format::comma_delimited_array,
                          {"1", "2"}, defaults, "array scalars");
      check_clean_sources("\x1e" "1\x1e" "2",
                          stream_format::json_sequence, {"1", "2"}, defaults,
                          "sequence scalars");

      for (const stream_format format : small_formats) {
        const std::string empty;
        const std::string whitespace = " \t\r\n";
        if (format == stream_format::comma_delimited_array) {
          for (const std::string& input : {empty, whitespace}) {
            stream_options options;
            options.format = format;
            document_stream rejected = parse_many(input, options);
            auto next = rejected.next();
            check(!next.has_value(), "empty array stream must fail");
            check(rejected.failed() && rejected.at_end(),
                  "array failure state");
            check_eq(rejected.error()->code, error_code::unexpected_eof);
            check_eq(rejected.error()->offset, input.size());
            check_eq(std::string_view{rejected.error()->path},
                     std::string_view{"/0"});
            check_eq(
                std::string_view{rejected.error()->message},
                std::string_view{"unexpected end of input, expected '['"});
          }
        } else {
          check_clean_sources(empty, format, {}, defaults, "empty stream");
          check_clean_sources(whitespace, format, {}, defaults,
                              "whitespace-only stream");
        }
      }

      const std::string malformed = "{\"a\":}";
      const std::string truncated = "[1,2";
      for (const stream_format format : small_formats) {
        expect_rebased_document_error(frame_single(format, malformed), format,
                                      malformed, 0, defaults,
                                      "malformed single record");
        if (format != stream_format::comma_delimited_array) {
          expect_rebased_document_error(frame_single(format, truncated),
                                        format, truncated, 0, defaults,
                                        "truncated single record");
        }
        const std::string later_bad =
            frame_many(format, {small_record, "\"ok\"", malformed});
        expect_rebased_document_error(later_bad, format, malformed, 2,
                                      defaults, "malformed later record");
      }

      std::string raw_nul = "{\"s\":\"a";
      raw_nul.push_back('\0');
      raw_nul += "b\"}";
      for (const stream_format format : small_formats) {
        expect_rebased_document_error(frame_single(format, raw_nul), format,
                                      raw_nul, 0, defaults,
                                      "raw NUL in string");
      }

      std::string bad_utf8 = "\"";
      bad_utf8.push_back(static_cast<char>(0xFF));
      bad_utf8.push_back('"');
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const stream_format format : small_formats) {
        expect_rebased_document_error(frame_single(format, bad_utf8), format,
                                      bad_utf8, 0, defaults,
                                      "invalid UTF-8 rejected");
        check_clean_sources(frame_single(format, bad_utf8), format,
                            {std::string_view{bad_utf8}}, lenient,
                            "lenient UTF-8");
      }

      const std::string duplicate = "{\"a\":1,\"a\":2}";
      parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options last_wins;
      last_wins.duplicates =
          reflect::engine::format::duplicate_keys::last_wins;
      for (const stream_format format : small_formats) {
        const std::string input = frame_single(format, duplicate);
        expect_rebased_document_error(input, format, duplicate, 0, reject,
                                      "duplicate rejected");
        check_clean_sources(input, format, {std::string_view{duplicate}},
                            first_wins, "duplicate first wins");
        stream_options options;
        options.format = format;
        options.value_options = first_wins;
        document_stream first = parse_many(input, options);
        auto doc = first.next();
        if (!doc || !*doc) {
          fail("duplicate first-wins document missing");
        }
        check_eq((*doc)->get<int>("a").value_or(-1), 1);
        check_clean_sources(input, format, {std::string_view{duplicate}},
                            last_wins, "duplicate last wins");
        options.value_options = last_wins;
        document_stream last = parse_many(input, options);
        auto last_doc = last.next();
        if (!last_doc || !*last_doc) {
          fail("duplicate last-wins document missing");
        }
        check_eq((*last_doc)->get<int>("a").value_or(-1), 2);
      }

      parse_options shallow_depth;
      shallow_depth.max_depth = 2;
      const std::string shallow_doc = "[1]";
      const std::string deep_doc = "[[[1]]]";
      for (const stream_format format : small_formats) {
        check_clean_sources(frame_single(format, shallow_doc), format,
                            {std::string_view{shallow_doc}}, shallow_depth,
                            "depth accepted");
        expect_rebased_document_error(frame_single(format, deep_doc), format,
                                      deep_doc, 0, shallow_depth,
                                      "depth rejected");
      }

      parse_options allow_trailing;
      allow_trailing.allow_trailing = true;
      check_clean_sources("1x", stream_format::whitespace_delimited, {"1x"},
                          allow_trailing, "allow_trailing scalar");

      std::string large_record = "{\"s\":\"";
      large_record.append(1024, 'a');
      large_record += "\"}";
      for (const stream_format format : small_formats) {
        check_clean_sources(frame_single(format, large_record), format,
                            {std::string_view{large_record}}, defaults,
                            "large single record");
        check_clean_sources(frame_many(format, {large_record, small_record}),
                            format,
                            {std::string_view{large_record}, small_record},
                            defaults, "large then small record");
      }
    }};

// @test stream.fast_path.move_and_framing
[[maybe_unused]] static const registrar test_stream_fast_path_move_and_framing{
    "stream.fast_path.move_and_framing", [] {
      const parse_options defaults{};
      for (const stream_format format : small_formats) {
        std::string input;
        switch (format) {
          case stream_format::whitespace_delimited:
            input = " \t" + std::string{small_record} + " \r\n\t" +
                    std::string{escaped_record} + " \t ";
            break;
          case stream_format::newline_delimited:
            input = "\r\n  " + std::string{small_record} + " \t\r\n\t" +
                    std::string{escaped_record} + "\r\n";
            break;
          case stream_format::comma_delimited:
            input = " \t" + std::string{small_record} + " ,\r\n " +
                    std::string{escaped_record} + " \t ";
            break;
          case stream_format::comma_delimited_array:
            input = " \t[ " + std::string{small_record} + " ,\r\n " +
                    std::string{escaped_record} + " ] \r\n";
            break;
          case stream_format::json_sequence:
            input = " \t\x1e " + std::string{small_record} +
                    "\r\n\x1e " + std::string{escaped_record} + " \r\n";
            break;
        }
        stream_options options;
        options.format = format;
        options.value_options = defaults;
        document_stream stream = parse_many(input, options);
        auto first = stream.next();
        if (!first || !*first) {
          fail("fast path first document missing");
        }
        stream_document moved = std::move(**first);
        check_eq(moved.index(), std::size_t{0});
        check_eq(moved.source(), small_record);
        check_eq(moved.offset(), input.find(small_record));
        check_eq(stream.position(), moved.offset() + moved.source().size());
        document_stream migrated = std::move(stream);
        auto second = migrated.next();
        if (!second || !*second) {
          fail("fast path second document missing");
        }
        check_eq((*second)->index(), std::size_t{1});
        check_eq((*second)->source(), escaped_record);
        check_eq((*second)->offset(), input.find(escaped_record));
        check_eq(migrated.position(),
                 (*second)->offset() + (*second)->source().size());
        check_eq(moved.source(), small_record);
        auto end = migrated.next();
        if (!end || *end) {
          fail("fast path stream did not end cleanly");
        }
        check(migrated.at_end() && !migrated.failed(),
              "fast path end state");
      }

      stream_options rejected;
      rejected.format = stream_format::comma_delimited_array;
      document_stream trailing = parse_many("[1,]", rejected);
      auto first = trailing.next();
      if (!first || !*first) {
        fail("array first element missing");
      }
      auto second = trailing.next();
      check(!second.has_value(), "array trailing comma must fail");
      expect_error(trailing.error(), 3, error_code::syntax, 1, 4, "/1",
                   "trailing comma in comma_delimited_array stream",
                   "fast path array trailing comma");
      document_stream after_error = parse_many("1 2", rejected);
      auto bad = after_error.next();
      check(!bad.has_value(), "missing array start must fail");
      expect_error(after_error.error(), 0, error_code::syntax, 1, 1, "/0",
                   "expected '[' at start of comma_delimited_array stream",
                   "fast path array start");
    }};

// @test stream.tiny.matrix
[[maybe_unused]] static const registrar test_stream_tiny_matrix{
    "stream.tiny.matrix", [] {
      const auto check_matrix = [](std::string_view input,
                                   const stream_options& options,
                                   std::initializer_list<std::string_view> slices,
                                   std::string_view what) {
        const stream_snapshot snapshot =
            expect_ok(input, options, slices, what);
        document_stream stream = parse_many(input, options);
        std::size_t position = 0;
        for (;;) {
          auto next = stream.next();
          if (!next) {
            fail(std::string{what} + ": unexpected error");
          }
          if (!*next) {
            break;
          }
          const stream_document& doc = **next;
          check(doc.valid(), "tiny document valid");
          check_eq(doc.source(), slices.begin()[position]);
          check_eq(doc.offset(), snapshot.offsets[position]);
          check_eq(doc.index(), position);
          check_eq(doc.root().raw(), doc.source());
          check_eq(doc.document().input(), doc.source());
          ++position;
        }
        check_eq(position, slices.size());
        check(stream.at_end(), "tiny stream at end");
      };

      stream_options ws;
      check_matrix("{\"a\":1} [1,2] \"x\\ny\" 12.5e-3",
                   ws, {"{\"a\":1}", "[1,2]", "\"x\\ny\"", "12.5e-3"},
                   "tiny whitespace stream");

      stream_options newline;
      newline.format = stream_format::newline_delimited;
      check_matrix(" \n{\"a\":1} \t\n\n[1,2]\r\n42",
                   newline, {"{\"a\":1}", "[1,2]", "42"},
                   "tiny newline stream");

      stream_options comma;
      comma.format = stream_format::comma_delimited;
      check_matrix("{\"a\":1} , [1,2] ,\"s\"",
                   comma, {"{\"a\":1}", "[1,2]", "\"s\""},
                   "tiny comma stream");

      stream_options array;
      array.format = stream_format::comma_delimited_array;
      check_matrix("[ {\"a\":1}, [1,2], \"s\" ]",
                   array, {"{\"a\":1}", "[1,2]", "\"s\""},
                   "tiny array stream");

      stream_options sequence;
      sequence.format = stream_format::json_sequence;
      check_matrix(" \x1e{\"a\":1}\n\x1e[1,2]\n\x1e" "42",
                   sequence, {"{\"a\":1}", "[1,2]", "42"},
                   "tiny sequence stream");

      parse_options lenient;
      lenient.validate_utf8 = false;
      stream_options lenient_ws;
      lenient_ws.value_options = lenient;
      std::string invalid_utf8 = "\"";
      invalid_utf8.push_back(static_cast<char>(0xFF));
      invalid_utf8 += "\"";
      check_matrix(invalid_utf8, lenient_ws, {invalid_utf8},
                   "tiny lenient utf8 stream");

      parse_options reject;
      reject.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      stream_options duplicate;
      duplicate.value_options = reject;
      document_stream dup = parse_many("{\"a\":1,\"a\":2}", duplicate);
      auto dup_next = dup.next();
      check(!dup_next.has_value(), "tiny duplicate reject must fail");
      expect_error(dup.error(), 7, error_code::duplicate_key, 1, 8, "/0",
                   "duplicate object key", "tiny duplicate reject error");

      parse_options shallow;
      shallow.max_depth = 1;
      stream_options depth;
      depth.value_options = shallow;
      document_stream nested = parse_many("[[1]]", depth);
      auto depth_next = nested.next();
      check(!depth_next.has_value(), "tiny max depth must fail");
      expect_error(nested.error(), 1, error_code::max_depth, 1, 2, "/0",
                   "maximum nesting depth exceeded", "tiny max depth error");

      stream_options newline_bad;
      newline_bad.format = stream_format::newline_delimited;
      document_stream bad = parse_many("{\"s\":\"a\nb\"}\n", newline_bad);
      auto bad_next = bad.next();
      check(!bad_next.has_value(), "tiny newline inside string must fail");
      expect_error(bad.error(), 7, error_code::syntax, 1, 8, "/0",
                   "unexpected newline inside newline_delimited document",
                   "tiny embedded newline error");
    }};

// @test stream.container.simd_candidate_boundaries
[[maybe_unused]] static const registrar
    test_stream_container_simd_candidate_boundaries{
        "stream.container.simd_candidate_boundaries", [] {
          const auto expect_all_formats = [](const std::string& first,
                                             const std::string& second,
                                             const std::string& what) {
            expect_ok(first + " \t" + second, stream_format::whitespace_delimited,
                      {first, second}, what + " whitespace");
            expect_ok(first + "," + second, stream_format::comma_delimited,
                      {first, second}, what + " comma");
            expect_ok("[" + first + "," + second + "]",
                      stream_format::comma_delimited_array,
                      {first, second}, what + " array");
            expect_ok("\x1e" + first + "\n\x1e" + second + "\n",
                      stream_format::json_sequence, {first, second},
                      what + " sequence");
            for (const stream_format format :
                 {stream_format::whitespace_delimited,
                  stream_format::comma_delimited,
                  stream_format::comma_delimited_array,
                  stream_format::json_sequence}) {
              std::string input;
              if (format == stream_format::comma_delimited_array) {
                input = "[" + first + "," + second + "]";
              } else if (format == stream_format::json_sequence) {
                input = "\x1e" + first + "\n\x1e" + second + "\n";
              } else if (format == stream_format::comma_delimited) {
                input = first + "," + second;
              } else {
                input = first + " \t" + second;
              }
              auto count = reflect::json::validate_many(input, format);
              if (!count) {
                fail(what + " validate_many failed: " +
                     reflect::test::describe(count.error()));
              }
              check_eq(*count, std::size_t{2});
            }
          };

          for (std::size_t prefix = 55; prefix <= 80; ++prefix) {
            std::string escaped = "\"";
            escaped.append(prefix, 'a');
            escaped += "\\\"";
            escaped += "tail\"";
            std::string escaped_object =
                "{\"k\":\"" + escaped.substr(1, escaped.size() - 2) +
                "\",\"n\":[1,{\"z\":\"}]\"}]}";
            expect_all_formats(escaped, escaped_object,
                               "escaped quote block boundary");

            std::string even = "\"";
            even.append(prefix, 'a');
            even += "\\\\";
            even += "\"";
            std::string even_object =
                "{\"k\":\"" + even.substr(1, even.size() - 2) +
                "\",\"n\":1}";
            expect_all_formats(even, even_object,
                               "escaped backslash block boundary");
          }

          // Backslashes outside strings are invalid JSON; the candidate scan
          // must fall back to exact framing and keep stream/validate parity.
          const auto check_parity = [](std::string_view input,
                                       const stream_options& options,
                                       std::string_view what) {
            document_stream stream = parse_many(input, options);
            bool failed = false;
            error streamed;
            std::size_t count = 0;
            for (;;) {
              auto next = stream.next();
              if (!next) {
                streamed = next.error();
                failed = true;
                break;
              }
              if (!*next) {
                break;
              }
              ++count;
            }
            auto validated = reflect::json::validate_many(input, options);
            check(validated.has_value() == !failed,
                  std::string{what} + " validity parity");
            if (validated) {
              check_eq(*validated, count);
              return;
            }
            const error& got = validated.error();
            check_eq(got.offset, streamed.offset);
            check_eq(got.code, streamed.code);
            check_eq(got.line, streamed.line);
            check_eq(got.column, streamed.column);
            check(std::string_view{got.path} ==
                      std::string_view{streamed.path},
                  std::string{what} + " parity path");
            check(std::string_view{got.message} ==
                      std::string_view{streamed.message},
                  std::string{what} + " parity message");
          };
          for (const stream_format format :
               {stream_format::whitespace_delimited,
                stream_format::comma_delimited,
                stream_format::comma_delimited_array,
                stream_format::json_sequence}) {
            stream_options options;
            options.format = format;
            const std::string malformed[] = {
                "{\\\"}", "{\\\"a\\\":1}", "[1,{\\\"a\\\":\\\"}\\\"}]",
                "{\"s\":\"abc", "{\"s\":\"abc\\\"", "[1,2"};
            for (const std::string& document : malformed) {
              std::string input;
              if (format == stream_format::comma_delimited_array) {
                input = "[" + document;
              } else if (format == stream_format::json_sequence) {
                input = "\x1e" + document;
              } else {
                input = document;
              }
              check_parity(input, options, "candidate malformed fallback");
            }
          }
        }};
// @test stream.newline.swar_scan_boundaries
[[maybe_unused]] static const registrar test_stream_newline_swar_scan_boundaries{
    "stream.newline.swar_scan_boundaries", [] {
      const auto reference = [](std::string_view text,
                                std::size_t pos) noexcept {
        for (std::size_t index = pos; index < text.size(); ++index) {
          if (text[index] == '\n') {
            return index;
          }
        }
        return text.size();
      };
      const auto check_scan = [&](std::string_view text) {
        for (std::size_t pos = 0; pos <= text.size() + 3U; ++pos) {
          check_eq(reflect::json::stream::detail::find_newline(
                       text.data(), pos, text.size()),
                   reference(text, pos));
        }
      };

      check_scan("");
      check_scan("\n");
      check_scan("\n\n\n");
      check_scan("0123456789abcdef");
      check_scan("0123456789abcdefg");

      constexpr std::size_t lengths[] = {
          1U,  2U,  7U,  8U,  9U,  15U, 16U, 17U, 23U, 24U,
          25U, 31U, 32U, 33U, 39U, 40U, 41U, 47U, 48U, 49U,
          63U, 64U, 65U, 71U, 72U, 73U, 79U, 80U, 81U, 95U,
          96U, 97U, 127U, 128U, 129U, 159U, 160U, 161U};
      constexpr std::size_t positions[] = {
          0U,  1U,  7U,  8U,  9U,  15U, 16U, 17U, 23U, 24U, 25U,
          31U, 32U, 33U, 47U, 48U, 49U, 63U, 64U, 65U, 95U, 96U,
          97U, 127U, 128U, 129U};
      for (const std::size_t length : lengths) {
        const std::string none(length, 'x');
        check_scan(none);
        for (const std::size_t position : positions) {
          if (position >= length) {
            continue;
          }
          std::string single(length, 'x');
          single[position] = '\n';
          check_scan(single);
        }
        std::string multiple(length, 'x');
        for (std::size_t position = length; position > 0;) {
          const std::size_t step = position > 19U ? 19U : position;
          multiple[position - 1U] = '\n';
          position -= step;
        }
        check_scan(multiple);
        const std::string dense(length, '\n');
        check_scan(dense);
        if (length >= 4U) {
          std::string tail_before(length - 1U, 'y');
          tail_before.push_back('\n');
          check_scan(tail_before);
        }
      }

      std::string combined(37U, 'p');
      combined.push_back('\n');
      combined += "second\nthird";
      combined.append(43U, 's');
      check_scan(combined);
    }};

// @test stream.newline.swar_line_framing
[[maybe_unused]] static const registrar test_stream_newline_swar_line_framing{
    "stream.newline.swar_line_framing", [] {
      stream_options newline;
      newline.format = stream_format::newline_delimited;
      const auto check_lines =
          [&newline](std::string_view input,
                     const std::vector<std::string>& expected) {
            document_stream stream = parse_many(input, newline);
            std::size_t index = 0;
            std::size_t cursor = 0;
            for (const stream_document& doc : stream) {
              if (index >= expected.size()) {
                fail("unexpected extra newline document");
              }
              const std::string_view want = expected[index];
              if (doc.source() != want || doc.index() != index) {
                fail("document slice mismatch at index " +
                     std::to_string(index) + ": got " +
                     quote(doc.source()));
              }
              const std::size_t found = input.find(want, cursor);
              if (found == std::string_view::npos) {
                fail("expected document slice missing: " + quote(want));
              }
              check_eq(doc.offset(), found);
              cursor = found + want.size();
              ++index;
            }
            if (stream.failed()) {
              fail("newline stream failed: " +
                   reflect::test::describe(*stream.error()));
            }
            check(stream.at_end(), "newline stream ended");
            check_eq(index, expected.size());
            auto validated = reflect::json::validate_many(input, newline);
            if (!validated) {
              fail("newline validation failed: " +
                   reflect::test::describe(validated.error()));
            }
            check_eq(*validated, expected.size());
          };

      constexpr std::size_t pads[] = {
          0U,   1U,   7U,   8U,   15U,  16U,  23U,  24U,  31U,  32U,
          33U,  47U,  48U,  49U,  63U,  64U,  65U,  95U,  96U,  97U,
          127U, 128U, 129U, 255U, 256U, 257U, 511U, 512U, 513U};
      for (const std::size_t pad : pads) {
        std::string doc = "{\"pad\":\"";
        doc.append(pad, 'a');
        doc += "\",\"n\":";
        doc += std::to_string(pad);
        doc.push_back('}');
        std::string input = " \t";
        input += doc;
        input += " \r\n\r\n\n \t";
        input += "true";
        input += "\r\n\r\n";
        input += doc;
        input += "  ";
        check_lines(input, {doc, "true", doc});
      }

      for (const std::size_t pad :
           {26U,  27U,  28U,  29U,  30U,  31U,  32U,  33U,  60U,  61U,
            62U,  63U,  64U,  65U,  90U,  91U,  92U,  93U,  94U,  95U,
            96U,  97U,  124U, 125U, 126U, 127U, 128U, 129U, 252U, 253U,
            254U, 255U, 256U, 257U, 508U, 509U, 510U, 511U, 512U, 513U}) {
        std::string decoded(pad, 'a');
        decoded += "\"b\\c\n\xC3\xA9";
        std::string content(pad, 'a');
        content += "\\\"b\\\\c\\n\\u00e9";
        std::string doc = "{\"k\":\"";
        doc += content;
        doc += "\",\"n\":";
        doc += std::to_string(pad);
        doc.push_back('}');
        std::string tail = "{\"k\":\"";
        tail.append(pad, 'b');
        tail += "\\\\\",\"n\":1}";
        std::string input = doc;
        input += "\r\n";
        input += tail;
        input += "\n";
        check_lines(input, {doc, tail});
        document_stream stream = parse_many(input, newline);
        auto first = stream.next();
        if (!first || !*first) {
          fail("escaped quote document missing");
        }
        auto value = (*first)->get<std::string>("k");
        if (!value) {
          fail("escaped quote decode failed: " +
               reflect::test::describe(value.error()));
        }
        check_eq(*value, decoded);
        auto second = stream.next();
        if (!second || !*second) {
          fail("escaped trailing backslash document missing");
        }
        auto tail_value = (*second)->get<std::string>("k");
        if (!tail_value) {
          fail("escaped trailing backslash decode failed");
        }
        check_eq(*tail_value, std::string(pad, 'b') + "\\");
      }

      for (const std::size_t pad :
           {27U,  28U,  29U,  30U,  31U,  32U,  33U,  60U,  61U,  62U,
            63U,  64U,  65U,  124U, 125U, 126U, 127U, 128U, 129U}) {
        std::string raw(pad, 'u');
        raw += "\xC3\xA9\xE2\x82\xAC";
        const std::string doc = "{\"u\":\"" + raw + "\"}";
        const std::string input = doc + "\r\n" + doc + "\n";
        check_lines(input, {doc, doc});
        document_stream stream = parse_many(input, newline);
        auto first = stream.next();
        if (!first || !*first) {
          fail("utf8 document missing");
        }
        auto value = (*first)->get<std::string>("u");
        if (!value) {
          fail("utf8 decode failed: " +
               reflect::test::describe(value.error()));
        }
        check_eq(*value, raw);
      }

      constexpr std::size_t blank_lengths[] = {
          31U,  32U,  33U,  63U,  64U,  65U,  95U,  96U,  97U,
          127U, 128U, 129U, 255U, 256U, 257U, 511U, 512U, 513U};
      constexpr char cycle[] = {' ', '\t', '\r', ' '};
      for (const std::size_t blanks : blank_lengths) {
        std::string whitespace(blanks, ' ');
        for (std::size_t index = 0; index < whitespace.size(); ++index) {
          whitespace[index] = cycle[index % 4U];
        }
        std::string input = whitespace;
        input += "\n";
        input += "{\"a\":1}";
        input += "\r\n";
        input += whitespace;
        input += "\r\n";
        input += "[1,2]";
        input += "\n";
        input.append(blanks, '\t');
        check_lines(input, {"{\"a\":1}", "[1,2]"});
      }

      check_lines("{\"a\":1}\r\n[1,\r2]\r\n3",
                  {"{\"a\":1}", "[1,\r2]", "3"});

      constexpr std::size_t targets[] = {
          30U,  31U,  32U,  33U,  34U,  62U,  63U,  64U,  65U,
          66U,  94U,  95U,  96U,  97U,  98U,  126U, 127U, 128U,
          129U, 130U, 158U, 159U, 160U, 161U, 162U};
      for (const std::size_t target : targets) {
        std::string raw = "{\"s\":\"";
        raw.append(target - raw.size(), 'a');
        raw.push_back('\n');
        raw += "\"}\n";
        document_stream raw_stream = parse_many(raw, newline);
        auto raw_next = raw_stream.next();
        check(!raw_next.has_value(), "raw lf string rejected");
        expect_error(raw_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "swar raw lf boundary");
        auto validated = reflect::json::validate_many(raw, newline);
        check(!validated.has_value(), "validate raw lf rejected");
        if (validated) {
          fail("validate raw lf unexpectedly accepted");
        }
        check_eq(validated.error().offset, target);
        check_eq(std::string_view{validated.error().message},
                 std::string_view{
                     "unexpected newline inside newline_delimited document"});
        check_eq(std::string_view{validated.error().path},
                 std::string_view{"/0"});

        std::string escaped = "{\"s\":\"";
        escaped.append(target - 1U - escaped.size(), 'a');
        escaped += "\\\n";
        escaped += "\"}\n";
        document_stream escaped_stream = parse_many(escaped, newline);
        auto escaped_next = escaped_stream.next();
        check(!escaped_next.has_value(), "escaped lf string rejected");
        expect_error(escaped_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "swar escaped lf boundary");

        std::string doubled = "{\"s\":\"";
        doubled.append(target - 2U - doubled.size(), 'a');
        doubled += "\\\\\n";
        doubled += "\"}\n";
        document_stream doubled_stream = parse_many(doubled, newline);
        auto doubled_next = doubled_stream.next();
        check(!doubled_next.has_value(), "doubled backslash lf rejected");
        expect_error(doubled_stream.error(), target, error_code::syntax, 1,
                     static_cast<std::uint32_t>(target + 1), "/0",
                     "unexpected newline inside newline_delimited document",
                     "swar doubled backslash lf boundary");
      }
    }};

// @test stream.lifetime.handle_moves
[[maybe_unused]] static const registrar test_stream_lifetime_handle_moves{
    "stream.lifetime.handle_moves", [] {
      const std::string input =
          "{\"a\":1,\"arr\":[10,20],\"name\":\"first\"}\n"
          "{\"b\":2,\"arr\":[30],\"name\":\"second\"}\n";
      document_stream stream =
          parse_many(input, stream_format::newline_delimited);
      value root_handle;
      value arr_handle;
      value name_handle;
      raw_json_string raw_name;
      object_lookup lookup_handle;
      {
        auto first = stream.next();
        check(first.has_value() && first->has_value(),
              "stream handle move first parsed");
        if (!first || !first->has_value()) {
          return;
        }
        stream_document source = std::move(**first);
        root_handle = source.root();
        arr_handle = root_handle["arr"];
        name_handle = root_handle["name"];
        raw_name = *name_handle.get_raw_json_string();
        lookup_handle = root_handle.lookup();
        check(source.valid(), "stream handle move source valid");
        check_eq(source.source(),
                 std::string_view{"{\"a\":1,\"arr\":[10,20],\"name\":\"first\"}"});

        stream_document moved = std::move(source);
        check(!source.valid(), "moved-from stream document invalid");
        check(!source.root().valid(), "moved-from stream root invalid");
        check(moved.valid(), "move-constructed stream document valid");
        check_eq(moved.source(),
                 std::string_view{"{\"a\":1,\"arr\":[10,20],\"name\":\"first\"}"});
        check(root_handle.valid(), "stream root follows move construction");
        check_eq(root_handle["a"].as_int64(), std::int64_t{1});
        check_eq(root_handle.current_depth(), std::size_t{0});
        check(arr_handle.valid(), "stream array value follows move");
        auto array = arr_handle.elements();
        check_eq(array.size(), std::size_t{2});
        check_eq(array.at(1).as_int64(), std::int64_t{20});
        check(name_handle.valid(), "stream name follows move");
        check_eq(name_handle.as_string(), std::string_view{"first"});
        check(raw_name.valid(), "stream raw handle follows move");
        check_eq(raw_name.raw(), std::string_view{"first"});
        check(lookup_handle.valid(), "stream lookup follows move");
        const auto found = lookup_handle.find_field("a");
        check(found.has_value(), "stream lookup finds key after move");
        if (found) {
          check_eq(*found->get_int64(), std::int64_t{1});
        }
      }
      check(!root_handle.valid(),
            "stream root invalid after destination destruction");
      check(!arr_handle.valid(),
            "stream array invalid after destination destruction");
      check(!name_handle.valid(),
            "stream name invalid after destination destruction");
      check(!raw_name.valid(),
            "stream raw invalid after destination destruction");
      check(!lookup_handle.valid(),
            "stream lookup invalid after destination destruction");
      const auto dead_miss = lookup_handle.find_field("a");
      check(!dead_miss.has_value(),
            "stream lookup after destruction fails");
      if (!dead_miss) {
        check_eq(dead_miss.error().code, error_code::type_mismatch);
        check_eq(dead_miss.error().message, std::string{"expected object"});
      }

      auto second = stream.next();
      check(second.has_value() && second->has_value(),
            "stream handle move second parsed");
      if (!second || !second->has_value()) {
        return;
      }
      stream_document source = std::move(**second);
      const value source_root = source.root();
      const value source_arr_value = source_root["arr"];
      const value source_name = source_root["name"];
      auto source_array = source_arr_value.elements();
      const raw_json_string source_raw =
          *source_name.get_raw_json_string();
      object_lookup source_lookup = source_root.lookup();
      const auto source_found = source_lookup.find_field("b");
      check(source_found.has_value(), "stream lookup finds b before move");
      if (source_found) {
        check_eq(*source_found->get_int64(), std::int64_t{2});
      }

      document_stream target_stream =
          parse_many("{\"t\":9,\"arr\":[9],\"name\":\"target\"}");
      auto target_next = target_stream.next();
      check(target_next.has_value() && target_next->has_value(),
            "stream handle move target parsed");
      if (!target_next || !target_next->has_value()) {
        return;
      }
      stream_document target = std::move(**target_next);
      const value target_root = target.root();
      const value target_t = target_root["t"];
      const raw_json_string target_raw =
          *target_root["name"].get_raw_json_string();
      auto target_array = target_root["arr"].elements();
      object_lookup target_lookup = target_root.lookup();
      const auto target_found = target_lookup.find_field("t");
      check(target_found.has_value(), "target stream lookup finds t");
      if (target_found) {
        check_eq(*target_found->get_int64(), std::int64_t{9});
      }

      target = std::move(source);
      check(!source.valid(), "move-assigned stream source invalid");
      check(!source.root().valid(), "move-assigned stream source root invalid");
      check(target.valid(), "move-assigned stream target valid");
      check_eq(target.source(),
               std::string_view{"{\"b\":2,\"arr\":[30],\"name\":\"second\"}"});
      check(source_root.valid(), "stream handles follow move assignment");
      check_eq(source_root["b"].as_int64(), std::int64_t{2});
      check_eq(source_array.size(), std::size_t{1});
      check_eq(source_array.at(0).as_int64(), std::int64_t{30});
      check_eq(source_name.as_string(), std::string_view{"second"});
      check(source_raw.valid(), "stream raw follows move assignment");
      check_eq(source_raw.raw(), std::string_view{"second"});
      check(source_lookup.valid(), "stream lookup follows move assignment");
      source_lookup.rewind();
      const auto found_b = source_lookup.find_field("b");
      check(found_b.has_value(), "stream lookup after assignment finds b");
      if (found_b) {
        check_eq(*found_b->get_int64(), std::int64_t{2});
      }

      check(!target_root.valid(), "overwritten stream root invalidated");
      check(!target_t.valid(), "overwritten stream value invalidated");
      check_eq(target_t.as_int64(), std::int64_t{0});
      check(!target_raw.valid(), "overwritten stream raw invalidated");
      check(target_raw.raw().empty(),
            "overwritten stream raw view empty");
      check_eq(target_array.size(), std::size_t{0});
      check(!target_lookup.valid(), "overwritten stream lookup invalidated");
      const auto stale = target_lookup.find_field("t");
      check(!stale.has_value(), "invalidated stream lookup misses");
      if (!stale) {
        check_eq(stale.error().code, error_code::type_mismatch);
        check_eq(stale.error().message, std::string{"expected object"});
        check_eq(stale.error().offset, std::size_t{0});
      }

      owning_document_stream owning = parse_many_owning(
          std::string{"{\"x\":1}\n{\"y\":2}"});
      auto first_owned = owning.next();
      check(first_owned.has_value() && first_owned->has_value(),
            "owning stream handle first parsed");
      if (!first_owned || !first_owned->has_value()) {
        return;
      }
      stream_document owned_doc = std::move(**first_owned);
      const value owned_root = owned_doc.root();
      owning_document_stream owning_moved = std::move(owning);
      check_eq(owned_root["x"].as_int64(), std::int64_t{1});
      owning_document_stream owning_assigned;
      owning_assigned = std::move(owning_moved);
      check_eq(owned_root["x"].as_int64(), std::int64_t{1});
      check_eq(owned_doc.get<int>("x").value_or(0), 1);
    }};
