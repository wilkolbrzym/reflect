#include <cstddef>
#include <cstdint>
#include <cstring>
#include <expected>
#include <functional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/mman.h>
#include <unistd.h>
#endif

import reflect;
import reflect.test.harness;

using reflect::engine::document;
using reflect::engine::error;
using reflect::engine::error_code;
using reflect::engine::format::parse_options;
using reflect::json::dom::padded_string;
using reflect::json::dom::padded_string_view;
using reflect::json::dom::parser;
using reflect::json::stream::document_stream;
using reflect::json::stream::stream_format;
using reflect::json::stream::stream_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

static_assert(std::is_same_v<reflect::json::padded_string, padded_string>);
static_assert(
    std::is_same_v<reflect::json::padded_string_view, padded_string_view>);
static_assert(!std::is_copy_constructible_v<padded_string>);
static_assert(std::is_nothrow_move_constructible_v<padded_string>);
static_assert(!std::is_constructible_v<padded_string_view, padded_string&&>);
static_assert(!std::is_copy_constructible_v<parser>);
static_assert(std::is_nothrow_move_constructible_v<parser>);

void check_zero_padding(const char* data, std::size_t size,
                        std::string_view what) {
  for (std::size_t i = 0; i < padded_string::padding_bytes; ++i) {
    if (data[size + i] != '\0') {
      fail(std::string{what} + ": padding byte " + std::to_string(i) +
           " is not zero");
    }
  }
}

void expect_errors_equal(const error& actual, const error& expected,
                         std::string_view what) {
  if (actual.offset != expected.offset || actual.code != expected.code ||
      actual.message != expected.message || actual.line != expected.line ||
      actual.column != expected.column || actual.path != expected.path) {
    fail(std::string{what} + ": error mismatch: got offset=" +
         std::to_string(actual.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(actual.code)) +
         " line=" + std::to_string(actual.line) + " column=" +
         std::to_string(actual.column) + " path=" + quote(actual.path) +
         " message=" + quote(actual.message) + " expected offset=" +
         std::to_string(expected.offset) + " code=" +
         std::to_string(static_cast<unsigned int>(expected.code)) +
         " line=" + std::to_string(expected.line) + " column=" +
         std::to_string(expected.column) + " path=" + quote(expected.path) +
         " message=" + quote(expected.message));
  }
}

void expect_documents_equal(const document& actual, const document& expected,
                            std::string_view what) {
  if (actual.node_count() != expected.node_count() ||
      actual.type() != expected.type() ||
      actual.root().size() != expected.root().size()) {
    fail(std::string{what} + ": document shape mismatch");
  }
  if (reflect::json::stringify(actual) != reflect::json::stringify(expected)) {
    fail(std::string{what} + ": serialized bytes mismatch");
  }
}

bool same_parse_options(const parse_options& left,
                        const parse_options& right) {
  return left.max_depth == right.max_depth &&
         left.allow_trailing == right.allow_trailing &&
         left.validate_utf8 == right.validate_utf8 &&
         left.duplicates == right.duplicates;
}

void expect_streams_equal(document_stream actual, document_stream expected,
                          std::string_view what) {
  std::size_t index = 0;
  for (;;) {
    auto next = actual.next();
    auto want = expected.next();
    if (next.has_value() != want.has_value()) {
      fail(std::string{what} + ": stream error mismatch");
    }
    if (!next) {
      expect_errors_equal(next.error(), want.error(), what);
      return;
    }
    if (!*next != !*want) {
      fail(std::string{what} + ": stream document count mismatch");
    }
    if (!*next) {
      return;
    }
    check_eq((*next)->index(), index);
    check_eq((*want)->index(), index);
    check_eq((*next)->offset(), (*want)->offset());
    check_eq((*next)->source(), (*want)->source());
    ++index;
  }
}

void expect_parse_parity(std::string_view input,
                         const parse_options& options, parser& facade,
                         std::string_view what) {
  auto baseline = reflect::json::parse(input, options);
  auto actual = facade.parse(input, options);
  if (baseline.has_value() != actual.has_value()) {
    fail(std::string{what} + ": success mismatch for " + quote(input));
  }
  if (baseline) {
    expect_documents_equal(*actual, *baseline, what);
  } else {
    expect_errors_equal(actual.error(), baseline.error(), what);
  }
}

template <class T>
void expect_failure(const std::expected<T, error>& result,
                    std::string_view what) {
  if (result) {
    fail(std::string{what} + " unexpectedly succeeded");
  }
}

std::string build_large_records(std::size_t count) {
  std::string out = "[";
  out.reserve(count * 64);
  for (std::size_t i = 0; i < count; ++i) {
    if (i != 0) {
      out.push_back(',');
    }
    out += "{\"id\":";
    out += std::to_string(i);
    out += ",\"name\":\"record-";
    out += std::to_string(i);
    out += "\",\"active\":";
    out += (i % 2 == 0) ? "true" : "false";
    out += ",\"score\":";
    out += std::to_string(static_cast<double>(i) / 8.0);
    out += "}";
  }
  out.push_back(']');
  return out;
}

std::string build_nested_arrays(std::size_t depth) {
  std::string out(depth, '[');
  out += '0';
  out.append(depth, ']');
  return out;
}

// @test dom.padded_string.owning
[[maybe_unused]] static const registrar test_dom_padded_string_owning{
    "dom.padded_string.owning", [] {
      const padded_string empty;
      check_eq(empty.size(), std::size_t{0});
      check(empty.empty(), "default padded_string is empty");
      check(empty.data() != nullptr, "default padded_string data is readable");
      check_eq(empty.view(), std::string_view{});
      check_zero_padding(empty.data(), 0, "default empty");

      const padded_string copied = padded_string::copy("{\"a\":1}");
      check_eq(copied.size(), std::size_t{7});
      check(!copied.empty(), "copied padded_string is non-empty");
      check_eq(copied.view(), std::string_view{"{\"a\":1}"});
      check_zero_padding(copied.data(), copied.size(), "copy");
      check_eq(copied.padding(), copied.data() + copied.size());

      const padded_string constructed{std::string_view{"[]"}};
      check_eq(constructed.view(), std::string_view{"[]"});
      check_zero_padding(constructed.data(), constructed.size(), "ctor");

      std::string reserved = "{}";
      reserved.reserve(256);
      const padded_string taken = padded_string::take(std::move(reserved));
      check_eq(taken.view(), std::string_view{"{}"});
      check_zero_padding(taken.data(), taken.size(), "take reserved");

      std::string small = "x";
      const padded_string taken_small = padded_string::take(std::move(small));
      check_eq(taken_small.view(), std::string_view{"x"});
      check_zero_padding(taken_small.data(), taken_small.size(),
                         "take small");

      const std::string moved_source(100, 'm');
      padded_string moved{std::string_view{moved_source}};
      const char* const moved_data = moved.data();
      padded_string destination = std::move(moved);
      check_eq(destination.view(), std::string_view{moved_source});
      check_eq(destination.data(), moved_data);
      check_eq(moved.size(), std::size_t{0});
      check_eq(moved.view(), std::string_view{});
      check_zero_padding(moved.data(), 0, "moved-from source");
      check_zero_padding(destination.data(), destination.size(),
                         "moved destination");

      padded_string assigned;
      assigned = std::move(destination);
      check_eq(assigned.view(), std::string_view{moved_source});
      check_eq(destination.size(), std::size_t{0});
      check_eq(destination.view(), std::string_view{});
      check_zero_padding(destination.data(), 0, "assigned-from source");
      check_zero_padding(assigned.data(), assigned.size(), "assigned target");

      padded_string replacement{
          std::string_view{"existing-0123456789012345678901234567890123456"}};
      const char* const replacement_data = replacement.data();
      padded_string previous = std::move(replacement);
      replacement = std::move(previous);
      check_eq(previous.size(), std::size_t{0});
      check_zero_padding(previous.data(), 0, "replaced moved-from source");
      padded_string overwritten{
          std::string_view{"target-01234567890123456789012345678901234567"}};
      overwritten = std::move(assigned);
      check_eq(overwritten.view(), std::string_view{moved_source});
      check_eq(assigned.size(), std::size_t{0});
      check_zero_padding(assigned.data(), 0, "overwritten moved-from source");
      (void)replacement_data;

      const padded_string from_empty{std::string_view{}};
      check(from_empty.empty(), "explicit empty padded_string is empty");
      check_eq(from_empty.view(), std::string_view{});
      check_zero_padding(from_empty.data(), 0, "empty explicit");
    }};

// @test dom.padded_string.reuse
[[maybe_unused]] static const registrar test_dom_padded_string_reuse{
    "dom.padded_string.reuse", [] {
      padded_string buffer;
      buffer.reserve(128);
      check(buffer.capacity() >= std::size_t{128},
            "reserve exposes logical padded capacity");
      const std::string first(120, 'a');
      buffer.assign(first);
      check_eq(buffer.size(), first.size());
      check_eq(buffer.view(), std::string_view{first});
      check_zero_padding(buffer.data(), buffer.size(), "first assign");
      const char* const retained = buffer.data();

      buffer.assign("short");
      check_eq(buffer.view(), std::string_view{"short"});
      check(buffer.data() == retained, "smaller assign reuses allocation");
      check_zero_padding(buffer.data(), buffer.size(), "second assign");

      // Assigning a view into the same buffer stages a copy first.
      buffer.assign(buffer.view().substr(1, 3));
      check_eq(buffer.view(), std::string_view{"hor"});
      check_zero_padding(buffer.data(), buffer.size(), "aliased assign");

      buffer.clear();
      check_eq(buffer.size(), std::size_t{0});
      check(buffer.empty(), "cleared padded_string is empty");
      check_eq(buffer.view(), std::string_view{});
      check(buffer.capacity() >= std::size_t{128},
            "clear retains padded capacity");
      check_zero_padding(buffer.data(), 0, "cleared");

      buffer.assign(std::string_view{});
      check(buffer.empty(), "empty assign leaves empty content");
      check_zero_padding(buffer.data(), 0, "empty assign");

      buffer.reserve(0);
      buffer.assign(std::string(200, 'b'));
      check_eq(buffer.size(), std::size_t{200});
      check_zero_padding(buffer.data(), buffer.size(), "grown assign");

      bool threw = false;
      try {
        padded_string too_large;
        too_large.reserve(
            static_cast<std::size_t>(-1) - padded_string::padding_bytes + 1);
      } catch (const std::length_error&) {
        threw = true;
      }
      check(threw, "reserve rejects overflowing capacity");
    }};

// @test dom.padded_string_view.borrowed
[[maybe_unused]] static const registrar test_dom_padded_string_view_borrowed{
    "dom.padded_string_view.borrowed", [] {
      const padded_string owned{std::string_view{"content"}};
      const padded_string_view from_owned{owned};
      check_eq(from_owned.size(), std::size_t{7});
      check(!from_owned.empty(), "owned view is non-empty");
      check_eq(from_owned.view(), std::string_view{"content"});
      check_eq(from_owned.data(), owned.data());
      check_zero_padding(from_owned.data(), from_owned.size(), "from owned");

      const padded_string_view empty_default;
      check_eq(empty_default.size(), std::size_t{0});
      check(empty_default.empty(), "default view is empty");
      check(empty_default.data() != nullptr,
            "default view exposes readable padding");
      check_eq(empty_default.view(), std::string_view{});
      check_zero_padding(empty_default.data(), 0, "default view");

      const padded_string_view null_borrow =
          padded_string_view::borrow(nullptr, 0);
      check(null_borrow.empty(), "null borrow with size 0 is empty");
      check_eq(null_borrow.view(), std::string_view{});
      const padded_string_view null_nonzero =
          padded_string_view::borrow(nullptr, 12);
      check(null_nonzero.empty(), "null borrow normalizes to empty");
      check_eq(null_nonzero.view(), std::string_view{});

      std::string storage = "{\"ok\":true}";
      storage.append(padded_string::padding_bytes, '\0');
      const padded_string_view borrowed =
          padded_string_view::borrow(storage.data(), 11);
      check_eq(borrowed.view(), std::string_view{"{\"ok\":true}"});
      check_eq(borrowed.size(), std::size_t{11});
      check_zero_padding(borrowed.data(), borrowed.size(), "borrowed raw");

      const padded_string_view copied = borrowed;
      check_eq(copied.view(), borrowed.view());
      padded_string_view assigned;
      assigned = copied;
      check_eq(assigned.view(), copied.view());
      check_eq(assigned.padding(), copied.padding());
    }};

// @test dom.parser.parse_parity
[[maybe_unused]] static const registrar test_dom_parser_parse_parity{
    "dom.parser.parse_parity", [] {
      parser facade;
      const std::string_view valid_inputs[] = {
          "null",
          "true",
          "false",
          "0",
          "-0",
          "-0.0",
          "123",
          "-9223372036854775808",
          "9223372036854775807",
          "18446744073709551615",
          "1.25e-3",
          "\"\"",
          "\"plain\"",
          "\"escaped\\n\\t\\\"\\\\/\"",
          "\"\\u0041\\u00e9\\ud83d\\ude00\"",
          "[]",
          "{}",
          "{\"a\":1,\"b\":[true,null,\"x\"],\"c\":{\"d\":-2.5}}",
          "  [ 1 , 2 , { } , [ ] ]  ",
      };
      for (const std::string_view input : valid_inputs) {
        expect_parse_parity(input, parse_options{}, facade, "valid");
        const padded_string padded{input};
        const padded_string_view borrowed{padded};
        auto baseline = reflect::json::parse(input);
        auto from_padded = facade.parse(padded);
        auto from_borrowed = facade.parse(borrowed);
        if (!baseline || !from_padded || !from_borrowed) {
          fail("padded parse unexpectedly failed for " + quote(input));
        }
        expect_documents_equal(*from_padded, *baseline,
                               "padded_string parity");
        expect_documents_equal(*from_borrowed, *baseline,
                               "padded_string_view parity");
      }

      const std::string invalid_utf8 = [] {
        std::string value = "\"";
        value.push_back(static_cast<char>(0xFF));
        value.push_back('"');
        return value;
      }();
      const std::string raw_nul = [] {
        std::string value;
        value.push_back('"');
        value.push_back('a');
        value.push_back('\0');
        value.push_back('b');
        value.push_back('"');
        return value;
      }();
      const std::string_view invalid_inputs[] = {
          "",
          "   \n\t ",
          "{",
          "[1,2",
          "{\"a\":}",
          "{\"a\":1,}",
          "{\"a\":1} trailing",
          "{\"a\":1,\"a\":2}",
          "\"\\uD800\"",
          "\"unterminated",
          "\"bad escape \\q\"",
          invalid_utf8,
          raw_nul,
          "01",
          "1.",
          "1e",
          "1e999",
          "1e-999",
          "-",
          "tru",
          "{\"a\" 1}",
      };
      parse_options rejecting;
      rejecting.duplicates = reflect::engine::format::duplicate_keys::reject;
      for (const std::string_view input : invalid_inputs) {
        expect_parse_parity(input, parse_options{}, facade, "default error");
        expect_parse_parity(input, rejecting, facade, "reject error");
        const padded_string padded{input};
        auto baseline = reflect::json::parse(input);
        auto actual = facade.parse(padded);
        if (baseline.has_value() != actual.has_value()) {
          fail("padded success parity mismatch for " + quote(input));
        }
        if (baseline) {
          expect_documents_equal(*actual, *baseline, "padded success parity");
        } else {
          expect_errors_equal(actual.error(), baseline.error(),
                              "padded error parity");
        }
      }

      parse_options first_wins;
      first_wins.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      constexpr std::string_view duplicate_doc = "{\"k\":1,\"k\":2}";
      auto first = facade.parse(duplicate_doc, first_wins);
      auto last = facade.parse(duplicate_doc);
      if (!first || !last) {
        fail("duplicate policy parse failed");
      }
      check_eq(first->root()["k"].as_int64(), std::int64_t{1});
      check_eq(last->root()["k"].as_int64(), std::int64_t{2});
      check(facade.options().duplicates ==
                reflect::engine::format::duplicate_keys::last_wins,
            "explicit options overload must not mutate stored options");
    }};

// @test dom.parser.options_policies
[[maybe_unused]] static const registrar test_dom_parser_options_policies{
    "dom.parser.options_policies", [] {
      parser facade;
      constexpr std::string_view duplicate_doc = "{\"a\":1,\"a\":2}";
      parse_options reject_options;
      reject_options.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto rejected = facade.parse(duplicate_doc, reject_options);
      if (rejected) {
        fail("duplicate reject unexpectedly succeeded");
      }
      check_eq(rejected.error().code, error_code::duplicate_key);
      expect_parse_parity(duplicate_doc, reject_options, facade,
                          "duplicate reject parity");

      parse_options allow_trailing;
      allow_trailing.allow_trailing = true;
      auto trailing_ok = facade.parse("{\"a\":1} not-json", allow_trailing);
      if (!trailing_ok) {
        fail("allow_trailing parse failed: " +
             reflect::test::describe(trailing_ok.error()));
      }
      check_eq(trailing_ok->root()["a"].as_int64(), std::int64_t{1});
      expect_parse_parity("{\"a\":1} not-json", allow_trailing, facade,
                          "allow_trailing parity");
      expect_parse_parity("{\"a\":1} not-json", parse_options{}, facade,
                          "trailing reject parity");

      parse_options utf8_lenient;
      utf8_lenient.validate_utf8 = false;
      std::string bad_utf8 = "\"";
      bad_utf8.push_back(static_cast<char>(0xC3));
      bad_utf8.push_back('"');
      expect_parse_parity(bad_utf8, utf8_lenient, facade, "utf8 lenient");
      expect_parse_parity(bad_utf8, parse_options{}, facade, "utf8 strict");
      auto strict = facade.parse(bad_utf8);
      if (strict) {
        fail("strict utf8 parse unexpectedly succeeded");
      }
      check_eq(strict.error().code, error_code::invalid_utf8);

      parse_options zero_depth;
      zero_depth.max_depth = 0;
      auto scalar_ok = facade.parse("42", zero_depth);
      if (!scalar_ok) {
        fail("depth 0 scalar root rejected");
      }
      auto container_fail = facade.parse("[]", zero_depth);
      if (container_fail) {
        fail("depth 0 container root accepted");
      }
      check_eq(container_fail.error().code, error_code::max_depth);
      expect_parse_parity("[]", zero_depth, facade, "depth 0 container");

      parse_options one_depth;
      one_depth.max_depth = 1;
      auto one_ok = facade.parse("{\"a\":1}", one_depth);
      if (!one_ok) {
        fail("depth 1 flat object rejected");
      }
      auto one_fail = facade.parse("{\"a\":[1]}", one_depth);
      if (one_fail) {
        fail("depth 1 nested object accepted");
      }
      check_eq(one_fail.error().code, error_code::max_depth);

      parse_options deep;
      deep.max_depth = 4096;
      const std::string depth_1024 = build_nested_arrays(1024);
      const std::string depth_1025 = build_nested_arrays(1025);
      auto accepted = facade.parse(depth_1024, deep);
      if (!accepted) {
        fail("depth 1024 rejected: " +
             reflect::test::describe(accepted.error()));
      }
      auto refused = facade.parse(depth_1025, deep);
      if (refused) {
        fail("depth 1025 accepted past recursive DOM cap");
      }
      check_eq(refused.error().code, error_code::max_depth);
      expect_parse_parity(depth_1024, deep, facade, "depth 1024");
      expect_parse_parity(depth_1025, deep, facade, "depth 1025");
      expect_parse_parity(build_nested_arrays(2000), deep, facade,
                          "depth 2000");
    }};

// @test dom.parser.reuse_and_state
[[maybe_unused]] static const registrar test_dom_parser_reuse_and_state{
    "dom.parser.reuse_and_state", [] {
      parser facade;
      parse_options options;
      options.duplicates = reflect::engine::format::duplicate_keys::first_wins;
      facade.set_options(options);
      check_eq(facade.options().duplicates,
               reflect::engine::format::duplicate_keys::first_wins);

      std::vector<document> documents;
      documents.reserve(8);
      for (std::size_t i = 0; i < 8; ++i) {
        const std::string input =
            "{\"id\":" + std::to_string(i) + ",\"name\":\"item-" +
            std::to_string(i) + "\"}";
        auto parsed = facade.parse(input);
        if (!parsed) {
          fail("reuse parse failed: " +
               reflect::test::describe(parsed.error()));
        }
        documents.push_back(std::move(*parsed));
      }
      // Earlier documents remain valid after subsequent parses.
      for (std::size_t i = 0; i < documents.size(); ++i) {
        check_eq(documents[i].root()["id"].as_int64(),
                 static_cast<std::int64_t>(i));
        check_eq(documents[i].root()["name"].as_string(),
                 "item-" + std::to_string(i));
      }

      // Failure does not poison later parses or alter stored options.
      for (int iteration = 0; iteration < 16; ++iteration) {
        auto bad = facade.parse("{\"broken\":");
        if (bad) {
          fail("malformed input accepted during reuse loop");
        }
        check_eq(bad.error().code, error_code::unexpected_eof);
        auto good = facade.parse("{\"ok\":true,\"dup\":1,\"dup\":2}");
        if (!good) {
          fail("parse after failure failed");
        }
        check_eq(good->root()["dup"].as_int64(), std::int64_t{1});
        check_eq(facade.options().duplicates,
                 reflect::engine::format::duplicate_keys::first_wins);
      }

      parser moved = std::move(facade);
      auto moved_doc = moved.parse("{\"still\":\"usable\"}");
      if (!moved_doc) {
        fail("moved parser unusable");
      }
      check_eq(moved_doc->root()["still"].as_string(),
               std::string_view{"usable"});

      parser assigned;
      assigned = std::move(moved);
      auto assigned_doc = assigned.parse("{\"after\":3}");
      if (!assigned_doc) {
        fail("move-assigned parser unusable");
      }
      check_eq(assigned_doc->root()["after"].as_int64(), std::int64_t{3});
    }};

// @test dom.parser.parse_many
[[maybe_unused]] static const registrar test_dom_parser_parse_many{
    "dom.parser.parse_many", [] {
      parser facade;
      constexpr std::string_view concatenated =
          "{\"a\":1} [2,3] \"x\" true null -4.5e1";
      document_stream stream = facade.parse_many(concatenated);
      document_stream baseline = reflect::json::parse_many(concatenated);
      std::size_t index = 0;
      for (;;) {
        auto next = stream.next();
        auto expected = baseline.next();
        if (!next || !expected) {
          fail("concatenated parse_many failed");
        }
        if (!*next != !*expected) {
          fail("concatenated document count mismatch");
        }
        if (!*next) {
          break;
        }
        check_eq((*next)->index(), index);
        check_eq((*expected)->index(), index);
        check_eq((*next)->offset(), (*expected)->offset());
        check_eq((*next)->source(), (*expected)->source());
        auto parsed = facade.parse((*next)->source());
        if (!parsed) {
          fail("slice parse failed");
        }
        ++index;
      }
      check_eq(index, std::size_t{6});

      constexpr std::string_view ndjson =
          "{\"id\":1,\"name\":\"a\"}\n{\"id\":2,\"name\":\"b\"}\n\n";
      document_stream lines =
          facade.parse_many(ndjson, stream_format::newline_delimited);
      document_stream expected_lines = reflect::json::parse_many(
          ndjson, stream_format::newline_delimited);
      std::vector<std::int64_t> ids;
      for (;;) {
        auto next = lines.next();
        auto expected = expected_lines.next();
        if (!next || !expected) {
          fail("ndjson parse_many failed");
        }
        if (!*next != !*expected) {
          fail("ndjson count mismatch");
        }
        if (!*next) {
          break;
        }
        check_eq((*next)->source(), (*expected)->source());
        auto parsed = facade.parse((*next)->source());
        if (!parsed) {
          fail("ndjson slice parse failed");
        }
        ids.push_back(parsed->root()["id"].as_int64());
      }
      check_eq(ids.size(), std::size_t{2});
      check_eq(ids[0], std::int64_t{1});
      check_eq(ids[1], std::int64_t{2});

      // Empty and whitespace-only streams yield zero documents.
      for (const std::string_view input : {"", "   \n\t  "}) {
        document_stream empty_stream = facade.parse_many(input);
        auto next = empty_stream.next();
        if (!next) {
          fail("empty parse_many failed");
        }
        check(!*next, "empty parse_many yielded a document");
        auto empty_count = facade.validate_many(input);
        if (!empty_count) {
          fail("empty validate_many failed");
        }
        check_eq(*empty_count, std::size_t{0});
      }

      // Comma-delimited array framing.
      constexpr std::string_view array = " [1, 2, {\"x\":3}] ";
      document_stream array_stream =
          facade.parse_many(array, stream_format::comma_delimited_array);
      document_stream array_expected = reflect::json::parse_many(
          array, stream_format::comma_delimited_array);
      std::size_t array_count = 0;
      for (;;) {
        auto next = array_stream.next();
        auto expected = array_expected.next();
        if (!next || !expected) {
          fail("array parse_many failed");
        }
        if (!*next != !*expected) {
          fail("array count mismatch");
        }
        if (!*next) {
          break;
        }
        check_eq((*next)->source(), (*expected)->source());
        ++array_count;
      }
      check_eq(array_count, std::size_t{3});

      // Malformed second document: error parity with parse_many/validate_many.
      constexpr std::string_view malformed = "{\"a\":1}\n{\"b\":}\n";
      stream_options line_options;
      line_options.format = stream_format::newline_delimited;
      document_stream failing = facade.parse_many(malformed, line_options);
      document_stream failing_expected =
          reflect::json::parse_many(malformed, line_options);
      auto first = failing.next();
      auto first_expected = failing_expected.next();
      if (!first || !*first || !first_expected || !*first_expected) {
        fail("malformed stream first document failed");
      }
      auto failed = failing.next();
      auto failed_expected = failing_expected.next();
      if (failed || failed_expected) {
        fail("malformed stream second document succeeded");
      }
      expect_errors_equal(failed.error(), failed_expected.error(),
                          "malformed stream error");
      check(failed.error().path.starts_with("/1"),
            "stream error path is document-indexed");
      auto validated =
          facade.validate_many(malformed, stream_format::newline_delimited);
      expect_failure(validated, "validate_many malformed stream");
      expect_errors_equal(validated.error(), failed.error(),
                          "validate_many error parity");

      // Stored parser options apply to parse_many and validate_many.
      parse_options strict;
      strict.duplicates = reflect::engine::format::duplicate_keys::reject;
      facade.set_options(strict);
      constexpr std::string_view duplicate_stream =
          "{\"a\":1}\n{\"a\":1,\"a\":2}\n";
      document_stream strict_stream =
          facade.parse_many(duplicate_stream, stream_format::newline_delimited);
      auto strict_first = strict_stream.next();
      if (!strict_first || !*strict_first) {
        fail("strict stream first document failed");
      }
      auto strict_second = strict_stream.next();
      if (strict_second) {
        fail("duplicate stream second document accepted");
      }
      check_eq(strict_second.error().code, error_code::duplicate_key);
      auto strict_count = facade.validate_many(
          duplicate_stream, stream_format::newline_delimited);
      expect_failure(strict_count, "strict validate_many");
      expect_errors_equal(strict_count.error(), strict_second.error(),
                          "strict validate_many parity");
      document_stream strict_baseline = reflect::json::parse_many(
          duplicate_stream, stream_format::newline_delimited, strict);
      auto baseline_first = strict_baseline.next();
      auto baseline_second = strict_baseline.next();
      if (!baseline_first || !*baseline_first || baseline_second) {
        fail("strict baseline stream mismatch");
      }
      expect_errors_equal(strict_second.error(), baseline_second.error(),
                          "strict stream baseline parity");

      // Explicit stream_options override the stored parser options.
      stream_options permissive;
      permissive.format = stream_format::newline_delimited;
      document_stream override_stream =
          facade.parse_many(duplicate_stream, permissive);
      auto override_first = override_stream.next();
      auto override_second = override_stream.next();
      if (!override_first || !*override_first || !override_second ||
          !*override_second) {
        fail("explicit stream_options should override parser options");
      }
      auto override_end = override_stream.next();
      if (!override_end || *override_end) {
        fail("explicit stream_options stream end mismatch");
      }
      auto permissive_count = facade.validate_many(duplicate_stream, permissive);
      if (!permissive_count) {
        fail("explicit stream_options validate_many failed");
      }
      check_eq(*permissive_count, std::size_t{2});

      // Padded input through the view path.
      const padded_string padded{ndjson};
      document_stream padded_stream =
          facade.parse_many(padded.view(), stream_format::newline_delimited);
      auto padded_first = padded_stream.next();
      if (!padded_first || !*padded_first) {
        fail("padded parse_many failed");
      }
    }};

// @test dom.parser.validation_helpers
[[maybe_unused]] static const registrar test_dom_parser_validation_helpers{
    "dom.parser.validation_helpers", [] {
      parser facade;
      constexpr std::string_view valid = "{\"a\":[1,2,3]}";
      if (!facade.validate(valid)) {
        fail("validate rejected valid input");
      }
      check(facade.is_valid(valid), "is_valid accepts valid input");
      if (!facade.validate_dom(valid)) {
        fail("validate_dom rejected valid input");
      }
      const padded_string padded_valid{valid};
      const padded_string_view borrowed_valid{padded_valid};
      if (!facade.validate(padded_valid) || !facade.validate(borrowed_valid) ||
          !facade.is_valid(padded_valid) || !facade.is_valid(borrowed_valid) ||
          !facade.validate_dom(padded_valid) ||
          !facade.validate_dom(borrowed_valid)) {
        fail("padded validation helpers failed on valid input");
      }

      constexpr std::string_view invalid = "{\"a\":}";
      auto baseline_validate = reflect::json::validate(invalid);
      auto actual_validate = facade.validate(invalid);
      if (baseline_validate || actual_validate) {
        fail("validate unexpectedly accepted malformed input");
      }
      expect_errors_equal(actual_validate.error(), baseline_validate.error(),
                          "validate error parity");
      check(!facade.is_valid(invalid), "is_valid rejects malformed input");
      auto dom_invalid = facade.validate_dom(invalid);
      expect_failure(dom_invalid, "validate_dom malformed");
      auto baseline_parse = reflect::json::parse(invalid);
      if (baseline_parse) {
        fail("baseline parse accepted malformed input");
      }
      expect_errors_equal(dom_invalid.error(), baseline_parse.error(),
                          "validate_dom parse error parity");

      // Scanner validation accepts number overflow; DOM validation rejects it.
      constexpr std::string_view overflow = "1e999";
      if (!facade.validate(overflow)) {
        fail("scanner validate rejected overflow spelling");
      }
      auto dom_overflow = facade.validate_dom(overflow);
      expect_failure(dom_overflow, "validate_dom overflow");
      check_eq(dom_overflow.error().code, error_code::number_out_of_range);
      auto parse_overflow = facade.parse(overflow);
      if (parse_overflow) {
        fail("parse accepted overflow");
      }
      expect_errors_equal(dom_overflow.error(), parse_overflow.error(),
                          "validate_dom overflow parity");

      // Scanner validation accepts depth up to hard_max_depth; DOM parse caps
      // recursive nesting at 1024.
      parse_options deep;
      deep.max_depth = 4096;
      facade.set_options(deep);
      const std::string depth_1500 = build_nested_arrays(1500);
      if (!facade.validate(depth_1500)) {
        fail("scanner validate rejected depth 1500 below hard cap");
      }
      auto dom_depth = facade.validate_dom(depth_1500);
      expect_failure(dom_depth, "validate_dom depth 1500");
      auto baseline_depth = facade.parse(depth_1500);
      if (baseline_depth) {
        fail("parse accepted depth 1500 above recursive cap");
      }
      expect_errors_equal(dom_depth.error(), baseline_depth.error(),
                          "validate_dom depth parity");

      parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      facade.set_options(reject);
      auto duplicate_validate =
          facade.validate("{\"k\":1,\"k\":2}");
      expect_failure(duplicate_validate, "validate duplicate reject");
      check_eq(duplicate_validate.error().code, error_code::duplicate_key);
      auto duplicate_dom = facade.validate_dom("{\"k\":1,\"k\":2}");
      expect_failure(duplicate_dom, "validate_dom duplicate reject");
      expect_errors_equal(duplicate_dom.error(), duplicate_validate.error(),
                          "duplicate DOM/scanner parity");
      parse_options reject_override;
      reject_override.duplicates = reflect::engine::format::duplicate_keys::reject;
      auto explicit_validate = facade.validate("{\"k\":1,\"k\":2}",
                                               parse_options{});
      if (!explicit_validate) {
        fail("explicit options validate overload failed");
      }
      auto explicit_dom = facade.validate_dom("{\"k\":1,\"k\":2}",
                                              reject_override);
      expect_failure(explicit_dom, "validate_dom explicit reject");

      parse_options trailing_ok;
      trailing_ok.allow_trailing = true;
      facade.set_options(trailing_ok);
      if (!facade.validate("{} trailing")) {
        fail("validate allow_trailing failed");
      }
      if (!facade.validate_dom("{} trailing")) {
        fail("validate_dom allow_trailing failed");
      }
      facade.set_options(parse_options{});
      expect_failure(facade.validate("{} trailing"), "validate trailing");
      auto trailing_dom = facade.validate_dom("{} trailing");
      expect_failure(trailing_dom, "validate_dom trailing");
      check_eq(trailing_dom.error().code, error_code::trailing_data);

      constexpr std::string_view lines = "{\"a\":1}\n{\"a\":2}\n";
      auto baseline_count = reflect::json::validate_many(
          lines, stream_format::newline_delimited);
      auto actual_count =
          facade.validate_many(lines, stream_format::newline_delimited);
      if (!baseline_count || !actual_count) {
        fail("validate_many parity failed");
      }
      check_eq(*actual_count, *baseline_count);
      check_eq(*actual_count, std::size_t{2});

      auto whitespace_count = facade.validate_many("  \n ");
      if (!whitespace_count) {
        fail("validate_many whitespace failed");
      }
      check_eq(*whitespace_count, std::size_t{0});

      auto bad_lines = facade.validate_many("{\"a\":1}\n[1,]\n",
                                            stream_format::newline_delimited);
      expect_failure(bad_lines, "validate_many malformed");
      auto baseline_bad = reflect::json::validate_many(
          "{\"a\":1}\n[1,]\n", stream_format::newline_delimited);
      if (baseline_bad) {
        fail("baseline validate_many accepted malformed");
      }
      expect_errors_equal(bad_lines.error(), baseline_bad.error(),
                          "validate_many error parity");
    }};

// @test dom.parser.edge_large
[[maybe_unused]] static const registrar test_dom_parser_edge_large{
    "dom.parser.edge_large", [] {
      parser facade;
      const std::string large = build_large_records(8192);
      check(large.size() > 400000, "large payload is substantial");
      auto baseline = reflect::json::parse(large);
      auto actual = facade.parse(large);
      if (!baseline || !actual) {
        fail("large parse failed");
      }
      expect_documents_equal(*actual, *baseline, "large parity");
      check_eq(actual->root().size(), std::size_t{8192});
      check_eq(actual->root()[8191]["id"].as_int64(), std::int64_t{8191});

      const padded_string padded{large};
      check_zero_padding(padded.data(), padded.size(), "large padded");
      auto padded_parsed = facade.parse(padded);
      if (!padded_parsed) {
        fail("large padded parse failed");
      }
      expect_documents_equal(*padded_parsed, *baseline,
                             "large padded parity");

      const std::string long_string =
          "\"" + std::string(100000, 'x') + "\"";
      auto string_parsed = facade.parse(long_string);
      if (!string_parsed) {
        fail("long string parse failed");
      }
      check_eq(string_parsed->root().as_string().size(), std::size_t{100000});
      const padded_string long_padded{long_string};
      auto string_padded = facade.parse(padded_string_view{long_padded});
      if (!string_padded) {
        fail("long padded string parse failed");
      }
      check_eq(string_padded->root().as_string(),
               string_parsed->root().as_string());

      const std::string escaped = "\"\\u0041" +
                                  std::string(2000, 'b') + "\"";
      auto escaped_parsed = facade.parse(escaped);
      if (!escaped_parsed) {
        fail("escaped string parse failed");
      }
      check_eq(escaped_parsed->root().as_string().size(), std::size_t{2001});

      constexpr std::string_view unicode = "\"caf\\u00e9 \\ud83d\\ude00\"";
      auto unicode_parsed = facade.parse(unicode);
      if (!unicode_parsed) {
        fail("unicode parse failed");
      }
      std::string expected_unicode = "caf";
      expected_unicode.push_back(static_cast<char>(0xC3));
      expected_unicode.push_back(static_cast<char>(0xA9));
      expected_unicode.push_back(' ');
      expected_unicode.push_back(static_cast<char>(0xF0));
      expected_unicode.push_back(static_cast<char>(0x9F));
      expected_unicode.push_back(static_cast<char>(0x98));
      expected_unicode.push_back(static_cast<char>(0x80));
      check_eq(unicode_parsed->root().as_string(), expected_unicode);

      // Large input error stays exact at the end of the document.
      std::string truncated = large;
      truncated.pop_back();
      auto truncated_parsed = facade.parse(truncated);
      auto truncated_baseline = reflect::json::parse(truncated);
      if (truncated_parsed || truncated_baseline) {
        fail("truncated large input parsed");
      }
      expect_errors_equal(truncated_parsed.error(),
                          truncated_baseline.error(),
                          "large truncated parity");

      // Invalid byte late in a large padded buffer.
      std::string late_bad = "\"";
      late_bad.append(4096, 'a');
      late_bad.push_back(static_cast<char>(0x80));
      late_bad.push_back('"');
      const padded_string late_padded{late_bad};
      auto late_parsed = facade.parse(late_padded);
      auto late_baseline = reflect::json::parse(late_bad);
      if (late_parsed || late_baseline) {
        fail("late invalid utf8 parsed");
      }
      expect_errors_equal(late_parsed.error(), late_baseline.error(),
                          "late invalid utf8 parity");
    }};

template <class P>
concept borrows_temporary_input = requires(P& parser_ref) {
  parser_ref.parse_borrowed(padded_string{std::string_view{"{}"}});
};
static_assert(!borrows_temporary_input<parser>);

bool view_within_buffer(std::string_view view,
                        const padded_string& buffer) noexcept {
  if (view.data() == nullptr) {
    return false;
  }
  const std::less<const char*> less;
  const char* const begin = buffer.data();
  const char* const end = begin + buffer.size();
  return !less(view.data(), begin) &&
         !less(end, view.data() + view.size());
}

void expect_borrowed_parity(const std::string& input,
                            const parse_options& options, parser& facade,
                            std::string_view what) {
  auto baseline = reflect::json::parse(input, options);
  const padded_string padded{input};
  auto actual = facade.parse_borrowed(padded_string_view{padded}, options);
  if (baseline.has_value() != actual.has_value()) {
    fail(std::string{what} + ": borrowed success mismatch for " + quote(input));
  }
  if (baseline) {
    expect_documents_equal(*actual, *baseline, what);
    check_eq(reflect::json::stringify(*actual),
             reflect::json::stringify(*baseline));
  } else {
    expect_errors_equal(actual.error(), baseline.error(), what);
  }
}

// @test dom.borrowed.parse_parity
[[maybe_unused]] static const registrar test_dom_borrowed_parse_parity{
    "dom.borrowed.parse_parity", [] {
      parser facade;
      std::vector<std::string> inputs;
      for (const std::string_view input : {
               "null", "true", "false", "0", "-0", "42",
               "-9223372036854775808", "9223372036854775807",
               "18446744073709551616", "123.5", "-0.0", "1.5e10",
               "0.0000001", "1e308", "[]", "{}", "[1,2,3]",
               "{\"a\":1,\"b\":[true,false,null]}", "\"plain string\"",
               "\"a\\nb\\t\\\"c\\\\d\\/e\"", "\"\\u00e9\"",
               "\"\\ud83d\\ude00\"", "\"caf\xc3\xa9\"",
               "{\"plain\":\"value\",\"esc\":\"line\\nbreak\","
               "\"\\u006bey\":1}",
               "{\"k\":1,\"k\":2}",
               "{\"\\u006b\":1,\"k\":2}",
               "{\"k\":1,\"\\u006b\":2}",
               "{\"\\u006b\":1,\"\\u006b\":2}",
               "{\"a\":1,\"a\":2,\"b\":3,\"b\":4}",
               "[[[[[1]]]]]"}) {
        inputs.emplace_back(input);
      }
      inputs.emplace_back("\"" + std::string(200, 'x') + "\"");
      inputs.emplace_back("\"\\u0041" + std::string(200, 'b') + "\\n\"");
      inputs.emplace_back(build_nested_arrays(127));
      inputs.emplace_back(build_nested_arrays(130));
      inputs.emplace_back(build_large_records(32));
      inputs.emplace_back("{\"a\":\"" + std::string(4096, 'z') + "\"}");

      std::string bad_utf8{"\""};
      bad_utf8.append(80, 'a');
      bad_utf8.push_back(static_cast<char>(0xC3));
      bad_utf8.push_back('"');
      inputs.push_back(bad_utf8);

      for (const std::string& input : inputs) {
        expect_borrowed_parity(input, parse_options{}, facade,
                               "borrowed default parity");
        parse_options first_wins;
        first_wins.duplicates =
            reflect::engine::format::duplicate_keys::first_wins;
        expect_borrowed_parity(input, first_wins, facade,
                               "borrowed first_wins parity");
        parse_options reject;
        reject.duplicates =
            reflect::engine::format::duplicate_keys::reject;
        expect_borrowed_parity(input, reject, facade,
                               "borrowed reject parity");
      }

      for (const std::string_view invalid : {
               "", " ", "[1,]", "{\"a\":1,", "\"unterminated",
               "\"bad\\x\"", "\"unpaired\\ud800\"", "{\"a\":1} trailing",
               "[1 2]", "tru", "01", "1e309", "{\"a\":\"\\uD83D\"}",
               "{\"a\":1,}", "{]", "[1,2", "\t\n[]x"}) {
        expect_borrowed_parity(std::string{invalid}, parse_options{}, facade,
                               "borrowed error parity");
      }

      parse_options deep;
      deep.max_depth = 4096;
      expect_borrowed_parity(build_nested_arrays(1024), deep, facade,
                             "borrowed depth 1024 parity");
      expect_borrowed_parity(build_nested_arrays(1025), deep, facade,
                             "borrowed depth 1025 parity");

      // Stored options apply to parse_borrowed and are not modified by the
      // explicit-options overload.
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      facade.set_options(first_wins);
      const padded_string duplicate{"{\"k\":1,\"k\":2}"};
      auto stored = facade.parse_borrowed(padded_string_view{duplicate});
      if (!stored) {
        fail("stored-options borrowed parse failed");
      }
      check_eq(stored->root()["k"].as_int64(), std::int64_t{1});
      const padded_string duplicate_again{"{\"k\":1,\"k\":2}"};
      auto explicit_last =
          facade.parse_borrowed(padded_string_view{duplicate_again},
                                parse_options{});
      if (!explicit_last) {
        fail("explicit-options borrowed parse failed");
      }
      check_eq(explicit_last->root()["k"].as_int64(), std::int64_t{2});
      check_eq(facade.options().duplicates,
               reflect::engine::format::duplicate_keys::first_wins);

      // validate_dom follows the borrowed path with identical diagnostics.
      for (const std::string& input : inputs) {
        auto baseline = reflect::json::parse(input);
        const padded_string padded{input};
        auto validated = facade.validate_dom(padded_string_view{padded});
        if (baseline.has_value() != validated.has_value()) {
          fail("borrowed validate_dom success mismatch for " + quote(input));
        }
        if (!baseline) {
          expect_errors_equal(validated.error(), baseline.error(),
                              "borrowed validate_dom error parity");
        }
      }
    }};

// @test dom.borrowed.zero_copy_lifetime
[[maybe_unused]] static const registrar test_dom_borrowed_zero_copy_lifetime{
    "dom.borrowed.zero_copy_lifetime", [] {
      parser facade;
      padded_string buffer;
      buffer.reserve(128);
      const std::string first =
          "{\"a\":\"hello\",\"b\":\"x\\ny\",\"c\":12.5,"
          "\"\\u0064\":\"owned\"}";
      buffer.assign(first);
      auto parsed = facade.parse_borrowed(padded_string_view{buffer});
      if (!parsed) {
        fail("zero-copy parse failed: " +
             reflect::test::describe(parsed.error()));
      }
      document doc = std::move(*parsed);
      check_eq(doc.root()["a"].as_string(), "hello");
      check_eq(doc.root()["b"].as_string(), "x\ny");
      check_eq(doc.root()["c"].as_double(), 12.5);
      check_eq(doc.root()["d"].as_string(), "owned");
      check(view_within_buffer(doc.root()["a"].as_string(), buffer),
            "unescaped string borrows caller buffer");
      check(view_within_buffer(doc.root().key_at(0), buffer),
            "unescaped key borrows caller buffer");
      check(!view_within_buffer(doc.root()["b"].as_string(), buffer),
            "escaped string is decoded into document storage");
      check(!view_within_buffer(doc.root().key_at(3), buffer),
            "escaped key is decoded into document storage");

      // Mutating the live buffer while the document exists is outside the
      // stable-value contract; memory remains safe while the buffer lives,
      // borrowed views follow the bytes, and decoded views keep their own
      // storage. Callers must treat mutation as invalidating the document.
      const std::string second =
          "{\"a\":\"HELLO\",\"b\":\"x\\ny\",\"c\":12.5,"
          "\"\\u0064\":\"owned\"}";
      check_eq(second.size(), first.size());
      buffer.assign(second);
      check_eq(doc.root()["a"].as_string(), "HELLO");
      check_eq(doc.root()["b"].as_string(), "x\ny");
      check_eq(doc.root()["d"].as_string(), "owned");
      auto second_baseline = reflect::json::parse(second);
      if (!second_baseline) {
        fail("baseline parse failed after mutation");
      }
      check_eq(reflect::json::stringify(doc),
               reflect::json::stringify(*second_baseline));

      // A document whose ranges are all decoded owns every byte it reads and
      // stays valid after the caller buffer is destroyed.
      document decoded_only;
      {
        padded_string scoped{
            "{\"\\u0076alue\":\"line\\nbreak\"}"};
        auto borrowed = facade.parse_borrowed(padded_string_view{scoped});
        if (!borrowed) {
          fail("scoped borrowed parse failed");
        }
        decoded_only = std::move(*borrowed);
      }
      check_eq(decoded_only.root()["value"].as_string(), "line\nbreak");
      check_eq(reflect::json::stringify(decoded_only),
               "{\"value\":\"line\\nbreak\"}");

      // parse_into_borrowed reuses structural capacity and follows the same
      // borrow contract; failure resets the document.
      padded_string reused;
      reused.reserve(128);
      reused.assign("{\"borrowed\":\"text\",\"esc\":\"a\\nb\"}");
      document slot;
      auto into = facade.parse_into_borrowed(slot, padded_string_view{reused});
      if (!into) {
        fail("parse_into_borrowed failed");
      }
      check(view_within_buffer(slot.root()["borrowed"].as_string(), reused),
            "parse_into_borrowed string borrows caller buffer");
      check_eq(slot.root()["esc"].as_string(), "a\nb");
      const padded_string broken{"["};
      auto failed =
          facade.parse_into_borrowed(slot, padded_string_view{broken});
      if (failed) {
        fail("parse_into_borrowed accepted broken input");
      }
      check_eq(slot.node_count(), std::size_t{0});
      check(slot.empty(), "failed parse_into_borrowed resets document");
    }};

// @test dom.borrowed.literal_key_lookup
[[maybe_unused]] static const registrar test_dom_borrowed_literal_key_lookup{
    "dom.borrowed.literal_key_lookup", [] {
      parser facade;
      padded_string buffer;
      buffer.assign(
          "{\"\":0,\"a\":1,\"ab\":2,\"abc\":3,\"abcd\":4,\"abcde\":5,"
          "\"abcdef\":6,\"abcdefg\":7,\"abcdefgh\":8,\"abcdefghi\":9,"
          "\"abcdefghijklmnop\":16,\"a\\u0000b\":31,"
          "\"\\u0076alue\":32,\"text\":\"borrowed\"}");
      auto parsed = facade.parse_borrowed(padded_string_view{buffer});
      if (!parsed) {
        fail("borrowed literal lookup parse failed: " +
             reflect::test::describe(parsed.error()));
      }
      document doc = std::move(*parsed);
      const auto root = doc.root();
      check_eq(root[""].as_int64(), std::int64_t{0});
      check_eq(root["a"].as_int64(), std::int64_t{1});
      check_eq(root["ab"].as_int64(), std::int64_t{2});
      check_eq(root["abc"].as_int64(), std::int64_t{3});
      check_eq(root["abcd"].as_int64(), std::int64_t{4});
      check_eq(root["abcde"].as_int64(), std::int64_t{5});
      check_eq(root["abcdef"].as_int64(), std::int64_t{6});
      check_eq(root["abcdefg"].as_int64(), std::int64_t{7});
      check_eq(root["abcdefgh"].as_int64(), std::int64_t{8});
      check_eq(root["abcdefghi"].as_int64(), std::int64_t{9});
      check_eq(root["abcdefghijklmnop"].as_int64(), std::int64_t{16});
      check_eq(root["a\0b"].as_int64(), std::int64_t{31});
      check_eq(root[std::string_view{"a\0b", 3}].as_int64(),
               std::int64_t{31});
      check_eq(root["value"].as_int64(), std::int64_t{32});
      check_eq(root[std::string_view{"value"}].as_int64(),
               std::int64_t{32});
      check_eq(root["text"].as_string(), "borrowed");
      check(view_within_buffer(root["text"].as_string(), buffer),
            "borrowed string keeps caller storage");
      check_eq(root[std::string_view{"abcdefghijklmnop"}].as_int64(),
               std::int64_t{16});
      check(root["missing"].valid(), "missing key returns stored null");
      check(root["missing"].is_null(), "missing key is null");
      check(!root[std::string_view{"missing"}].is_int64(),
            "missing runtime key is not integer");
    }};

// @test dom.borrowed.reuse_and_workspace
[[maybe_unused]] static const registrar test_dom_borrowed_reuse_and_workspace{
    "dom.borrowed.reuse_and_workspace", [] {
      parser facade;
      padded_string first_input{
          "{\"id\":1,\"name\":\"first\",\"tags\":[\"a\",\"b\"]}"};
      padded_string second_input{
          "{\"id\":2,\"name\":\"second\",\"nested\":[1,2,3],"
          "\"escaped\":\"x\\ty\"}"};
      auto first = facade.parse_borrowed(padded_string_view{first_input});
      auto second = facade.parse_borrowed(padded_string_view{second_input});
      if (!first || !second) {
        fail("repeated borrowed parse failed");
      }
      check_eq(first->root()["id"].as_int64(), std::int64_t{1});
      check_eq(first->root()["name"].as_string(), "first");
      check_eq(second->root()["id"].as_int64(), std::int64_t{2});
      check_eq(second->root()["name"].as_string(), "second");
      check_eq(second->root()["escaped"].as_string(), "x\ty");

      parse_options last_wins;
      last_wins.duplicates =
          reflect::engine::format::duplicate_keys::last_wins;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options reject;
      reject.duplicates =
          reflect::engine::format::duplicate_keys::reject;

      padded_string bad{"{\"broken\":"};
      for (int iteration = 0; iteration < 8; ++iteration) {
        auto bad_result = facade.parse_borrowed(padded_string_view{bad});
        auto bad_baseline = reflect::json::parse("{\"broken\":");
        if (bad_result || bad_baseline) {
          fail("malformed borrowed input accepted during reuse loop");
        }
        expect_errors_equal(bad_result.error(), bad_baseline.error(),
                            "reuse loop error parity");
        padded_string good{"{\"dup\":1,\"dup\":2,"
                           "\"\\u006b\":3,\"k\":4,\"text\":\"ok\"}"};
        const std::string good_text{good.data(), good.size()};
        for (const parse_options& options :
             {last_wins, first_wins, reject}) {
          expect_borrowed_parity(good_text, options, facade,
                                 "reuse loop borrowed parity");
        }
        auto actual =
            facade.parse_borrowed(padded_string_view{good}, last_wins);
        if (!actual) {
          fail("good borrowed parse failed after failure");
        }
        check_eq(actual->root()["dup"].as_int64(), std::int64_t{2});
        check_eq(actual->root()["k"].as_int64(), std::int64_t{4});
      }

      // A moved parser keeps its workspace and options.
      parser moved = std::move(facade);
      padded_string moved_input{"{\"moved\":true}"};
      auto moved_doc =
          moved.parse_borrowed(padded_string_view{moved_input});
      if (!moved_doc) {
        fail("moved parser borrowed parse failed");
      }
      check_eq(moved_doc->root()["moved"].as_bool(), true);
      parser assigned;
      assigned = std::move(moved);
      padded_string assigned_input{"{\"assigned\":7}"};
      auto assigned_doc =
          assigned.parse_borrowed(padded_string_view{assigned_input});
      if (!assigned_doc) {
        fail("move-assigned parser borrowed parse failed");
      }
      check_eq(assigned_doc->root()["assigned"].as_int64(), std::int64_t{7});
    }};

// @test dom.parser.parse_into_reuse
[[maybe_unused]] static const registrar test_dom_parser_parse_into_reuse{
    "dom.parser.parse_into_reuse", [] {
      parser facade;
      const std::string first = build_large_records(64);
      const std::string second =
          "{\"name\":\"second\",\"values\":[1,2,3,4],\"esc\":\"a\\nb\"}";
      auto baseline_first = reflect::json::parse(first);
      if (!baseline_first) {
        fail("baseline first parse failed");
      }
      document out;
      auto first_result = facade.parse_into(out, first);
      if (!first_result) {
        fail("parse_into first failed: " +
             reflect::test::describe(first_result.error()));
      }
      expect_documents_equal(out, *baseline_first, "parse_into first");
      const std::size_t first_capacity = out.capacity();
      check(first_capacity >= out.node_count(),
            "parse_into capacity covers the document");

      auto repeat_result = facade.parse_into(out, first);
      if (!repeat_result) {
        fail("parse_into repeat failed");
      }
      check_eq(out.capacity(), first_capacity);
      check_eq(out.root().size(), std::size_t{64});
      check_eq(out.root()[63]["id"].as_int64(), std::int64_t{63});
      expect_documents_equal(out, *baseline_first, "parse_into repeat");

      auto second_result = facade.parse_into(out, second);
      if (!second_result) {
        fail("parse_into second failed");
      }
      auto baseline_second = reflect::json::parse(second);
      if (!baseline_second) {
        fail("baseline second parse failed");
      }
      expect_documents_equal(out, *baseline_second, "parse_into second");
      check_eq(out.root()["esc"].as_string(), "a\nb");

      // Failure returns the exact error and resets out to an empty document.
      auto failed = facade.parse_into(out, "{\"broken\":");
      auto failed_baseline = reflect::json::parse("{\"broken\":");
      if (failed || failed_baseline) {
        fail("parse_into accepted broken input");
      }
      expect_errors_equal(failed.error(), failed_baseline.error(),
                          "parse_into error parity");
      check_eq(out.node_count(), std::size_t{0});
      check(out.empty(), "failed parse_into resets document");

      auto recovered = facade.parse_into(out, "{\"ok\":true}");
      if (!recovered) {
        fail("parse_into after failure failed");
      }
      check_eq(out.root()["ok"].as_bool(), true);

      // Explicit options override stored options for that call only.
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      auto explicit_result =
          facade.parse_into(out, "{\"k\":1,\"k\":2}", first_wins);
      if (!explicit_result) {
        fail("parse_into explicit options failed");
      }
      check_eq(out.root()["k"].as_int64(), std::int64_t{1});
      check_eq(facade.options().duplicates,
               reflect::engine::format::duplicate_keys::last_wins);
      facade.set_options(first_wins);
      auto stored_result = facade.parse_into(out, "{\"k\":1,\"k\":2}");
      if (!stored_result) {
        fail("parse_into stored options failed");
      }
      check_eq(out.root()["k"].as_int64(), std::int64_t{1});
      facade.set_options(parse_options{});

      // Padded view overload parses owned text and keeps document ownership.
      padded_string padded{"{\"padded\":\"value\"}"};
      auto padded_result = facade.parse_into(out, padded_string_view{padded});
      if (!padded_result) {
        fail("parse_into padded view failed");
      }
      check_eq(out.root()["padded"].as_string(), "value");

      // Move-assigned parser still reuses slots.
      parser moved;
      moved = std::move(facade);
      auto moved_result = moved.parse_into(out, "[1,2,3]");
      if (!moved_result) {
        fail("moved parser parse_into failed");
      }
      check_eq(out.root().size(), std::size_t{3});
      check_eq(out.root()[2].as_int64(), std::int64_t{3});
    }};

#if defined(__unix__) || defined(__APPLE__)
// Places payload at the end of a readable page followed by a PROT_NONE page
// so any read past input.size() faults.
class guarded_payload {
 public:
  explicit guarded_payload(std::string_view payload) {
    const long raw_page = ::sysconf(_SC_PAGESIZE);
    if (raw_page <= 0) {
      return;
    }
    page_size_ = static_cast<std::size_t>(raw_page);
    if (payload.size() > page_size_) {
      return;
    }
    void* mapping = ::mmap(nullptr, page_size_ * 2, PROT_READ | PROT_WRITE,
                           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (mapping == MAP_FAILED) {
      return;
    }
    mapping_ = mapping;
    char* base = static_cast<char*>(mapping_);
    if (::mprotect(base + page_size_, page_size_, PROT_NONE) != 0) {
      close_mapping();
      return;
    }
    char* const destination = base + page_size_ - payload.size();
    data_ = destination;
    size_ = payload.size();
    if (!payload.empty()) {
      std::memcpy(destination, payload.data(), payload.size());
    }
  }
  ~guarded_payload() { close_mapping(); }
  guarded_payload(const guarded_payload&) = delete;
  guarded_payload& operator=(const guarded_payload&) = delete;

  bool valid() const noexcept { return mapping_ != nullptr; }
  std::string_view view() const noexcept {
    return {data_, data_ == nullptr ? std::size_t{0} : size_};
  }
  void set_size(std::size_t size) noexcept { size_ = size; }

 private:
  void close_mapping() noexcept {
    if (mapping_ != nullptr) {
      ::munmap(mapping_, page_size_ * 2);
      mapping_ = nullptr;
    }
  }

  void* mapping_ = nullptr;
  std::size_t page_size_ = 0;
  const char* data_ = nullptr;
  std::size_t size_ = 0;
};
#endif

// @test dom.padded.tail_boundary_parity
[[maybe_unused]] static const registrar test_dom_padded_tail_boundary_parity{
    "dom.padded.tail_boundary_parity", [] {
      parser facade;
      for (std::size_t length = 0; length <= 130; ++length) {
        std::string input = "{\"k\":\"";
        input.append(length, 'a');
        input += "\",\"n\":123}";
        auto baseline = reflect::json::parse(input);
        const padded_string padded{std::string_view{input}};
        const padded_string_view view{padded};
        auto via_padded = facade.parse(padded);
        auto via_view = facade.parse(view);
        auto via_borrowed = facade.parse_borrowed(view);
        document slot;
        auto via_into = facade.parse_into(slot, view);
        if (!baseline || !via_padded || !via_view || !via_borrowed ||
            !via_into) {
          fail("padded tail parse failed at length " +
               std::to_string(length));
        }
        expect_documents_equal(*via_padded, *baseline, "padded tail");
        expect_documents_equal(*via_view, *baseline, "view tail");
        expect_documents_equal(*via_borrowed, *baseline, "borrowed tail");
        expect_documents_equal(slot, *baseline, "into tail");
      }

      // Padding bytes are only required to be readable, not zero. Fill them
      // with quote, backslash, control, and non-ASCII bytes and verify every
      // padded path masks them out identically.
      for (std::size_t length = 0; length <= 96; ++length) {
        std::string input = "\"";
        input.append(length, 'b');
        input += "\"";
        auto baseline = reflect::json::parse(input);
        std::vector<char> storage(input.size() +
                                  padded_string::padding_bytes);
        if (!input.empty()) {
          std::memcpy(storage.data(), input.data(), input.size());
        }
        const unsigned char junk[] = {'"', '\\', 0x01, 0x1F,
                                      0x80, 0xC3, '}', ','};
        for (std::size_t i = input.size(); i < storage.size(); ++i) {
          storage[i] = static_cast<char>(junk[i % sizeof(junk)]);
        }
        const padded_string_view view =
            padded_string_view::borrow(storage.data(), input.size());
        auto actual = facade.parse(view);
        auto borrowed = facade.parse_borrowed(view);
        if (!baseline || !actual || !borrowed) {
          fail("garbage-padded parse failed at length " +
               std::to_string(length));
        }
        expect_documents_equal(*actual, *baseline, "garbage padding parse");
        expect_documents_equal(*borrowed, *baseline,
                               "garbage padding borrowed");
      }

      // Error offsets and messages near 32/64-byte block boundaries.
      for (std::size_t length = 0; length <= 130; ++length) {
        const std::string variants[] = {
            "\"" + std::string(length, 'a'),
            "[\"" + std::string(length, 'a') + "\"\x01]",
            "[\"" + std::string(length, 'a') + "\"\xC3]",
            "[" + std::string(length, ' ') + "]",
        };
        for (const std::string& input : variants) {
          auto baseline = reflect::json::parse(input);
          const padded_string padded{std::string_view{input}};
          auto actual = facade.parse(padded_string_view{padded});
          auto borrowed = facade.parse_borrowed(padded_string_view{padded});
          if (baseline.has_value() != actual.has_value() ||
              baseline.has_value() != borrowed.has_value()) {
            fail("padded error success mismatch at length " +
                 std::to_string(length));
          }
          if (baseline) {
            expect_documents_equal(*actual, *baseline, "error parity ok");
          } else {
            expect_errors_equal(actual.error(), baseline.error(),
                                "padded error parity");
            expect_errors_equal(borrowed.error(), baseline.error(),
                                "padded borrowed error parity");
          }
        }
      }

#if defined(__unix__) || defined(__APPLE__)
      // Unpadded parse paths must never read past input.size().
      const std::string guarded_input =
          "{\"k\":\"plain unpadded tail\",\"n\":[1,2,3]}";
      guarded_payload guarded{std::string_view{guarded_input}};
      if (guarded.valid()) {
        guarded.set_size(guarded_input.size());
        auto baseline = reflect::json::parse(guarded_input);
        auto actual = reflect::json::parse(guarded.view());
        auto facade_doc = facade.parse(guarded.view());
        if (!baseline || !actual || !facade_doc) {
          fail("guarded unpadded parse failed");
        }
        expect_documents_equal(*actual, *baseline, "guarded unpadded parse");
        expect_documents_equal(*facade_doc, *baseline,
                               "guarded facade unpadded parse");
      }
#endif
    }};

// @test dom.padded.edge_cases
[[maybe_unused]] static const registrar test_dom_padded_edge_cases{
    "dom.padded.edge_cases", [] {
      parser facade;
      const auto garbage_storage = [](std::string_view input,
                                      unsigned seed) {
        static constexpr unsigned char junk[] = {
            '"',  '\\', 0x01, 0x1F, 0x80, 0xC3, '}',  ',',
            '[',  ']',  '{',  ':',  '0',  't',  'r',  'u',
            'e',  'n',  0xFF, 0xC0, 0x00, 0x7F, 0x0B, 0x06};
        std::string storage(input.size() + padded_string::padding_bytes,
                            '\0');
        if (!input.empty()) {
          std::memcpy(storage.data(), input.data(), input.size());
        }
        for (std::size_t i = input.size(); i < storage.size(); ++i) {
          storage[i] = static_cast<char>(
              junk[(i + static_cast<std::size_t>(seed) * 5U) %
                   (sizeof(junk) / sizeof(junk[0]))]);
        }
        return storage;
      };

      const auto check_paths = [&](const std::string& input,
                                   const parse_options& options,
                                   std::string_view what) {
        auto baseline = reflect::json::parse(input, options);
        const padded_string padded{std::string_view{input}};
        const padded_string_view owned_view{padded};
        const std::string storage = garbage_storage(input, 1);
        const padded_string_view junk_view =
            padded_string_view::borrow(storage.data(), input.size());

        auto check_doc = [&](const auto& actual, std::string_view path) {
          if (baseline.has_value() != actual.has_value()) {
            fail(std::string{what} + " " + std::string{path} +
                 ": success mismatch for " + quote(input));
          }
          if (baseline) {
            expect_documents_equal(*actual, *baseline,
                                   std::string{what} + " " +
                                       std::string{path});
          } else {
            expect_errors_equal(actual.error(), baseline.error(),
                                std::string{what} + " " +
                                    std::string{path});
          }
        };

        check_doc(facade.parse(padded, options), "parse(padded)");
        check_doc(facade.parse(owned_view, options), "parse(owned_view)");
        check_doc(facade.parse(junk_view, options), "parse(junk_view)");
        check_doc(facade.parse_borrowed(junk_view, options),
                  "parse_borrowed(junk_view)");
        check_doc(reflect::json::parser::parse_padded(junk_view.view(),
                                                      options),
                  "parser::parse_padded");
        check_doc(reflect::json::parser::parse_borrowed_padded(
                      junk_view.view(), options),
                  "parser::parse_borrowed_padded");

        document slot;
        auto into = facade.parse_into(slot, junk_view, options);
        if (baseline.has_value() != into.has_value()) {
          fail(std::string{what} + " parse_into: success mismatch for " +
               quote(input));
        }
        if (baseline) {
          expect_documents_equal(slot, *baseline,
                                 std::string{what} + " parse_into");
        } else {
          expect_errors_equal(into.error(), baseline.error(),
                              std::string{what} + " parse_into");
          check(slot.empty(), "failed padded parse_into resets document");
        }

        document borrowed_slot;
        auto into_borrowed =
            facade.parse_into_borrowed(borrowed_slot, junk_view, options);
        if (baseline.has_value() != into_borrowed.has_value()) {
          fail(std::string{what} +
               " parse_into_borrowed: success mismatch for " +
               quote(input));
        }
        if (baseline) {
          expect_documents_equal(borrowed_slot, *baseline,
                                 std::string{what} +
                                     " parse_into_borrowed");
        } else {
          expect_errors_equal(into_borrowed.error(), baseline.error(),
                              std::string{what} + " parse_into_borrowed");
          check(borrowed_slot.empty(),
                "failed padded parse_into_borrowed resets document");
        }

        document direct_slot;
        auto direct_into = reflect::json::parser::parse_into_padded(
            direct_slot, junk_view.view(), options);
        if (baseline.has_value() != direct_into.has_value()) {
          fail(std::string{what} +
               " parser::parse_into_padded: success mismatch for " +
               quote(input));
        }
        if (baseline) {
          expect_documents_equal(direct_slot, *baseline,
                                 std::string{what} +
                                     " parser::parse_into_padded");
        } else {
          expect_errors_equal(direct_into.error(), baseline.error(),
                              std::string{what} +
                                  " parser::parse_into_padded");
        }

        document direct_borrowed_slot;
        auto direct_into_borrowed =
            reflect::json::parser::parse_into_borrowed_padded(
                direct_borrowed_slot, junk_view.view(), options);
        if (baseline.has_value() != direct_into_borrowed.has_value()) {
          fail(std::string{what} +
               " parser::parse_into_borrowed_padded: success mismatch for " +
               quote(input));
        }
        if (baseline) {
          expect_documents_equal(direct_borrowed_slot, *baseline,
                                 std::string{what} +
                                     " parser::parse_into_borrowed_padded");
        } else {
          expect_errors_equal(direct_into_borrowed.error(),
                              baseline.error(),
                              std::string{what} +
                                  " parser::parse_into_borrowed_padded");
        }
      };

      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = reflect::engine::format::duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 3;
      parse_options deep;
      deep.max_depth = 4096;
      const parse_options variants[] = {parse_options{}, trailing, reject,
                                        first_wins, lenient_utf8, shallow};

      const std::vector<std::string> inputs = {
          "",
          " ",
          " \t\r\n ",
          "null",
          "true",
          "{}",
          "[]",
          "{\"k\":\"v\"}",
          "\"\\u0041\\n\\t\\\"\"",
          "{\"a\":[1,true,null],\"b\":{\"c\":\"x\\ny\"}}",
          "{\"a\":1,\"a\":2}",
          "{\"\\u0061\":1,\"a\":2}",
          "{} trailing",
          "{} x",
          "[1,]",
          "{\"a\":1,}",
          "{\"a\":}",
          "{\"a\" 1}",
          "01",
          "1.",
          "1e",
          "1e999",
          "-",
          "\"unterminated",
          "\"abc\\",
          "\"bad escape \\q\"",
          "\"\\uD800\"",
          std::string("\"a\0b\"", 5),
          std::string("null\0", 5),
          std::string("{\"a\":1}\0", 8),
      };
      std::string invalid_utf8{"\""};
      invalid_utf8.append(70, 'a');
      invalid_utf8.push_back(static_cast<char>(0xC3));
      invalid_utf8.push_back('"');
      // Include boundary-length variants as separate inputs.
      std::vector<std::string> all_inputs = inputs;
      all_inputs.push_back(invalid_utf8);
      all_inputs.push_back(build_nested_arrays(200));
      all_inputs.push_back(build_large_records(64));
      for (const std::size_t length : {31U, 32U, 33U, 63U, 64U, 65U}) {
        all_inputs.push_back("\"" + std::string(length, 'e') + "\"");
        all_inputs.push_back("[\"" + std::string(length, 'e') + "\"\x01]");
      }

      for (const std::string& input : all_inputs) {
        for (const parse_options& options : variants) {
          check_paths(input, options, "edge");
        }
      }

      // Deep nesting under the raised depth cap and just over it.
      check_paths(build_nested_arrays(1024), deep, "deep 1024");
      check_paths(build_nested_arrays(1025), deep, "deep 1025");
      check_paths(build_nested_arrays(513), parse_options{}, "deep 513");
    }};

// @test dom.parser.parse_into_overload_matrix
[[maybe_unused]] static const registrar
    test_dom_parser_parse_into_overload_matrix{
        "dom.parser.parse_into_overload_matrix", [] {
      parser facade;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options reject_duplicates;
      reject_duplicates.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      parse_options allow_trailing;
      allow_trailing.allow_trailing = true;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 1;
      const parse_options option_variants[] = {
          parse_options{}, first_wins, reject_duplicates, allow_trailing,
          lenient_utf8, shallow};

      std::string bad_utf8 = "\"";
      bad_utf8.push_back(static_cast<char>(0xC3));
      bad_utf8.push_back('"');
      const std::vector<std::string> inputs = {
          "null",
          "{\"k\":1,\"k\":2}",
          "{\"a\":[1,true,null],\"b\":\"x\\ny\"}",
          "{\"a\":1} trailing",
          "{} trailing",
          "{\"a\":}",
          "{\"a\":1,}",
          "[]",
          bad_utf8,
          build_large_records(32),
      };

      const auto check_matrix = [&](const std::string& input,
                                    const parse_options& stored,
                                    const parse_options& effective,
                                    bool explicit_options,
                                    std::string_view what) {
        auto baseline = reflect::json::parse(input, effective);
        const padded_string padded{std::string_view{input}};
        const padded_string_view view{padded};
        facade.set_options(stored);

        auto check_doc = [&](const auto& actual, std::string_view path) {
          if (actual.has_value() != baseline.has_value()) {
            fail(std::string{what} + " " + std::string{path} +
                 ": success mismatch for " + quote(input));
          }
          if (baseline) {
            expect_documents_equal(*actual, *baseline,
                                   std::string{what} + " " +
                                       std::string{path});
          } else {
            expect_errors_equal(actual.error(), baseline.error(),
                                std::string{what} + " " +
                                    std::string{path});
          }
        };
        auto check_slot = [&](const auto& result, const document& slot,
                              std::string_view path) {
          if (result.has_value() != baseline.has_value()) {
            fail(std::string{what} + " " + std::string{path} +
                 ": success mismatch for " + quote(input));
          }
          if (baseline) {
            expect_documents_equal(slot, *baseline,
                                   std::string{what} + " " +
                                       std::string{path});
          } else {
            expect_errors_equal(result.error(), baseline.error(),
                                std::string{what} + " " +
                                    std::string{path});
            check(slot.empty(),
                  std::string{what} + " " + std::string{path} +
                      ": failed parse_into must reset slot");
          }
        };
        auto run_into = [&](auto&& call, std::string_view path) {
          document slot;
          auto result = call(slot);
          check_slot(result, slot, path);
        };

        if (explicit_options) {
          check_doc(facade.parse(input, effective), "parse(string_view)");
          check_doc(facade.parse(padded, effective), "parse(padded_string)");
          check_doc(facade.parse(view, effective), "parse(padded_string_view)");
          run_into(
              [&](document& slot) {
                return facade.parse_into(slot, input, effective);
              },
              "parse_into(string_view)");
          run_into(
              [&](document& slot) {
                return facade.parse_into(slot, padded, effective);
              },
              "parse_into(padded_string)");
          run_into(
              [&](document& slot) {
                return facade.parse_into(slot, view, effective);
              },
              "parse_into(padded_string_view)");
        } else {
          check_doc(facade.parse(input), "parse(string_view)");
          check_doc(facade.parse(padded), "parse(padded_string)");
          check_doc(facade.parse(view), "parse(padded_string_view)");
          run_into(
              [&](document& slot) { return facade.parse_into(slot, input); },
              "parse_into(string_view)");
          run_into(
              [&](document& slot) { return facade.parse_into(slot, padded); },
              "parse_into(padded_string)");
          run_into(
              [&](document& slot) { return facade.parse_into(slot, view); },
              "parse_into(padded_string_view)");
        }
        check(same_parse_options(facade.options(), stored),
              std::string{what} + ": overloads must not mutate stored options");
      };

      const parse_options defaults{};
      for (const std::string& input : inputs) {
        for (const parse_options& options : option_variants) {
          check_matrix(input, defaults, options, true, "explicit");
          check_matrix(input, options, options, false, "stored");
          check_matrix(input, options, defaults, true,
                       "explicit override");
        }
      }

      // Padded string overload reuses the output slot capacity like the
      // string_view and padded view forms.
      facade.set_options(parse_options{});
      const std::string large = build_large_records(64);
      const padded_string padded_large{std::string_view{large}};
      document out;
      auto first = facade.parse_into(out, padded_large);
      if (!first) {
        fail("padded_string parse_into failed");
      }
      const std::size_t capacity = out.capacity();
      auto repeat = facade.parse_into(out, padded_large);
      if (!repeat) {
        fail("repeated padded_string parse_into failed");
      }
      check_eq(out.capacity(), capacity);
      check_eq(out.root().size(), std::size_t{64});
    }};

// @test dom.parser.validate_overload_matrix
[[maybe_unused]] static const registrar
    test_dom_parser_validate_overload_matrix{
        "dom.parser.validate_overload_matrix", [] {
      parser facade;
      parse_options reject_duplicates;
      reject_duplicates.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options allow_trailing;
      allow_trailing.allow_trailing = true;
      parse_options lenient_utf8;
      lenient_utf8.validate_utf8 = false;
      parse_options shallow;
      shallow.max_depth = 1;
      parse_options deep;
      deep.max_depth = 4096;
      const parse_options option_variants[] = {
          parse_options{}, reject_duplicates, first_wins, allow_trailing,
          lenient_utf8, shallow, deep};

      std::string bad_utf8 = "\"";
      bad_utf8.push_back(static_cast<char>(0xC3));
      bad_utf8.push_back('"');
      const std::vector<std::string> inputs = {
          "null",
          "{\"a\":[1,2,3]}",
          "{\"k\":1,\"k\":2}",
          "{\"a\":1} trailing",
          "{} trailing",
          "{\"a\":}",
          "{\"a\":1,}",
          "1e999",
          "1e-999",
          "[]",
          bad_utf8,
          build_nested_arrays(513),
          build_nested_arrays(1025),
      };

      const auto check_matrix = [&](const std::string& input,
                                    const parse_options& stored,
                                    const parse_options& effective,
                                    bool explicit_options,
                                    std::string_view what) {
        auto baseline = reflect::json::validate(input, effective);
        auto dom_baseline = reflect::json::parse(input, effective);
        const padded_string padded{std::string_view{input}};
        const padded_string_view view{padded};
        facade.set_options(stored);

        auto check_void = [&](const auto& actual, std::string_view path) {
          const std::string label =
              std::string{what} + " " + std::string{path};
          if (actual.has_value() != baseline.has_value()) {
            fail(label + ": validate success mismatch for " + quote(input));
          }
          if (!actual) {
            expect_errors_equal(actual.error(), baseline.error(), label);
          }
        };
        auto check_bool = [&](bool actual, std::string_view path) {
          if (actual != baseline.has_value()) {
            fail(std::string{what} + " " + std::string{path} +
                 ": is_valid mismatch for " + quote(input));
          }
        };
        auto check_dom = [&](const auto& actual, std::string_view path) {
          const std::string label =
              std::string{what} + " " + std::string{path};
          if (actual.has_value() != dom_baseline.has_value()) {
            fail(label + ": validate_dom success mismatch for " +
                 quote(input));
          }
          if (!actual) {
            expect_errors_equal(actual.error(), dom_baseline.error(), label);
          }
        };

        if (explicit_options) {
          check_void(facade.validate(input, effective),
                     "validate(string_view)");
          check_void(facade.validate(padded, effective),
                     "validate(padded_string)");
          check_void(facade.validate(view, effective),
                     "validate(padded_string_view)");
          check_bool(facade.is_valid(input, effective),
                     "is_valid(string_view)");
          check_bool(facade.is_valid(padded, effective),
                     "is_valid(padded_string)");
          check_bool(facade.is_valid(view, effective),
                     "is_valid(padded_string_view)");
          check_dom(facade.validate_dom(input, effective),
                    "validate_dom(string_view)");
          check_dom(facade.validate_dom(padded, effective),
                    "validate_dom(padded_string)");
          check_dom(facade.validate_dom(view, effective),
                    "validate_dom(padded_string_view)");
        } else {
          check_void(facade.validate(input), "validate(string_view)");
          check_void(facade.validate(padded), "validate(padded_string)");
          check_void(facade.validate(view), "validate(padded_string_view)");
          check_bool(facade.is_valid(input), "is_valid(string_view)");
          check_bool(facade.is_valid(padded), "is_valid(padded_string)");
          check_bool(facade.is_valid(view), "is_valid(padded_string_view)");
          check_dom(facade.validate_dom(input), "validate_dom(string_view)");
          check_dom(facade.validate_dom(padded),
                    "validate_dom(padded_string)");
          check_dom(facade.validate_dom(view),
                    "validate_dom(padded_string_view)");
        }
        check(same_parse_options(facade.options(), stored),
              std::string{what} + ": overloads must not mutate stored options");
      };

      const parse_options defaults{};
      for (const std::string& input : inputs) {
        for (const parse_options& options : option_variants) {
          check_matrix(input, defaults, options, true, "explicit");
          check_matrix(input, options, options, false, "stored");
          check_matrix(input, options, defaults, true,
                       "explicit override");
        }
      }

      // Garbage padding is masked or ignored by validation overloads.
      const std::string input = "{\"padded\":true}";
      std::string storage(input.size() + padded_string::padding_bytes, '\0');
      std::memcpy(storage.data(), input.data(), input.size());
      for (std::size_t i = input.size(); i < storage.size(); ++i) {
        storage[i] = static_cast<char>((i % 2 == 0) ? 0xFF : '"');
      }
      const padded_string_view junk =
          padded_string_view::borrow(storage.data(), input.size());
      auto baseline = reflect::json::validate(input);
      auto via_junk = facade.validate(junk);
      if (baseline.has_value() != via_junk.has_value()) {
        fail("garbage-padded validate success mismatch");
      }
      if (!baseline) {
        expect_errors_equal(via_junk.error(), baseline.error(),
                            "garbage-padded validate error");
      }
      check(facade.is_valid(junk), "garbage-padded is_valid failed");
      if (!facade.validate_dom(junk)) {
        fail("garbage-padded validate_dom failed");
      }
    }};

// @test dom.parser.many_overload_matrix
[[maybe_unused]] static const registrar test_dom_parser_many_overload_matrix{
    "dom.parser.many_overload_matrix", [] {
      parser facade;
      parse_options first_wins;
      first_wins.duplicates =
          reflect::engine::format::duplicate_keys::first_wins;
      parse_options reject_duplicates;
      reject_duplicates.duplicates =
          reflect::engine::format::duplicate_keys::reject;
      const parse_options option_variants[] = {
          parse_options{}, first_wins, reject_duplicates};

      struct stream_case {
        std::string input;
        stream_format format;
      };
      const std::vector<stream_case> cases = {
          {"{\"a\":1} [2,3] \"x\" true null -4.5e1",
           stream_format::whitespace_delimited},
          {"{\"id\":1,\"name\":\"a\"}\n{\"id\":2,\"name\":\"b\"}\n\n",
           stream_format::newline_delimited},
          {" [1, 2, {\"x\":3}] ", stream_format::comma_delimited_array},
          {"{\"a\":1}\n{\"b\":}\n", stream_format::newline_delimited},
          {"{\"a\":1}\n{\"a\":1,\"a\":2}\n",
           stream_format::newline_delimited},
          {"", stream_format::whitespace_delimited},
          {"  \n\t ", stream_format::whitespace_delimited},
      };

      const auto check_matrix = [&](const std::string& input,
                                    const stream_options& effective,
                                    const parse_options& stored,
                                    int mode,
                                    std::string_view what) {
        const padded_string padded{std::string_view{input}};
        const padded_string_view view{padded};
        facade.set_options(stored);

        auto check_stream = [&](document_stream actual,
                                std::string_view path) {
          document_stream baseline =
              reflect::json::stream::parse_many(input, effective);
          expect_streams_equal(std::move(actual), std::move(baseline),
                               std::string{what} + " " +
                                   std::string{path});
        };
        auto check_count = [&](const auto& actual, std::string_view path) {
          const std::string label =
              std::string{what} + " " + std::string{path};
          auto expected = reflect::json::validate_many(input, effective);
          if (actual.has_value() != expected.has_value()) {
            fail(label + ": validate_many success mismatch for " +
                 quote(input));
          }
          if (actual) {
            if (*actual != *expected) {
              fail(label + ": validate_many count mismatch");
            }
          } else {
            expect_errors_equal(actual.error(), expected.error(), label);
          }
        };

        if (mode == 0) {
          check_stream(facade.parse_many(input), "parse_many(string_view)");
          check_stream(facade.parse_many(padded),
                       "parse_many(padded_string)");
          check_stream(facade.parse_many(view),
                       "parse_many(padded_string_view)");
          check_count(facade.validate_many(input),
                      "validate_many(string_view)");
          check_count(facade.validate_many(padded),
                      "validate_many(padded_string)");
          check_count(facade.validate_many(view),
                      "validate_many(padded_string_view)");
        } else if (mode == 1) {
          check_stream(facade.parse_many(input, effective.format),
                       "parse_many(string_view, format)");
          check_stream(facade.parse_many(padded, effective.format),
                       "parse_many(padded_string, format)");
          check_stream(facade.parse_many(view, effective.format),
                       "parse_many(padded_string_view, format)");
          check_count(facade.validate_many(input, effective.format),
                      "validate_many(string_view, format)");
          check_count(facade.validate_many(padded, effective.format),
                      "validate_many(padded_string, format)");
          check_count(facade.validate_many(view, effective.format),
                      "validate_many(padded_string_view, format)");
        } else {
          check_stream(facade.parse_many(input, effective),
                       "parse_many(string_view, options)");
          check_stream(facade.parse_many(padded, effective),
                       "parse_many(padded_string, options)");
          check_stream(facade.parse_many(view, effective),
                       "parse_many(padded_string_view, options)");
          check_count(facade.validate_many(input, effective),
                      "validate_many(string_view, options)");
          check_count(facade.validate_many(padded, effective),
                      "validate_many(padded_string, options)");
          check_count(facade.validate_many(view, effective),
                      "validate_many(padded_string_view, options)");
        }
        check(same_parse_options(facade.options(), stored),
              std::string{what} + ": overloads must not mutate stored options");
      };

      for (const stream_case& item : cases) {
        for (const parse_options& options : option_variants) {
          stream_options stored_default;
          stored_default.format = stream_format::whitespace_delimited;
          stored_default.value_options = options;
          check_matrix(item.input, stored_default, options, 0,
                       "stored default format");

          stream_options stored_format;
          stored_format.format = item.format;
          stored_format.value_options = options;
          check_matrix(item.input, stored_format, options, 1,
                       "stored format");
        }

        // Explicit stream_options must take precedence over stored parser
        // options without mutating them.
        stream_options explicit_permissive;
        explicit_permissive.format = item.format;
        explicit_permissive.value_options = parse_options{};
        check_matrix(item.input, explicit_permissive, reject_duplicates, 2,
                     "explicit permissive override");

        stream_options explicit_reject;
        explicit_reject.format = item.format;
        explicit_reject.value_options = reject_duplicates;
        check_matrix(item.input, explicit_reject, parse_options{}, 2,
                     "explicit reject override");
      }

      // Garbage padding is ignored by stream framing and validation.
      const std::string input = "{\"padded\":1}\n{\"padded\":2}\n";
      std::string storage(input.size() + padded_string::padding_bytes, '\0');
      std::memcpy(storage.data(), input.data(), input.size());
      for (std::size_t i = input.size(); i < storage.size(); ++i) {
        storage[i] = static_cast<char>((i % 2 == 0) ? 0xFF : '}');
      }
      const padded_string_view junk =
          padded_string_view::borrow(storage.data(), input.size());
      stream_options line_options;
      line_options.format = stream_format::newline_delimited;
      expect_streams_equal(
          facade.parse_many(junk, line_options),
          reflect::json::stream::parse_many(input, line_options),
          "garbage-padded parse_many");
      auto junk_count = facade.validate_many(junk, line_options);
      auto expected_count =
          reflect::json::validate_many(input, line_options);
      if (!junk_count || !expected_count) {
        fail("garbage-padded validate_many failed");
      }
      check_eq(*junk_count, *expected_count);
      check_eq(*junk_count, std::size_t{2});
    }};

}  // namespace
