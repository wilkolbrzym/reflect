#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.json.lazy_scan;
import reflect.json.scanner;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::lazy::cursor_status;
using reflect::json::lazy::event;
using reflect::json::lazy::lazy_document;
using reflect::json::scanner::structural_index;
using reflect::json::scanner::token;
using reflect::json::scanner::token_kind;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string out;
  out.reserve(values.size());
  for (const unsigned char value : values) {
    out.push_back(static_cast<char>(value));
  }
  return out;
}

void expect_same_error(const error& actual, const error& expected,
                       std::string_view input,
                       std::source_location location =
                           std::source_location::current()) {
  if (actual.offset != expected.offset || actual.message != expected.message ||
      actual.code != expected.code || actual.line != expected.line ||
      actual.column != expected.column || actual.path != expected.path) {
    fail("for " + quote(input) + " expected error " +
             reflect::test::describe(expected) + " (code " +
             std::to_string(static_cast<int>(expected.code)) + ", line " +
             std::to_string(expected.line) + ", column " +
             std::to_string(expected.column) + ") but got " +
             reflect::test::describe(actual),
         location);
  }
}

void expand_token(const std::vector<token>& tokens, std::uint32_t index,
                  std::uint32_t depth, bool is_key, std::vector<event>& out) {
  const token& item = tokens[index];
  if (item.is_container()) {
    out.push_back(event{item.begin, 0, depth, 0, item.kind, false, false});
    std::uint32_t child = index + 1;
    while (child < item.subtree_end) {
      if (item.kind == token_kind::object) {
        const token& key = tokens[child];
        out.push_back(event{key.begin, key.end, depth + 1, 0, key.kind, false,
                            true});
        ++child;
      }
      const token& value = tokens[child];
      if (value.is_container()) {
        const std::uint32_t next = value.subtree_end;
        expand_token(tokens, child, depth + 1, false, out);
        child = next;
      } else {
        out.push_back(event{value.begin, value.end, depth + 1, 0, value.kind,
                            false, false});
        ++child;
      }
    }
    out.push_back(
        event{item.begin, item.end, depth, item.count, item.kind, true, false});
    return;
  }
  out.push_back(event{item.begin, item.end, depth, 0, item.kind, false,
                      is_key});
}

std::vector<event> reference_events(const structural_index& index) {
  std::vector<event> out;
  if (index.empty()) {
    return out;
  }
  expand_token(index.tokens(), 0, 0, false, out);
  return out;
}

void expect_events_equal(const std::vector<event>& actual,
                         const std::vector<event>& expected,
                         std::string_view input,
                         std::source_location location =
                             std::source_location::current()) {
  if (actual.size() != expected.size()) {
    fail("for " + quote(input) + " expected " +
             std::to_string(expected.size()) + " events but got " +
             std::to_string(actual.size()),
         location);
  }
  for (std::size_t i = 0; i < actual.size(); ++i) {
    const event& a = actual[i];
    const event& e = expected[i];
    if (a.begin != e.begin || a.end != e.end || a.depth != e.depth ||
        a.count != e.count || a.kind != e.kind ||
        a.container_end != e.container_end || a.is_key != e.is_key) {
      fail("for " + quote(input) + " event " + std::to_string(i) +
               " mismatch: actual{begin=" + std::to_string(a.begin) +
               ",end=" + std::to_string(a.end) +
               ",depth=" + std::to_string(a.depth) +
               ",count=" + std::to_string(a.count) +
               ",kind=" + std::to_string(static_cast<int>(a.kind)) +
               ",container_end=" + (a.container_end ? "true" : "false") +
               ",is_key=" + (a.is_key ? "true" : "false") + "} expected{begin=" +
               std::to_string(e.begin) + ",end=" + std::to_string(e.end) +
               ",depth=" + std::to_string(e.depth) +
               ",count=" + std::to_string(e.count) +
               ",kind=" + std::to_string(static_cast<int>(e.kind)) +
               ",container_end=" + (e.container_end ? "true" : "false") +
               ",is_key=" + (e.is_key ? "true" : "false") + "}",
           location);
    }
  }
}

std::vector<event> drain(const lazy_document& doc,
                         bool expect_success = true,
                         std::source_location location =
                             std::source_location::current()) {
  std::vector<event> out;
  auto walker = doc.walk();
  for (;;) {
    event item;
    const cursor_status status = walker.next(item);
    if (status == cursor_status::end) {
      break;
    }
    if (status == cursor_status::error) {
      if (expect_success) {
        fail("unexpected cursor error " +
                 reflect::test::describe(walker.error()),
             location);
      }
      break;
    }
    out.push_back(item);
  }
  return out;
}

std::vector<std::string> valid_inputs() {
  return {
      "null",
      "true",
      "false",
      "0",
      "-0",
      "123",
      "-12.5e+3",
      "1e10",
      "\"\"",
      "\"hello\"",
      "\"a\\nb\\\\c\\\"d\\u20ac\"",
      "\"\\uD83D\\uDE00\"",
      bytes({'"', 0xC3, 0xA9, 0xE2, 0x82, 0xAC, '"'}),
      "[]",
      "{}",
      "[1,2,3]",
      "[ ]",
      "{ }",
      "{\"a\":1,\"b\":[true,false,null],\"c\":{\"d\":\"e\"}}",
      " \t\r\n [ 1 , 2 , { \"k\" : \"v\" } ] \n",
      "{\"\":0}",
      "{\"a\\tb\":\"c\\nd\"}",
      "[[[[[[[[[[1]]]]]]]]]]",
      "[true,false,null,0,-1,1.5,1e-3]",
      std::string(63, ' ') + "true",
      std::string(128, ' ') + "{\"x\":[1,2,3]}",
      "\"plain-0123456789-abcdefghij-abcdefghij-abcdefghij-abcdefghij-"
      "abcdefghij-abcdefghij\"",
      "\"line\\nquote\\\"slash\\\\tail-0123456789-0123456789-0123456789\"",
  };
}

std::vector<std::string> invalid_inputs() {
  return {
      "",
      " ",
      "[",
      "]",
      "{",
      "}",
      "{\"a\":}",
      "{\"a\":1,}",
      "[1,]",
      "[1 2]",
      "{\"a\" 1}",
      "{\"a\":1 \"b\":2}",
      "tru",
      "falsee",
      "nul",
      "01",
      "-",
      "1.",
      "1e",
      "\"abc",
      "\"a\\q\"",
      "\"\\uD800\"",
      "\"\\uDC00\"",
      "\"\\uD800\\uD800\"",
      bytes({'"', 0xFF, '"'}),
      bytes({'"', 'a', '\n', 'b', '"'}),
      bytes({'"', 0xC3, '"'}),
      "\x01",
      bytes({0xC3, 0xA9}),
      "1 2",
      "null x",
      "[1] extra",
      "[[[[[[[[[[1]]]]]]]]]]]",
      "{\"outer\":{\"inner\":[1,2,{\"x\":}]}}",
  };
}

}  // namespace

// @test lazy_scan.valid_parity
[[maybe_unused]] static const registrar test_lazy_scan_valid_parity{
    "lazy_scan.valid_parity", [] {
      for (const std::string& input : valid_inputs()) {
        auto eager = reflect::json::scanner::build(input);
        if (!eager) {
          fail("expected eager scanner success for " + quote(input) + " but got " +
                   reflect::test::describe(eager.error()));
        }
        auto scanned = lazy_document::scan(input);
        if (!scanned) {
          fail("expected lazy scan success for " + quote(input) + " but got " +
               reflect::test::describe(scanned.error()));
        }
        check(scanned->stage1_only(), "expected stage1-only path");
        check(scanned->size() == input.size(), "size mismatch");
        if (!input.empty() && scanned->stage1_event_count() == 0) {
          fail("expected stage1 events for " + quote(input));
        }
        const std::vector<event> actual = drain(*scanned);
        const std::vector<event> expected = reference_events(*eager);
        expect_events_equal(actual, expected, input);
        auto validated = scanned->validate();
        if (!validated) {
          fail("expected lazy validate success for " + quote(input) + " but got " +
               reflect::test::describe(validated.error()));
        }
      }
    }};

// @test lazy_scan.escaped_and_utf8_parity
[[maybe_unused]] static const registrar test_lazy_scan_escaped_and_utf8_parity{
    "lazy_scan.escaped_and_utf8_parity", [] {
      parse_options no_utf8;
      no_utf8.validate_utf8 = false;
      const std::vector<std::string> inputs{
          bytes({'"', 0xFF, '"'}),
          bytes({'"', 0xC3, '"'}),
          "{\"k\":\"\\uD83D\\uDE00\\n\\t\\/\"}",
          bytes({'{', '"', 'k', '"', ':', '"', 0xE4, 0xB8, 0xAD, '"', '}'}),
      };
      for (const std::string& input : inputs) {
        auto eager = reflect::json::scanner::build(input, no_utf8);
        if (!eager) {
          fail("expected eager no-utf8 success for " + quote(input) + " but got " +
               reflect::test::describe(eager.error()));
        }
        auto scanned = lazy_document::scan(input, no_utf8);
        if (!scanned) {
          fail("expected lazy no-utf8 success for " + quote(input) + " but got " +
               reflect::test::describe(scanned.error()));
        }
        check(scanned->stage1_only(), "expected stage1-only path");
        expect_events_equal(drain(*scanned), reference_events(*eager), input);
      }
      auto strict = lazy_document::scan(bytes({'"', 0xFF, '"'}));
      if (!strict) {
        fail("lazy scan should accept stage1-valid input until traversal");
      }
      auto strict_error = strict->validate();
      auto canonical = reflect::json::scanner::build(bytes({'"', 0xFF, '"'}));
      check(!canonical.has_value(), "canonical strict build must fail");
      check(!strict_error.has_value(), "strict lazy validate must fail");
      expect_same_error(strict_error.error(), canonical.error(),
                        bytes({'"', 0xFF, '"'}));
    }};

// @test lazy_scan.invalid_errors_match_scanner
[[maybe_unused]] static const registrar test_lazy_scan_invalid_errors_match_scanner{
    "lazy_scan.invalid_errors_match_scanner", [] {
      for (const std::string& input : invalid_inputs()) {
        auto canonical = reflect::json::scanner::build(input);
        if (canonical) {
          fail("expected canonical scanner failure for " + quote(input));
        }
        auto scanned = lazy_document::scan(input);
        error lazy_error{};
        bool have_lazy_error = false;
        if (!scanned) {
          lazy_error = scanned.error();
          have_lazy_error = true;
        } else {
          auto walker = scanned->walk();
          event item;
          for (;;) {
            const cursor_status status = walker.next(item);
            if (status == cursor_status::error) {
              lazy_error = walker.error();
              have_lazy_error = true;
              // Error state is sticky.
              event ignored;
              check(walker.next(ignored) == cursor_status::error,
                    "cursor error must be sticky");
              expect_same_error(walker.error(), lazy_error, input);
              break;
            }
            if (status == cursor_status::end) {
              break;
            }
          }
          auto validated = scanned->validate();
          if (validated) {
            fail("expected lazy validate failure for " + quote(input));
          }
          expect_same_error(validated.error(), canonical.error(), input);
        }
        if (!have_lazy_error) {
          fail("expected lazy error for " + quote(input));
        }
        expect_same_error(lazy_error, canonical.error(), input);
      }
    }};

// @test lazy_scan.prefix_stops_before_error
[[maybe_unused]] static const registrar test_lazy_scan_prefix_stops_before_error{
    "lazy_scan.prefix_stops_before_error", [] {
      const std::string input = "[1,2,oops]";
      auto canonical = reflect::json::scanner::build(input);
      check(!canonical.has_value(), "canonical build must fail");
      auto scanned = lazy_document::scan(input);
      if (!scanned) {
        fail("stage1 must accept this input; got " +
             reflect::test::describe(scanned.error()));
      }
      check(scanned->stage1_only(), "expected stage1-only path");
      auto walker = scanned->walk();
      event item;
      check(walker.next(item) == cursor_status::event,
            "first event must be container_begin");
      check(item.kind == token_kind::array && !item.container_end &&
                item.begin == 0 && item.depth == 0,
            "unexpected first event");
      check(walker.next(item) == cursor_status::event,
            "second event must be number 1");
      check(item.kind == token_kind::number && item.begin == 1 && item.end == 2 &&
                item.depth == 1,
            "unexpected second event");
      check(walker.next(item) == cursor_status::event,
            "third event must be number 2");
      check(item.kind == token_kind::number && item.begin == 3 && item.end == 4,
            "unexpected third event");
      check(!walker.has_error(), "prefix must not report an error");
      check(walker.emitted() == 3, "emitted count mismatch");
      check(walker.next(item) == cursor_status::error,
            "error must be reported only when reached");
      expect_same_error(walker.error(), canonical.error(), input);
      check(walker.fell_back(), "error path uses canonical fallback");
      check(!walker.canonical_tape(), "failed fallback serves no events");
      auto validate = scanned->validate();
      check(!validate.has_value(), "validate must fail");
      expect_same_error(validate.error(), canonical.error(), input);
    }};

// @test lazy_scan.eager_gates
[[maybe_unused]] static const registrar test_lazy_scan_eager_gates{
    "lazy_scan.eager_gates", [] {
      parse_options trailing;
      trailing.allow_trailing = true;
      const std::string trailing_input = "1 2";
      auto eager_trailing =
          reflect::json::scanner::build(trailing_input, trailing);
      check(eager_trailing.has_value(), "canonical trailing build must pass");
      auto scanned_trailing = lazy_document::scan(trailing_input, trailing);
      if (!scanned_trailing) {
        fail("trailing lazy scan failed: " +
             reflect::test::describe(scanned_trailing.error()));
      }
      check(!scanned_trailing->stage1_only(),
            "allow_trailing must use canonical eager path");
      check(scanned_trailing->stage1_event_count() == 0,
            "canonical path exposes no stage1 events");
      expect_events_equal(drain(*scanned_trailing),
                          reference_events(*eager_trailing), trailing_input);
      check(scanned_trailing->walk().canonical_tape(),
            "cursor must report canonical tape");

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      const std::string duplicate_input = "{\"a\":1,\"a\":2}";
      auto canonical_duplicate =
          reflect::json::scanner::build(duplicate_input, reject);
      check(!canonical_duplicate.has_value(), "duplicate reject must fail");
      auto scanned_duplicate =
          lazy_document::scan(duplicate_input, reject);
      check(!scanned_duplicate.has_value(),
            "duplicate reject must fail eagerly");
      if (!scanned_duplicate) {
        expect_same_error(scanned_duplicate.error(),
                          canonical_duplicate.error(), duplicate_input);
      }
      const std::string unique_input = "{\"a\":1,\"b\":2}";
      auto canonical_unique = reflect::json::scanner::build(unique_input, reject);
      check(canonical_unique.has_value(), "unique reject build must pass");
      auto scanned_unique = lazy_document::scan(unique_input, reject);
      if (!scanned_unique) {
        fail("unique reject lazy scan failed");
      }
      check(!scanned_unique->stage1_only(),
            "duplicates reject must use canonical eager path");
      expect_events_equal(drain(*scanned_unique),
                          reference_events(*canonical_unique), unique_input);
    }};

// @test lazy_scan.depth_limits
[[maybe_unused]] static const registrar test_lazy_scan_depth_limits{
    "lazy_scan.depth_limits", [] {
      std::string nested = "[[[[[1]]]]]";
      parse_options shallow;
      shallow.max_depth = 4;
      auto canonical = reflect::json::scanner::build(nested, shallow);
      check(!canonical.has_value(), "depth exceeded must fail");
      auto scanned = lazy_document::scan(nested, shallow);
      if (!scanned) {
        fail("stage1 must accept depth-exceeded input");
      }
      auto validated = scanned->validate();
      check(!validated.has_value(), "lazy validate must report depth error");
      expect_same_error(validated.error(), canonical.error(), nested);

      shallow.max_depth = 5;
      auto ok_canonical = reflect::json::scanner::build(nested, shallow);
      check(ok_canonical.has_value(), "depth 5 must pass");
      auto ok_scanned = lazy_document::scan(nested, shallow);
      if (!ok_scanned) {
        fail("lazy scan at depth 5 failed");
      }
      check(ok_scanned->stage1_only(), "expected stage1-only path");
      expect_events_equal(drain(*ok_scanned), reference_events(*ok_canonical),
                          nested);

      parse_options zero;
      zero.max_depth = 0;
      auto scalar = lazy_document::scan("1", zero);
      if (!scalar) {
        fail("root scalar must not be depth-limited");
      }
      expect_events_equal(drain(*scalar), reference_events(*reflect::json::scanner::build("1", zero)), "1");
      auto object = lazy_document::scan("{}", zero);
      if (!object) {
        fail("stage1 must accept root object");
      }
      auto object_validate = object->validate();
      auto object_canonical = reflect::json::scanner::build("{}", zero);
      check(!object_validate.has_value(), "root object must fail depth 0");
      expect_same_error(object_validate.error(), object_canonical.error(), "{}");
    }};

// @test lazy_scan.stage1_failures_fall_back
[[maybe_unused]] static const registrar test_lazy_scan_stage1_failures_fall_back{
    "lazy_scan.stage1_failures_fall_back", [] {
      const std::vector<std::string> inputs{
          "\"abc",
          std::string("\x01", 1),
          bytes({0xC3, 0xA9}),
          std::string("\"a\nb\"", 5),
      };
      for (const std::string& input : inputs) {
        auto canonical = reflect::json::scanner::build(input);
        check(!canonical.has_value(), "canonical build must fail");
        auto scanned = lazy_document::scan(input);
        if (scanned) {
          fail("stage-1 rejection must fall back to canonical error for " +
               quote(input));
        }
        expect_same_error(scanned.error(), canonical.error(), input);
      }
    }};

// @test lazy_scan.deep_and_wide
[[maybe_unused]] static const registrar test_lazy_scan_deep_and_wide{
    "lazy_scan.deep_and_wide", [] {
      std::string deep;
      for (int i = 0; i < 48; ++i) {
        deep.push_back('[');
      }
      deep += "1";
      for (int i = 0; i < 48; ++i) {
        deep.push_back(']');
      }
      auto deep_eager = reflect::json::scanner::build(deep);
      check(deep_eager.has_value(), "deep eager build must pass");
      auto deep_lazy = lazy_document::scan(deep);
      if (!deep_lazy) {
        fail("deep lazy scan failed");
      }
      check(deep_lazy->stage1_only(), "deep payload must use stage1 path");
      expect_events_equal(drain(*deep_lazy), reference_events(*deep_eager),
                          "deep");

      std::string wide = "{";
      for (int i = 0; i < 96; ++i) {
        if (i != 0) {
          wide.push_back(',');
        }
        wide += "\"key_" + std::to_string(i) + "\":";
        wide += (i % 3 == 0) ? "\"value\"" : std::to_string(i * 7);
      }
      wide.push_back('}');
      auto wide_eager = reflect::json::scanner::build(wide);
      check(wide_eager.has_value(), "wide eager build must pass");
      auto wide_lazy = lazy_document::scan(wide);
      if (!wide_lazy) {
        fail("wide lazy scan failed");
      }
      expect_events_equal(drain(*wide_lazy), reference_events(*wide_eager),
                          "wide");
    }};

// @test lazy_scan.moves_and_independent_cursors
[[maybe_unused]] static const registrar test_lazy_scan_moves_and_independent_cursors{
    "lazy_scan.moves_and_independent_cursors", [] {
      const std::string input = "{\"a\":[1,2],\"b\":\"x\"}";
      auto eager = reflect::json::scanner::build(input);
      check(eager.has_value(), "eager build must pass");
      auto scanned = lazy_document::scan(input);
      if (!scanned) {
        fail("lazy scan failed");
      }
      auto first = scanned->walk();
      auto second = scanned->walk();
      event a{};
      event b{};
      while (true) {
        const cursor_status sa = first.next(a);
        const cursor_status sb = second.next(b);
        check(sa == sb, "cursors must advance identically");
        if (sa != cursor_status::event) {
          check(sa == cursor_status::end, "expected end");
          break;
        }
        expect_events_equal(std::vector<event>{a}, std::vector<event>{b},
                            input);
      }
      expect_events_equal(drain(*scanned), reference_events(*eager), input);

      lazy_document moved{std::move(*scanned)};
      check(moved.stage1_only(), "moved document keeps mode");
      expect_events_equal(drain(moved), reference_events(*eager), input);

      auto fallback = lazy_document::scan("[1,oops]");
      if (!fallback) {
        fail("stage1 must accept prefix-valid input");
      }
      auto cursor = fallback->walk();
      event item{};
      check(cursor.next(item) == cursor_status::event, "container begin");
      check(cursor.next(item) == cursor_status::event, "number 1");
      check(!cursor.canonical_tape(), "no fallback yet");
      check(cursor.next(item) == cursor_status::error, "error at oops");
      check(cursor.fell_back(), "error used canonical fallback");
    }};
