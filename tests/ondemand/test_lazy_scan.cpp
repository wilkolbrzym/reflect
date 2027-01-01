#include <atomic>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <new>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

import reflect.engine;
import reflect.engine.format;
import reflect.json.lazy_scan;
import reflect.json.ondemand;
import reflect.json.scanner;
import reflect.test.harness;

using reflect::engine::error;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::lazy::cursor;
using reflect::json::lazy::cursor_status;
using reflect::json::lazy::event;
using reflect::json::lazy::lazy_document;
using reflect::json::lazy::view;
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

std::string option_summary(const parse_options& options) {
  return "max_depth=" + std::to_string(options.max_depth) +
         ",allow_trailing=" + (options.allow_trailing ? "true" : "false") +
         ",validate_utf8=" + (options.validate_utf8 ? "true" : "false") +
         ",duplicates=" +
         std::to_string(static_cast<int>(options.duplicates));
}

void expect_lazy_parity(std::string_view input, const parse_options& options,
                        std::source_location location =
                            std::source_location::current()) {
  const std::string label =
      quote(input) + " with options{" + option_summary(options) + "}";
  auto canonical = reflect::json::scanner::build(input, options);
  auto scanned = lazy_document::scan(input, options);
  const bool eager_gate =
      options.allow_trailing ||
      options.duplicates == duplicate_keys::reject;
  if (!canonical) {
    if (!scanned) {
      expect_same_error(scanned.error(), canonical.error(), label, location);
      return;
    }
    auto walker = scanned->walk();
    event item{};
    std::size_t events = 0;
    for (;;) {
      const cursor_status status = walker.next(item);
      if (status == cursor_status::event) {
        ++events;
        continue;
      }
      if (status == cursor_status::error) {
        break;
      }
      fail("expected lazy error for " + label, location);
    }
    if (walker.emitted() != events) {
      fail("emitted mismatch for " + label, location);
    }
    expect_same_error(walker.error(), canonical.error(), label, location);
    event ignored{};
    if (walker.next(ignored) != cursor_status::error) {
      fail("cursor error must be sticky for " + label, location);
    }
    expect_same_error(walker.error(), canonical.error(), label, location);
    auto validated = scanned->validate();
    if (validated) {
      fail("expected lazy validate failure for " + label, location);
    }
    expect_same_error(validated.error(), canonical.error(), label, location);
    return;
  }

  if (!scanned) {
    fail("expected lazy scan success for " + label + " but got " +
             reflect::test::describe(scanned.error()),
         location);
  }
  if (scanned->size() != input.size() ||
      scanned->input().data() != input.data()) {
    fail("lazy document input mismatch for " + label, location);
  }
  if (!scanned->stage1_only() &&
      (scanned->stage1_event_count() != 0 ||
       scanned->stage1_close_count() != 0 ||
       !scanned->stage1_events().empty() ||
       !scanned->stage1_closes().empty())) {
    fail("canonical mode must not expose stage1 storage for " + label,
         location);
  }
  if (eager_gate && scanned->stage1_only()) {
    fail("eager-gated option must use canonical tape for " + label, location);
  }
  if (!eager_gate && !scanned->stage1_only()) {
    fail("valid non-gated input must use stage1 storage for " + label,
         location);
  }
  if (scanned->stage1_only() && scanned->stage1_event_count() == 0) {
    fail("stage1 document must expose events for " + label, location);
  }
  const std::vector<event> expected = reference_events(*canonical);
  auto walker = scanned->walk();
  if (eager_gate && !walker.canonical_tape()) {
    fail("eager-gated cursor must start on canonical tape for " + label,
         location);
  }
  std::vector<event> actual;
  actual.reserve(expected.size());
  event item{};
  for (;;) {
    const cursor_status status = walker.next(item);
    if (status == cursor_status::end) {
      break;
    }
    if (status == cursor_status::error) {
      fail("unexpected lazy error " + reflect::test::describe(walker.error()) +
               " for " + label,
           location);
    }
    actual.push_back(item);
  }
  if (walker.emitted() != actual.size() || walker.has_error()) {
    fail("cursor end state mismatch for " + label, location);
  }
  expect_events_equal(actual, expected, label, location);
  auto validated = scanned->validate();
  if (!validated) {
    fail("expected lazy validate success for " + label + " but got " +
             reflect::test::describe(validated.error()),
         location);
  }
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
      const std::string strict_input = bytes({'"', 0xFF, '"'});
      auto strict = lazy_document::scan(strict_input);
      if (!strict) {
        fail("lazy scan should accept stage1-valid input until traversal");
      }
      auto strict_error = strict->validate();
      auto canonical = reflect::json::scanner::build(strict_input);
      check(!canonical.has_value(), "canonical strict build must fail");
      check(!strict_error.has_value(), "strict lazy validate must fail");
      expect_same_error(strict_error.error(), canonical.error(), strict_input);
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

// @test lazy_scan.move_invalidates_views_and_cursors
[[maybe_unused]] static const registrar
    test_lazy_scan_move_invalidates_views_and_cursors{
        "lazy_scan.move_invalidates_views_and_cursors", [] {
          const std::string first_input =
              "{\"pad\":\"" + std::string(80, 'p') +
              "\",\"target\":\"old\"}";
          auto first = lazy_document::scan(first_input);
          if (!first) {
            fail("first lazy scan failed");
          }
          auto first_root = first->root();
          if (!first_root) {
            fail("first root failed");
          }
          auto target = (*first_root).find_field("target");
          if (!target || !target->has_value()) {
            fail("first target lookup failed");
          }
          view old_root = *first_root;
          view old_target = **target;
          check_eq(old_root.source(), std::string_view{first_input});
          check_eq(old_target.as_string(), std::string_view{"old"});
          event walked{};
          cursor old_walker{*first};
          check(old_walker.next(walked) == cursor_status::event,
                "first walker must emit root event");

          const std::string second_input = "{\"a\":1}";
          auto second = lazy_document::scan(second_input);
          if (!second) {
            fail("second lazy scan failed");
          }
          auto second_root = second->root();
          if (!second_root) {
            fail("second root failed");
          }
          view second_view = *second_root;
          cursor second_walker{*second};
          check(second_walker.next(walked) == cursor_status::event,
                "second walker must emit root event");

          *first = std::move(*second);
          check(!old_root.valid(),
                "move assignment must invalidate overwritten target views");
          check(!old_target.valid(),
                "move assignment must invalidate nested target views");
          check(old_root.source().empty(),
                "invalidated view source must be empty");
          check(old_root.current_location() == nullptr,
                "invalidated view location must be null");
          check(old_root.kind() == token_kind::null_value,
                "invalidated view kind must be null");
          check(old_root.raw().empty() && old_target.raw_string().empty(),
                "invalidated view raw accessors must be empty");
          check(old_target.as_string().empty(),
                "invalidated view string accessor must be empty");
          auto stale_get = old_target.get_string();
          check(!stale_get.has_value(),
                "invalidated view checked getter must fail");
          auto stale_count = old_root.count_elements();
          check(stale_count && *stale_count == 0,
                "invalidated view count must be zero");
          auto stale_field = old_root.find_field("target");
          check(stale_field && !stale_field->has_value(),
                "invalidated view lookup must be empty");
          check(old_walker.next(walked) == cursor_status::end,
                "move assignment must invalidate target cursors");
          check(!second_view.valid(),
                "move assignment must invalidate source views");
          check(second_walker.next(walked) == cursor_status::end,
                "move assignment must invalidate source cursors");

          auto new_root = first->root();
          if (!new_root) {
            fail("destination root after move assignment failed");
          }
          auto a = (*new_root).find_field("a");
          if (!a || !a->has_value() || (*a)->as_int64() != 1) {
            fail("destination content after move assignment is wrong");
          }

          const std::string third_input = "{\"v\":\"third\"}";
          auto third = lazy_document::scan(third_input);
          if (!third) {
            fail("third lazy scan failed");
          }
          auto third_root = third->root();
          if (!third_root) {
            fail("third root failed");
          }
          view third_view = *third_root;
          cursor third_walker{*third};
          check(third_walker.next(walked) == cursor_status::event,
                "third walker must emit root event");
          lazy_document moved{std::move(*third)};
          check(!third_view.valid(),
                "move construction must invalidate source views");
          check(third_walker.next(walked) == cursor_status::end,
                "move construction must invalidate source cursors");
          auto moved_root = moved.root();
          if (!moved_root) {
            fail("moved document root failed");
          }
          auto v = (*moved_root).find_field("v");
          if (!v || !v->has_value() ||
              (*v)->as_string() != std::string_view{"third"}) {
            fail("moved document content is wrong");
          }
        }};

// @test lazy_scan.duplicate_keys_semantics
[[maybe_unused]] static const registrar test_lazy_scan_duplicate_keys_semantics{
    "lazy_scan.duplicate_keys_semantics", [] {
      const std::vector<std::string> inputs{
          "{\"a\":1,\"a\":2}",
          "{\"a\":1,\"\\u0061\":2}",
          "{\"k\":{\"x\":1,\"x\":2},\"k\":[1,2]}",
          "{\"\":0,\"\":1}",
          "{\"\\u20ac\":1,\"\\u20ac\":2,\"\\uD83D\\uDE00\":3}",
          "[{\"a\":1,\"a\":2},{\"a\":3}]",
      };
      const duplicate_keys modes[] = {duplicate_keys::last_wins,
                                      duplicate_keys::first_wins,
                                      duplicate_keys::reject};
      for (const duplicate_keys mode : modes) {
        parse_options options;
        options.duplicates = mode;
        for (const std::string& input : inputs) {
          expect_lazy_parity(input, options);
        }
      }
      for (const std::string& input :
           {std::string("{\"a\":1,\"a\":2}"),
            std::string("{\"\\u20ac\":1,\"\\u20ac\":2}")}) {
        auto scanned = lazy_document::scan(input);
        if (!scanned) {
          fail("default duplicate scan failed for " + quote(input));
        }
        check(scanned->stage1_only(), "default duplicates must use stage1");
        std::size_t keys = 0;
        for (const event& item : drain(*scanned)) {
          if (item.is_key) {
            ++keys;
          }
        }
        check(keys == 2, "duplicate keys must be preserved in event order");
      }
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      for (const std::string& input : inputs) {
        auto canonical = reflect::json::scanner::build(input, reject);
        auto scanned = lazy_document::scan(input, reject);
        check(!canonical.has_value(), "duplicate reject canonical must fail");
        if (scanned) {
          fail("duplicate reject must fail eagerly for " + quote(input));
        }
        expect_same_error(scanned.error(), canonical.error(), input);
        check(scanned.error().code == reflect::engine::error_code::duplicate_key,
              "duplicate reject must report duplicate_key");
      }
    }};

// @test lazy_scan.trailing_content_parity
[[maybe_unused]] static const registrar test_lazy_scan_trailing_content_parity{
    "lazy_scan.trailing_content_parity", [] {
      const std::vector<std::string> inputs{
          "1 2",
          "1   \n\t",
          "true false",
          "123abc",
          "truex",
          "nullnull",
          "\"a\" \"b\"",
          "[1,2] [3]",
          "{\"a\":1} {\"b\":2}",
          "[1,2] x",
          "1 ]",
          "1,",
          "[1]x",
          "[1",
          "tru",
          "01",
          "",
          "   ",
      };
      parse_options trailing;
      trailing.allow_trailing = true;
      for (const std::string& input : inputs) {
        expect_lazy_parity(input, parse_options{});
        expect_lazy_parity(input, trailing);
      }
      auto strict = lazy_document::scan("1 2");
      if (!strict) {
        fail("stage1 must accept trailing input until traversal");
      }
      check(strict->stage1_only(), "trailing strict input uses stage1");
      auto strict_validate = strict->validate();
      auto canonical_strict = reflect::json::scanner::build("1 2");
      check(!canonical_strict.has_value(), "strict trailing must fail");
      check(!strict_validate.has_value(), "strict lazy validate must fail");
      expect_same_error(strict_validate.error(), canonical_strict.error(),
                        "1 2");
      check(strict_validate.error().code ==
                reflect::engine::error_code::trailing_data,
            "strict trailing must report trailing_data");

      auto trailing_doc = lazy_document::scan("[1,2] x y", trailing);
      if (!trailing_doc) {
        fail("allow_trailing eager scan failed");
      }
      check(!trailing_doc->stage1_only(),
            "allow_trailing must use canonical tape");
      const std::vector<event> events = drain(*trailing_doc);
      check(events.size() == 4, "trailing root events mismatch");
      check(events.front().kind == token_kind::array &&
                events.front().container_end == false,
            "unexpected root container event");
      check(events.back().container_end && events.back().count == 2,
            "trailing root count mismatch");
      auto prefix_number = lazy_document::scan("123abc", trailing);
      if (!prefix_number) {
        fail("allow_trailing root number prefix failed");
      }
      const std::vector<event> number_events = drain(*prefix_number);
      if (number_events.size() != 1 || number_events[0].kind != token_kind::number ||
          number_events[0].begin != 0 || number_events[0].end != 3) {
        fail("allow_trailing root number prefix span mismatch");
      }
      auto prefix_literal = lazy_document::scan("truex", trailing);
      if (!prefix_literal) {
        fail("allow_trailing root literal prefix failed");
      }
      const std::vector<event> literal_events = drain(*prefix_literal);
      if (literal_events.size() != 1 ||
          literal_events[0].kind != token_kind::true_value ||
          literal_events[0].begin != 0 || literal_events[0].end != 4) {
        fail("allow_trailing root literal prefix span mismatch");
      }
    }};

// @test lazy_scan.escaped_unicode_parity
[[maybe_unused]] static const registrar test_lazy_scan_escaped_unicode_parity{
    "lazy_scan.escaped_unicode_parity", [] {
      std::vector<std::string> valid;
      for (const std::size_t pad : {std::size_t{0},   std::size_t{1},
                                    std::size_t{7},   std::size_t{15},
                                    std::size_t{31},  std::size_t{62},
                                    std::size_t{63},  std::size_t{64},
                                    std::size_t{65},  std::size_t{126},
                                    std::size_t{127}, std::size_t{128},
                                    std::size_t{129}}) {
        const std::string fill(pad, 'a');
        valid.push_back("{\"k" + fill + "\\n\\u20ac\":\"v" + fill +
                        "\\\\\\\"\\/\\b\\f\\n\\r\\t\"}");
        valid.push_back("\"" + fill + "\\u20ac" + fill + "\"");
        valid.push_back("\"" + fill + "\\uD83D\\uDE00" + fill + "\"");
        std::string utf8 = "\"" + fill;
        utf8.push_back(static_cast<char>(0xC3));
        utf8.push_back(static_cast<char>(0xA9));
        utf8 += fill + "\"";
        valid.push_back(std::move(utf8));
        for (int slashes = 1; slashes <= 5; ++slashes) {
          std::string escaped = "\"x" + fill + std::string(
              static_cast<std::size_t>(slashes), '\\');
          if ((slashes & 1) != 0) {
            escaped.push_back('"');
          } else {
            escaped += "a\"";
          }
          if ((slashes & 1) != 0) {
            escaped += std::string(static_cast<std::size_t>(slashes), '\\') +
                       "\"";
          }
          valid.push_back(std::move(escaped));
        }
      }
      valid.push_back("{\"\\\"\":1,\"\\\\\":2,\"\\u0000\":3}");
      valid.push_back("\"\\uD800\\uDC00\"");
      valid.push_back("\"\\uD7FF\\uE000\"");
      valid.push_back("\"\\u007f\\u0080\\uFFFF\"");
      valid.push_back(
          bytes({'{', '"', 'k', 0xC3, 0xA9, '"', ':', '"', 'v', 0xE2, 0x82,
                 0xAC, '"', '}'}));
      valid.push_back(bytes({'"', 0xC3, 0xA9, 0xE2, 0x82, 0xAC, 0xF0, 0x9F,
                             0x98, 0x80, '"'}));

      std::vector<std::string> invalid{
          "\"\\a\"",
          "\"\\x41\"",
          "\"\\u12\"",
          "\"\\u123\"",
          "\"\\u123g\"",
          "\"\\uD800\"",
          "\"\\uDC00\"",
          "\"\\uD800\\uD800\"",
          "\"\\uD800\\u0041\"",
          "\"\\uD800\\x\"",
          "\"\\uD800\\uDC0\"",
          "{\"\\q\":1}",
          "{\"\\uD800\":1}",
          bytes({'"', 0x80, '"'}),
          bytes({'"', 0xC0, 0xAF, '"'}),
          bytes({'"', 0xE0, 0x80, 0xAF, '"'}),
          bytes({'"', 0xED, 0xA0, 0x80, '"'}),
          bytes({'"', 0xF4, 0x90, 0x80, 0x80, '"'}),
          bytes({'"', 0xE4, 0xB8, '"'}),
          bytes({'"', 0xC3, '"'}),
          bytes({'{', '"', 0xFF, '"', ':', '1', '}'}),
          bytes({0xC3, 0xA9}),
      };

      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const std::string& input : valid) {
        expect_lazy_parity(input, parse_options{});
        expect_lazy_parity(input, lenient);
      }
      for (const std::string& input : invalid) {
        expect_lazy_parity(input, parse_options{});
        expect_lazy_parity(input, lenient);
      }
    }};

// @test lazy_scan.embedded_nul_and_control_bytes
[[maybe_unused]] static const registrar test_lazy_scan_embedded_nul_and_control_bytes{
    "lazy_scan.embedded_nul_and_control_bytes", [] {
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (int control = 0; control < 0x20; ++control) {
        const unsigned char byte = static_cast<unsigned char>(control);
        const std::string inside = bytes({'"', 'a', byte, 'b', '"'});
        const std::string outside = bytes({'[', '1', byte, '2', ']'});
        expect_lazy_parity(inside, parse_options{});
        expect_lazy_parity(inside, lenient);
        expect_lazy_parity(outside, parse_options{});
        expect_lazy_parity(outside, lenient);
      }
      const std::vector<std::string> inputs{
          bytes({'"', 'n', 'u', 'l', 0, 'x', '"'}),
          bytes({'{', '"', 'n', 0, 'u', 'l', '"', ':', '1', '}'}),
          bytes({'1', 0}),
          bytes({0, '1'}),
          bytes({'"', 'a', 0x7F, 'b', '"'}),
          bytes({'"', '\\', 'u', '0', '0', '0', '0', '\\', 'u', '0', '0',
                 '1', 'f', '"'}),
          "{\"\\u0000\":1,\"\\u001f\":2}",
      };
      for (const std::string& input : inputs) {
        expect_lazy_parity(input, parse_options{});
        expect_lazy_parity(input, lenient);
      }
    }};

// @test lazy_scan.truncated_prefixes_parity
[[maybe_unused]] static const registrar test_lazy_scan_truncated_prefixes_parity{
    "lazy_scan.truncated_prefixes_parity", [] {
      std::vector<std::string> bases{
          "{\"alpha\":[1,2,{\"beta\":\"x\\u20ac\"}],\"gamma\":true,"
          "\"delta\":\"a\\nb\"}",
          "[true,false,null,-12.5e+3,{\"k\":\"\\uD83D\\uDE00\"}]",
          bytes({'{', '"', 'c', 'a', 'f', 0xC3, 0xA9, '"', ':', '"', 0xE2,
                 0x82, 0xAC, '"', ',', '"', 'a', 'r', 'r', '"', ':', '[', '1',
                 ',', '2', ']', '}'}),
          "{\"pad\":\"" + std::string(100, 'p') +
              "\",\"nums\":[1,2,3],\"esc\":\"x\\\\y\\\"z\\u20ac\","
              "\"end\":true}",
          "[1,2,\"bad\\q\",3] trailing",
      };
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const std::string& base : bases) {
        for (std::size_t length = 0; length <= base.size(); ++length) {
          const std::string_view prefix(base.data(), length);
          expect_lazy_parity(prefix, parse_options{});
          expect_lazy_parity(prefix, lenient);
        }
      }
    }};

// @test lazy_scan.prefix_error_timing
[[maybe_unused]] static const registrar test_lazy_scan_prefix_error_timing{
    "lazy_scan.prefix_error_timing", [] {
      const std::string input = "[1,2,\"bad\\q\"]";
      auto canonical = reflect::json::scanner::build(input);
      check(!canonical.has_value(), "canonical build must fail");
      auto scanned = lazy_document::scan(input);
      if (!scanned) {
        fail("stage1 must accept prefix-valid input");
      }
      check(scanned->stage1_only(), "expected stage1-only path");
      auto walker = scanned->walk();
      event item{};
      check(walker.next(item) == cursor_status::event,
            "first event must be array begin");
      check(walker.next(item) == cursor_status::event,
            "second event must be number 1");
      check(walker.next(item) == cursor_status::event,
            "third event must be number 2");
      check(!walker.has_error() && !walker.fell_back(),
            "unreached error must not surface early");
      check(walker.emitted() == 3, "emitted count mismatch");
      check(walker.next(item) == cursor_status::error,
            "bad escape must error on traversal");
      check(walker.fell_back(), "bad escape must use canonical fallback");
      check(!walker.canonical_tape(), "failed fallback serves no events");
      expect_same_error(walker.error(), canonical.error(), input);
      auto validated = scanned->validate();
      check(!validated.has_value(), "validate must fail");
      expect_same_error(validated.error(), canonical.error(), input);
    }};

// @test lazy_scan.invalid_scalars_and_grammar_parity
[[maybe_unused]] static const registrar test_lazy_scan_invalid_scalars_and_grammar_parity{
    "lazy_scan.invalid_scalars_and_grammar_parity", [] {
      const std::vector<std::string> inputs{
          "01", "-01", "00", "-00", "1.", "1.e2", "-1.", "1e", "1e+", "1e-",
          "1e++1", "--1", "+-1", "+1", ".1", "-.1", "0x10", "1a", "tru",
          "truee", "fals", "nul", "nullx", "True", "FALSE", "NaN",
          "Infinity", "-Infinity", "1e999999", "-0.0e-0", "1E+2",
          "123456789012345678901234567890.123456789e-123456",
          "[1,]", "{\"a\":1,}", "{\"a\":}", "{:1}", "[,]", "{,}", "[1,,2]",
          "{\"a\"}", "{\"a\":1 \"b\":2}", "{\"a\" 1}", "{\"a\":1:2}",
          "[1]]", "]]", "{{}}", "\"a\"x", "{\"a\":[1,2,]}", "[}",
          "{\"a\":1]", "[1}", "{\"a\":1]}", "[1,2}",
      };
      parse_options lenient;
      lenient.validate_utf8 = false;
      parse_options trailing;
      trailing.allow_trailing = true;
      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      parse_options shallow;
      shallow.max_depth = 1;
      const parse_options variants[] = {parse_options{}, lenient, trailing,
                                        reject, shallow};
      for (const std::string& input : inputs) {
        for (const parse_options& options : variants) {
          expect_lazy_parity(input, options);
        }
      }
    }};

// @test lazy_scan.depth_limit_boundaries
[[maybe_unused]] static const registrar test_lazy_scan_depth_limit_boundaries{
    "lazy_scan.depth_limit_boundaries", [] {
      const std::size_t limits[] = {0,   1,   2,   3,    32,  33,
                                    64,  512, 513, 1024, 4096, 5000};
      for (const int depth : {1, 2, 3, 31, 32, 33, 47, 64, 512}) {
        std::string nested(static_cast<std::size_t>(depth), '[');
        nested += "1";
        nested += std::string(static_cast<std::size_t>(depth), ']');
        for (const std::size_t limit : limits) {
          parse_options options;
          options.max_depth = limit;
          expect_lazy_parity(nested, options);
        }
      }
      for (const int depth : {1, 2, 4, 33}) {
        std::string mixed = "1";
        for (int i = 0; i < depth; ++i) {
          if ((i & 1) == 0) {
            mixed = "[" + mixed + "]";
          } else {
            mixed = "{\"k\":" + mixed + "}";
          }
        }
        for (const std::size_t limit : {std::size_t{0}, std::size_t{1},
                                        std::size_t{2}, std::size_t{3},
                                        std::size_t{4}, std::size_t{32},
                                        std::size_t{33}, std::size_t{34},
                                        std::size_t{512}}) {
          parse_options options;
          options.max_depth = limit;
          expect_lazy_parity(mixed, options);
        }
      }
      std::string max_nested(4096, '[');
      max_nested += "1";
      max_nested += std::string(4096, ']');
      for (const std::size_t limit : {std::size_t{4095}, std::size_t{4096},
                                      std::size_t{5000}}) {
        parse_options options;
        options.max_depth = limit;
        expect_lazy_parity(max_nested, options);
      }
    }};

// @test lazy_scan.option_matrix_differential
[[maybe_unused]] static const registrar test_lazy_scan_option_matrix_differential{
    "lazy_scan.option_matrix_differential", [] {
      const std::vector<std::string> corpus{
          "1",
          "-0.5e+2",
          "\"x\"",
          bytes({'"', 'c', 'a', 'f', 0xC3, 0xA9, '"'}),
          bytes({'"', 0xFF, '"'}),
          "[]",
          "{}",
          "[1,2,3]",
          "{\"a\":1,\"b\":[true,null]}",
          "[[[1]]]",
          "{\"a\":1,\"a\":2}",
          "{\"a\":1,\"\\u0061\":2}",
          "1 2",
          "truex",
          "123abc",
          "[1] x",
          "[1,]",
          "{\"a\":}",
          "01",
          "\"\\q\"",
          "\"abc",
          bytes({'"', 'a', 0, 'b', '"'}),
      };
      for (const std::size_t max_depth : {std::size_t{0}, std::size_t{2},
                                          std::size_t{512},
                                          std::size_t{5000}}) {
        for (const bool allow_trailing : {false, true}) {
          for (const bool validate_utf8 : {true, false}) {
            for (const duplicate_keys duplicates :
                 {duplicate_keys::last_wins, duplicate_keys::first_wins,
                  duplicate_keys::reject}) {
              parse_options options;
              options.max_depth = max_depth;
              options.allow_trailing = allow_trailing;
              options.validate_utf8 = validate_utf8;
              options.duplicates = duplicates;
              for (const std::string& input : corpus) {
                expect_lazy_parity(input, options);
              }
            }
          }
        }
      }
      parse_options zero;
      zero.max_depth = 0;
      auto root_scalar = lazy_document::scan("1", zero);
      if (!root_scalar) {
        fail("root scalar must not be depth-limited");
      }
      check(root_scalar->stage1_only(),
            "root scalar with depth 0 uses stage1 when not gated");
    }};

// @test lazy_scan.cursor_moves_after_fallback_and_tape
[[maybe_unused]] static const registrar test_lazy_scan_cursor_moves_after_fallback_and_tape{
    "lazy_scan.cursor_moves_after_fallback_and_tape", [] {
      const std::string input = "{\"a\":[1,2],\"b\":\"x\"}";
      auto eager = reflect::json::scanner::build(input);
      check(eager.has_value(), "eager build must pass");
      const std::vector<event> expected = reference_events(*eager);
      auto scanned = lazy_document::scan(input);
      if (!scanned) {
        fail("lazy scan failed");
      }
      auto first = scanned->walk();
      event item{};
      check(first.next(item) == cursor_status::event, "move prefix begin");
      check(first.next(item) == cursor_status::event, "move prefix value");
      check(first.next(item) == cursor_status::event, "move prefix nested");
      auto moved = std::move(first);
      check(moved.emitted() == 3, "move must preserve emitted count");
      std::vector<event> tail;
      for (;;) {
        const cursor_status status = moved.next(item);
        if (status == cursor_status::end) {
          break;
        }
        if (status == cursor_status::error) {
          fail("moved cursor error: " +
               reflect::test::describe(moved.error()));
        }
        tail.push_back(item);
      }
      expect_events_equal(tail,
                          std::vector<event>(expected.begin() + 3,
                                             expected.end()),
                          input);

      auto lhs = scanned->walk();
      auto rhs = scanned->walk();
      check(lhs.next(item) == cursor_status::event, "assign prefix 1");
      check(lhs.next(item) == cursor_status::event, "assign prefix 2");
      check(rhs.next(item) == cursor_status::event, "rhs prefix");
      rhs = std::move(lhs);
      check(rhs.emitted() == 2, "move assignment must replace state");
      std::vector<event> assigned;
      for (;;) {
        const cursor_status status = rhs.next(item);
        if (status == cursor_status::end) {
          break;
        }
        if (status == cursor_status::error) {
          fail("move-assigned cursor error: " +
               reflect::test::describe(rhs.error()));
        }
        assigned.push_back(item);
      }
      expect_events_equal(assigned,
                          std::vector<event>(expected.begin() + 2,
                                             expected.end()),
                          input);

      const std::string bad = "[1,oops]";
      auto bad_canonical = reflect::json::scanner::build(bad);
      check(!bad_canonical.has_value(), "bad canonical must fail");
      auto bad_doc = lazy_document::scan(bad);
      if (!bad_doc) {
        fail("stage1 must accept bad prefix");
      }
      auto before_error = bad_doc->walk();
      check(before_error.next(item) == cursor_status::event, "bad begin");
      check(before_error.next(item) == cursor_status::event, "bad number");
      auto tail_after_move = std::move(before_error);
      check(tail_after_move.next(item) == cursor_status::error,
            "moved cursor must reach error");
      check(tail_after_move.fell_back(), "moved cursor must record fallback");
      check(!tail_after_move.canonical_tape(),
            "failed fallback has no canonical events");
      expect_same_error(tail_after_move.error(), bad_canonical.error(), bad);

      auto error_cursor = bad_doc->walk();
      check(error_cursor.next(item) == cursor_status::event, "err begin");
      check(error_cursor.next(item) == cursor_status::event, "err number");
      check(error_cursor.next(item) == cursor_status::error, "err trigger");
      auto moved_error = std::move(error_cursor);
      check(moved_error.has_error() && moved_error.fell_back(),
            "moved error cursor must keep flags");
      check(!moved_error.canonical_tape(),
            "moved error cursor has no canonical tape");
      expect_same_error(moved_error.error(), bad_canonical.error(), bad);
      check(moved_error.next(item) == cursor_status::error,
            "moved error cursor must stay sticky");
      expect_same_error(moved_error.error(), bad_canonical.error(), bad);

      parse_options trailing;
      trailing.allow_trailing = true;
      const std::string trailing_input = "[1,2] extra";
      auto trailing_canonical =
          reflect::json::scanner::build(trailing_input, trailing);
      check(trailing_canonical.has_value(), "trailing canonical must pass");
      const std::vector<event> trailing_expected =
          reference_events(*trailing_canonical);
      auto trailing_doc = lazy_document::scan(trailing_input, trailing);
      if (!trailing_doc) {
        fail("trailing lazy scan failed");
      }
      auto tape_cursor = trailing_doc->walk();
      check(tape_cursor.canonical_tape(), "trailing cursor uses tape");
      check(tape_cursor.next(item) == cursor_status::event, "tape prefix 1");
      check(tape_cursor.next(item) == cursor_status::event, "tape prefix 2");
      auto moved_tape = std::move(tape_cursor);
      check(moved_tape.canonical_tape(), "moved tape cursor keeps source");
      std::vector<event> tape_tail;
      for (;;) {
        const cursor_status status = moved_tape.next(item);
        if (status == cursor_status::end) {
          break;
        }
        if (status == cursor_status::error) {
          fail("moved tape cursor error: " +
               reflect::test::describe(moved_tape.error()));
        }
        tape_tail.push_back(item);
      }
      expect_events_equal(tape_tail,
                          std::vector<event>(trailing_expected.begin() + 2,
                                             trailing_expected.end()),
                          trailing_input);

      const std::size_t bad_stage1_events = bad_doc->stage1_event_count();
      lazy_document moved_doc{std::move(*bad_doc)};
      check(moved_doc.stage1_event_count() == bad_stage1_events,
            "moved document keeps stage1 event count");
      auto moved_doc_walk = moved_doc.walk();
      event skipped{};
      check(moved_doc_walk.next(skipped) == cursor_status::event,
            "moved document cursor begin");
      check(moved_doc_walk.next(skipped) == cursor_status::event,
            "moved document cursor value");
      check(moved_doc_walk.next(skipped) == cursor_status::error,
            "moved document cursor error");
      expect_same_error(moved_doc_walk.error(), bad_canonical.error(), bad);
    }};

// @test lazy_scan.exhaustive_short_differential
[[maybe_unused]] static const registrar test_lazy_scan_exhaustive_short_differential{
    "lazy_scan.exhaustive_short_differential", [] {
      const char alphabet[] = "[]{}\",:0-a\\t ";
      constexpr std::size_t alphabet_size = sizeof(alphabet) - 1;
      for (std::size_t length = 0; length <= 3; ++length) {
        std::size_t total = 1;
        for (std::size_t i = 0; i < length; ++i) {
          total *= alphabet_size;
        }
        for (std::size_t code = 0; code < total; ++code) {
          std::string input(length, '\0');
          std::size_t value = code;
          for (std::size_t i = 0; i < length; ++i) {
            input[i] = alphabet[value % alphabet_size];
            value /= alphabet_size;
          }
          expect_lazy_parity(input, parse_options{});
        }
      }
    }};

// @test lazy_scan.deterministic_random_differential
[[maybe_unused]] static const registrar test_lazy_scan_deterministic_random_differential{
    "lazy_scan.deterministic_random_differential", [] {
      const unsigned char alphabet[] = {
          '"',  '\\', 'a',  'b',  'e',  'l',  'n',  'r',  's',  't',  'u',
          'f',  '0',  '1',  '2',  '9',  '-',  '+',  '.',  ' ',  '\t', '\n',
          '[',  ']',  '{',  '}',  ':',  ',',  0x01, 0x1F, 0x7F, 0x80, 0xC3,
          0xA9, 0xFF,
      };
      constexpr std::size_t alphabet_size = sizeof(alphabet);
      std::uint64_t state = 0x9E3779B97F4A7C15ULL;
      const auto next_random = [&state]() noexcept -> std::uint64_t {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return state;
      };
      for (int iteration = 0; iteration < 12000; ++iteration) {
        const std::size_t length =
            static_cast<std::size_t>(next_random() % 25U);
        std::string input;
        input.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
          input.push_back(static_cast<char>(
              alphabet[next_random() % alphabet_size]));
        }
        expect_lazy_parity(input, parse_options{});
      }
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (int iteration = 0; iteration < 4000; ++iteration) {
        const std::size_t length =
            static_cast<std::size_t>(next_random() % 25U);
        std::string input;
        input.reserve(length);
        for (std::size_t i = 0; i < length; ++i) {
          input.push_back(static_cast<char>(
              alphabet[next_random() % alphabet_size]));
        }
        expect_lazy_parity(input, lenient);
      }
    }};


template <class A, class B>
static void check_equal_msg(const A& actual, const B& expected,
                            std::string_view message) {
  reflect::test::check(actual == expected, message);
}

// @test lazy_scan.view_lookup_parity
[[maybe_unused]] static const registrar test_lazy_scan_view_lookup_parity{
    "lazy_scan.view_lookup_parity", [] {
      using reflect::json::lazy::view;
      const std::vector<std::string> inputs{
          "{\"a\":1,\"b\":-2.5,\"c\":\"plain\",\"d\":true,\"e\":null,"
          "\"f\":[1,2,3],\"g\":{\"h\":\"i\"}}",
          "{}",
          "{\"a\\u0062\":1,\"c\\/d\":2,\"\\u0000\":3,\"\":4}",
          "{\"k\":1,\"k\":2,\"j\":3}",
          bytes({'{', '"', 'k', 0xC3, 0xA9, '"', ':', '"', 0xE4, 0xB8,
                 0xAD, '"', '}'}),
          "{\"outer\":{\"inner\":[10,20,{\"leaf\":\"v\"}]}}",
          "[0,1,2,3]",
          "{\"a\":18446744073709551615,\"b\":-9223372036854775808,"
          "\"c\":1e400,\"d\":-0.0}",
          "null",
          "true",
          "123",
          "\"plain\"",
          "\"a\\nb\"",
      };
      const std::vector<std::string> keys{
          "a", "ab", "c/d", "", "k", "j", "missing", "c",
          bytes({'k', 0xC3, 0xA9})};
      for (const std::string& input : inputs) {
        for (const duplicate_keys policy :
             {duplicate_keys::last_wins, duplicate_keys::first_wins}) {
          parse_options options;
          options.duplicates = policy;
          auto lazy = lazy_document::scan(input, options);
          if (!lazy) {
            fail("lazy scan failed for " + quote(input));
          }
          auto root = lazy->root();
          if (!root) {
            fail("lazy root failed for " + quote(input) + ": " +
                 reflect::test::describe(root.error()));
          }
          auto canonical =
              reflect::json::ondemand::parse(input, options);
          if (!canonical) {
            fail("ondemand parse failed for " + quote(input));
          }
          const auto eager_root = canonical->root();
          check(root->kind() ==
                    (eager_root.is_object()
                         ? token_kind::object
                         : eager_root.is_array()
                               ? token_kind::array
                               : root->kind()),
                "root kind mismatch for " + quote(input));
          const auto lazy_count = root->count_elements();
          if (!lazy_count) {
            fail("lazy count failed for " + quote(input));
          }
          check_equal_msg(*lazy_count, eager_root.size(),
                   "root count mismatch for " + quote(input));

          if (root->is_object()) {
            for (const std::string& key : keys) {
              auto found = root->find_field(key);
              if (!found) {
                fail("lazy find_field error for " + quote(input) + " key " +
                     quote(key) + ": " +
                     reflect::test::describe(found.error()));
              }
              const auto expected = eager_root.find_field(key);
              check(found->has_value() == expected.has_value(),
                    "presence mismatch for " + quote(input) + " key " +
                        quote(key));
              if (!found->has_value()) {
                continue;
              }
              const view& actual = **found;
              const auto& eager_value = *expected;
              check_equal_msg(actual.offset(), eager_value.offset(),
                       "offset mismatch for key " + quote(key));
              check(actual.type() == eager_value.type(),
                    "type mismatch for key " + quote(key));
              check(actual.is_null() == eager_value.is_null(),
                    "is_null mismatch");
              check(actual.is_bool() == eager_value.is_bool(),
                    "is_bool mismatch");
              check(actual.is_number() == eager_value.is_number(),
                    "is_number mismatch");
              check(actual.is_string() == eager_value.is_string(),
                    "is_string mismatch");
              check(actual.is_array() == eager_value.is_array(),
                    "is_array mismatch");
              check(actual.is_object() == eager_value.is_object(),
                    "is_object mismatch");
              check(actual.is_scalar() == eager_value.is_scalar(),
                    "is_scalar mismatch");
              check(actual.as_string() == eager_value.as_string(),
                    "as_string mismatch for key " + quote(key));
              check(actual.as_bool() == eager_value.as_bool(),
                    "as_bool mismatch for key " + quote(key));
              check(actual.as_int64() == eager_value.as_int64(),
                    "as_int64 mismatch for key " + quote(key));
              check(actual.as_double() == eager_value.as_double(),
                    "as_double mismatch for key " + quote(key));
              if (!actual.is_array() && !actual.is_object()) {
                check(actual.raw() == eager_value.raw(),
                      "raw mismatch for key " + quote(key));
                check(actual.raw_string() == eager_value.raw_string(),
                      "raw_string mismatch for key " + quote(key));
              }
              const auto a_str = actual.get_string();
              const auto e_str = eager_value.get_string();
              check(a_str.has_value() == e_str.has_value(),
                    "get_string status mismatch");
              if (a_str) {
                check_equal_msg(*a_str, *e_str, "get_string value mismatch");
              }
              const auto a_i64 = actual.get_int64();
              const auto e_i64 = eager_value.get_int64();
              check(a_i64.has_value() == e_i64.has_value(),
                    "get_int64 status mismatch");
              if (a_i64) {
                check_equal_msg(*a_i64, *e_i64, "get_int64 value mismatch");
              } else {
                expect_same_error(a_i64.error(), e_i64.error(), input);
              }
              const auto a_dbl = actual.get_double();
              const auto e_dbl = eager_value.get_double();
              check(a_dbl.has_value() == e_dbl.has_value(),
                    "get_double status mismatch");
              if (a_dbl) {
                check_equal_msg(*a_dbl, *e_dbl, "get_double value mismatch");
              } else {
                expect_same_error(a_dbl.error(), e_dbl.error(), input);
              }
              const auto a_u64 = actual.get_uint64();
              const auto e_u64 = eager_value.get_uint64();
              check(a_u64.has_value() == e_u64.has_value(),
                    "get_uint64 status mismatch");
              if (a_u64) {
                check_equal_msg(*a_u64, *e_u64, "get_uint64 value mismatch");
              } else {
                expect_same_error(a_u64.error(), e_u64.error(), input);
              }
              const auto a_bool = actual.get_bool();
              const auto e_bool = eager_value.get_bool();
              check(a_bool.has_value() == e_bool.has_value(),
                    "get_bool status mismatch");
              if (a_bool) {
                check_equal_msg(*a_bool, *e_bool, "get_bool value mismatch");
              } else {
                expect_same_error(a_bool.error(), e_bool.error(), input);
              }
            }
            auto unordered = root->find_field_unordered("missing");
            if (!unordered || unordered->has_value()) {
              fail("unordered missing-key mismatch for " + quote(input));
            }
            std::vector<std::string> actual_keys;
            std::vector<std::string> eager_keys;
            auto iterated = root->for_each_member(
                [&](std::string_view key, view) { actual_keys.emplace_back(key); });
            if (!iterated) {
              fail("for_each_member failed for " + quote(input));
            }
            for (const auto member : eager_root.members()) {
              eager_keys.emplace_back(member.key);
            }
            check_equal_msg(actual_keys.size(), eager_keys.size(),
                     "member count mismatch for " + quote(input));
            for (std::size_t i = 0; i < actual_keys.size(); ++i) {
              check_equal_msg(actual_keys[i], eager_keys[i],
                       "member key mismatch");
            }
          }
          if (root->is_array()) {
            for (std::size_t i = 0; i <= root->count_elements().value_or(0);
                 ++i) {
              auto item = root->at_index(i);
              if (!item) {
                fail("at_index error for " + quote(input));
              }
              const bool expected_in_range =
                  i < eager_root.size();
              check(item->has_value() == expected_in_range,
                    "at_index presence mismatch for " + quote(input));
              if (expected_in_range) {
                check_equal_msg((*item)->offset(), eager_root[i].offset(),
                         "at_index offset mismatch");
                check((*item)->raw() == eager_root[i].raw(),
                      "at_index raw mismatch");
              }
            }
            std::vector<std::string> actual_raw;
            auto iterated = root->for_each_element(
                [&](view item) { actual_raw.emplace_back(item.raw()); });
            if (!iterated) {
              fail("for_each_element failed for " + quote(input));
            }
            check_equal_msg(actual_raw.size(), eager_root.size(),
                     "element count mismatch for " + quote(input));
            for (std::size_t i = 0; i < actual_raw.size(); ++i) {
              check_equal_msg(actual_raw[i], eager_root[i].raw(),
                       "element raw mismatch");
            }
          }
          if (root->is_scalar()) {
            check(root->type() == eager_root.type(), "scalar type");
            check(root->raw() == eager_root.raw(), "scalar raw");
            check(root->as_string() == eager_root.as_string(),
                  "scalar as_string");
            check(root->as_bool() == eager_root.as_bool(), "scalar as_bool");
            check(root->as_int64() == eager_root.as_int64(),
                  "scalar as_int64");
            check(root->as_double() == eager_root.as_double(),
                  "scalar as_double");
          }
        }
      }
      // Nested container views: field lookup and iteration from a child view.
      const std::string nested =
          "{\"first\":{\"inner\":[10,20,{\"leaf\":\"v\"}]},\"second\":4}";
      auto lazy = lazy_document::scan(nested);
      auto root = lazy->root();
      auto first = root->find_field("first");
      if (!first || !first->has_value()) {
        fail("nested first lookup failed");
      }
      auto inner = (*first)->find_field("inner");
      if (!inner || !inner->has_value()) {
        fail("nested inner lookup failed");
      }
      auto leaf_obj = (*inner)->at_index(2);
      if (!leaf_obj || !leaf_obj->has_value()) {
        fail("nested at_index failed");
      }
      auto leaf = (*leaf_obj)->find_field("leaf");
      if (!leaf || !leaf->has_value() ||
          (*leaf)->as_string() != "v") {
        fail("nested leaf lookup mismatch");
      }
      check_equal_msg((*leaf)->current_depth(), std::size_t{4},
               "nested depth mismatch");
    }};

// @test lazy_scan.view_errors_and_options
[[maybe_unused]] static const registrar test_lazy_scan_view_errors_and_options{
    "lazy_scan.view_errors_and_options", [] {
      using reflect::json::lazy::view;
      const std::vector<std::string> invalid{
          "{\"a\":1,\"b\":}",
          "{\"a\":}",
          "{\"a\":1,}",
          "{\"\\q\":1}",
          "{\"a\":1 \"b\":2}",
          "{\"a\":\"\\uD800\"}",
          "{\"a\":01}",
          "{\"a\":[1,2}",
          "tru",
          "1 2",
          bytes({'{', '"', 'k', '"', ':', '"', 0xFF, '"', '}'}),
      };
      for (const std::string& input : invalid) {
        auto canonical = reflect::json::scanner::build(input);
        check(!canonical.has_value(), "expected canonical failure");
        auto lazy = lazy_document::scan(input);
        if (!lazy) {
          expect_same_error(lazy.error(), canonical.error(), input);
          continue;
        }
        auto root = lazy->root();
        if (!root) {
          expect_same_error(root.error(), canonical.error(), input);
          continue;
        }
        if (root->is_object()) {
          auto found = root->find_field("a");
          if (!found) {
            expect_same_error(found.error(), canonical.error(), input);
            continue;
          }
        }
        auto count = root->count_elements();
        if (!count) {
          expect_same_error(count.error(), canonical.error(), input);
          continue;
        }
        auto validated = lazy->validate();
        if (validated) {
          fail("expected lazy view error for " + quote(input));
        }
        expect_same_error(validated.error(), canonical.error(), input);
      }

      // First-wins can stop before a later malformed member; last-wins scans
      // the complete object and reports the canonical error.
      const std::string late_error = "{\"a\":1,\"b\":}";
      auto canonical = reflect::json::scanner::build(late_error);
      check(!canonical.has_value(), "canonical must reject late error");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_doc = lazy_document::scan(late_error, first);
      auto first_root = first_doc->root();
      auto first_found = first_root->find_field("a");
      if (!first_found || !first_found->has_value() ||
          (*first_found)->as_int64() != 1) {
        fail("first-wins prefix lookup must succeed");
      }
      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      auto last_doc = lazy_document::scan(late_error, last);
      auto last_root = last_doc->root();
      auto last_found = last_root->find_field("a");
      if (last_found) {
        fail("last-wins lookup must surface later error");
      }
      expect_same_error(last_found.error(), canonical.error(), late_error);

      // Getters return the same type_mismatch diagnostics and offsets as
      // ondemand values.
      const std::string types =
          "{\"s\":\"x\",\"n\":1.5,\"big\":18446744073709551615,"
          "\"neg\":-9223372036854775809,\"b\":true,\"z\":null,\"o\":{}}";
      auto lazy = lazy_document::scan(types);
      auto root = lazy->root();
      auto eager = reflect::json::ondemand::parse(types);
      for (const char* key : {"s", "n", "big", "neg", "b", "z", "o"}) {
        auto actual = root->find_field(key);
        if (!actual || !actual->has_value()) {
          fail("lookup missing for type test");
        }
        const auto expected = eager->root().find_field(key);
        if (!expected) {
          fail("ondemand lookup missing for type test");
        }
        const auto a_str = (*actual)->get_string();
        const auto e_str = expected->get_string();
        check(a_str.has_value() == e_str.has_value(),
              "get_string status mismatch");
        if (!a_str) {
          expect_same_error(a_str.error(), e_str.error(), types);
        }
        const auto a_i64 = (*actual)->get_int64();
        const auto e_i64 = expected->get_int64();
        check(a_i64.has_value() == e_i64.has_value(),
              "get_int64 status mismatch");
        if (!a_i64) {
          expect_same_error(a_i64.error(), e_i64.error(), types);
        }
        const auto a_u64 = (*actual)->get_uint64();
        const auto e_u64 = expected->get_uint64();
        check(a_u64.has_value() == e_u64.has_value(),
              "get_uint64 status mismatch");
        if (!a_u64) {
          expect_same_error(a_u64.error(), e_u64.error(), types);
        }
        const auto a_dbl = (*actual)->get_double();
        const auto e_dbl = expected->get_double();
        check(a_dbl.has_value() == e_dbl.has_value(),
              "get_double status mismatch");
        if (!a_dbl) {
          expect_same_error(a_dbl.error(), e_dbl.error(), types);
        }
        const auto a_bool = (*actual)->get_bool();
        const auto e_bool = expected->get_bool();
        check(a_bool.has_value() == e_bool.has_value(),
              "get_bool status mismatch");
        if (!a_bool) {
          expect_same_error(a_bool.error(), e_bool.error(), types);
        }
      }

      // validate_utf8 and max_depth option parity on view operations.
      const std::string utf8_bad = bytes({'{', '"', 'k', '"', ':', '"', 0xFF,
                                          '"', '}'});
      parse_options strict;
      parse_options lenient;
      lenient.validate_utf8 = false;
      auto strict_doc = lazy_document::scan(utf8_bad, strict);
      auto strict_root = strict_doc->root();
      auto strict_count = strict_root->count_elements();
      auto strict_canonical = reflect::json::scanner::build(utf8_bad, strict);
      check(!strict_canonical.has_value(), "strict canonical must reject");
      if (strict_count) {
        fail("strict view count must surface utf8 error");
      }
      expect_same_error(strict_count.error(), strict_canonical.error(),
                        utf8_bad);
      auto lenient_doc = lazy_document::scan(utf8_bad, lenient);
      auto lenient_root = lenient_doc->root();
      auto lenient_count = lenient_root->count_elements();
      if (!lenient_count || *lenient_count != 1) {
        fail("lenient view count must succeed");
      }

      const std::string deep = "[[[[1]]]]";
      parse_options shallow;
      shallow.max_depth = 2;
      auto shallow_doc = lazy_document::scan(deep, shallow);
      auto shallow_root = shallow_doc->root();
      auto shallow_count = shallow_root->count_elements();
      auto shallow_canonical = reflect::json::scanner::build(deep, shallow);
      check(!shallow_canonical.has_value(), "shallow canonical must reject");
      if (shallow_count) {
        fail("shallow view count must surface depth error");
      }
      expect_same_error(shallow_count.error(), shallow_canonical.error(),
                        deep);
    }};

// @test lazy_scan.accessor_contract
[[maybe_unused]] static const registrar test_lazy_scan_accessor_contract{
    "lazy_scan.accessor_contract", [] {
      using reflect::json::lazy::view;

      static_assert(noexcept(std::declval<const view&>().find_field(
          std::string_view{})));
      static_assert(noexcept(std::declval<const view&>().find_field_unordered(
          std::string_view{})));
      static_assert(noexcept(std::declval<const view&>().at_index(0U)));
      static_assert(noexcept(std::declval<const view&>().count_elements()));
      static_assert(noexcept(std::declval<const view&>().as_string()));
      static_assert(noexcept(std::declval<const lazy_document&>().root()));
      static_assert(std::is_same_v<
                    decltype(std::declval<const view&>().find_field(
                        std::string_view{})),
                    reflect::engine::result<std::optional<view>>>);
      static_assert(std::is_same_v<
                    decltype(std::declval<const view&>().find_field_unordered(
                        std::string_view{})),
                    reflect::engine::result<std::optional<view>>>);
      static_assert(std::is_same_v<
                    decltype(std::declval<const view&>().at_index(0U)),
                    reflect::engine::result<std::optional<view>>>);
      static_assert(std::is_same_v<
                    decltype(std::declval<const view&>().count_elements()),
                    reflect::engine::result<std::size_t>>);
      static_assert(std::is_same_v<
                    decltype(std::declval<const lazy_document&>().root()),
                    reflect::engine::result<view>>);

      const std::string object_input =
          R"({"name":"Ada","count":7,"flag":true,"nothing":null,"list":[1,2]})";
      auto object_doc = lazy_document::scan(object_input);
      if (!object_doc) {
        fail("accessor contract object scan failed");
        return;
      }
      auto object_root = object_doc->root();
      if (!object_root || !object_root->is_object()) {
        fail("accessor contract root must be an object");
        return;
      }
      auto missing = object_root->find_field("missing");
      check(missing.has_value() && !missing->has_value(),
            "missing field must return a nullopt result");
      auto missing_unordered = object_root->find_field_unordered("missing");
      check(missing_unordered.has_value() && !missing_unordered->has_value(),
            "missing unordered field must return a nullopt result");
      auto wrong_index = object_root->at_index(0);
      check(wrong_index.has_value() && !wrong_index->has_value(),
            "at_index on an object must return a nullopt result");
      auto name = object_root->find_field("name");
      if (!name || !name->has_value()) {
        fail("name lookup failed");
        return;
      }
      auto wrong_field = (*name)->find_field("name");
      check(wrong_field.has_value() && !wrong_field->has_value(),
            "find_field on a scalar must return a nullopt result");
      check_eq((*name)->as_string(), std::string_view{"Ada"});
      auto name_string = (*name)->get_string();
      check(name_string && *name_string == std::string_view{"Ada"},
            "string get_string mismatch");

      const std::string array_input = "[10,20]";
      auto array_doc = lazy_document::scan(array_input);
      if (!array_doc) {
        fail("accessor contract array scan failed");
        return;
      }
      auto array_root = array_doc->root();
      if (!array_root || !array_root->is_array()) {
        fail("accessor contract root must be an array");
        return;
      }
      auto wrong_field_on_array = array_root->find_field("name");
      check(wrong_field_on_array.has_value() &&
                !wrong_field_on_array->has_value(),
            "find_field on an array must return a nullopt result");
      auto missing_index = array_root->at_index(5);
      check(missing_index.has_value() && !missing_index->has_value(),
            "missing index must return a nullopt result");
      auto first = array_root->at_index(0);
      if (!first || !first->has_value()) {
        fail("first array index failed");
        return;
      }
      check_eq((*first)->as_int64(), std::int64_t{10});
      check((*first)->as_string().empty(),
            "as_string must return empty for a non-string");
      auto number_string = (*first)->get_string();
      check(!number_string.has_value() &&
                number_string.error().code ==
                    reflect::engine::error_code::type_mismatch &&
                number_string.error().message == "expected string",
            "get_string type mismatch");

      auto string_int = (*name)->get_int64();
      check(!string_int.has_value() &&
                string_int.error().code ==
                    reflect::engine::error_code::type_mismatch &&
                string_int.error().message == "expected integer",
            "get_int64 type mismatch");
      auto string_unsigned = (*name)->get_uint64();
      check(!string_unsigned.has_value() &&
                string_unsigned.error().code ==
                    reflect::engine::error_code::type_mismatch &&
                string_unsigned.error().message == "expected unsigned integer",
            "get_uint64 type mismatch");
      auto string_double = (*name)->get_double();
      check(!string_double.has_value() &&
                string_double.error().code ==
                    reflect::engine::error_code::type_mismatch &&
                string_double.error().message == "expected number",
            "get_double type mismatch");
      auto string_bool = (*name)->get_bool();
      check(!string_bool.has_value() &&
                string_bool.error().code ==
                    reflect::engine::error_code::type_mismatch &&
                string_bool.error().message == "expected boolean",
            "get_bool type mismatch");

      // Malformed input reached during lookup or indexing returns the exact
      // canonical scanner error.
      const std::string_view malformed_object = R"({"a":1,"b":})";
      auto canonical_object = reflect::json::scanner::build(malformed_object);
      check(!canonical_object.has_value(),
            "malformed object must fail canonical scan");
      auto malformed_object_doc = lazy_document::scan(malformed_object);
      check(malformed_object_doc.has_value(),
            "malformed object must scan lazily");
      if (malformed_object_doc) {
        auto malformed_root = malformed_object_doc->root();
        if (!malformed_root) {
          fail("malformed object root failed");
        } else {
          auto bad_field = malformed_root->find_field("b");
          check(!bad_field.has_value(),
                "malformed field lookup must fail");
          if (!bad_field && !canonical_object) {
            expect_same_error(bad_field.error(), canonical_object.error(),
                              malformed_object);
          }
        }
      }

      const std::string_view malformed_array = "[1,]";
      auto canonical_array = reflect::json::scanner::build(malformed_array);
      check(!canonical_array.has_value(),
            "malformed array must fail canonical scan");
      auto malformed_array_doc = lazy_document::scan(malformed_array);
      check(malformed_array_doc.has_value(),
            "malformed array must scan lazily");
      if (malformed_array_doc) {
        auto malformed_root = malformed_array_doc->root();
        if (!malformed_root) {
          fail("malformed array root failed");
        } else {
          auto bad_index = malformed_root->at_index(1);
          check(!bad_index.has_value(),
                "malformed array index must fail");
          if (!bad_index && !canonical_array) {
            expect_same_error(bad_index.error(), canonical_array.error(),
                              malformed_array);
          }
        }
      }

      const std::string_view malformed_root_input = R"("\q")";
      auto canonical_bad_root =
          reflect::json::scanner::build(malformed_root_input);
      check(!canonical_bad_root.has_value(),
            "malformed root must fail canonical scan");
      auto bad_root_doc = lazy_document::scan(malformed_root_input);
      if (!bad_root_doc) {
        expect_same_error(bad_root_doc.error(), canonical_bad_root.error(),
                          malformed_root_input);
      } else {
        auto bad_root = bad_root_doc->root();
        check(!bad_root.has_value(), "malformed root must fail");
        if (!bad_root && !canonical_bad_root) {
          expect_same_error(bad_root.error(), canonical_bad_root.error(),
                            malformed_root_input);
        }
      }

      // root() consumes the root event from an independent cursor on each
      // call. Moving the document invalidates views created for the source.
      auto repeated_root = object_doc->root();
      check(repeated_root && repeated_root->is_object(),
            "repeated root access must succeed");
      const std::string_view moved_input = R"({"k":"v"})";
      auto moved_doc = lazy_document::scan(moved_input);
      if (!moved_doc) {
        fail("moved contract scan failed");
        return;
      }
      auto moved_root = moved_doc->root();
      if (!moved_root) {
        fail("moved contract root failed");
        return;
      }
      view stale_root = *moved_root;
      check(stale_root.valid(), "root view must start valid");
      lazy_document destination{std::move(*moved_doc)};
      check(!stale_root.valid(), "move must invalidate the source root view");
      check(stale_root.as_string().empty(),
            "invalidated view as_string must be empty");
      auto stale_string = stale_root.get_string();
      check(!stale_string.has_value() &&
                stale_string.error().code ==
                    reflect::engine::error_code::type_mismatch,
            "invalidated view get_string must report type mismatch");
      auto destination_root = destination.root();
      if (!destination_root) {
        fail("destination root failed");
        return;
      }
      auto k = destination_root->find_field("k");
      check(k && k->has_value() && (*k)->as_string() == std::string_view{"v"},
            "destination root content mismatch");
    }};

// @test lazy_scan.view_iteration_and_concurrency
[[maybe_unused]] static const registrar
    test_lazy_scan_view_iteration_and_concurrency{
        "lazy_scan.view_iteration_and_concurrency", [] {
          using reflect::json::lazy::view;
          std::string input = "{";
          for (int i = 0; i < 96; ++i) {
            if (i != 0) {
              input.push_back(',');
            }
            input += "\"k" + std::to_string(i) + "\":";
            if (i % 4 == 0) {
              input += "\"v" + std::to_string(i) + "\"";
            } else if (i % 4 == 1) {
              input += std::to_string(i * 7);
            } else if (i % 4 == 2) {
              input += (i % 8 == 2) ? "true" : "false";
            } else {
              input += "null";
            }
          }
          input += ",\"esc\\u0061ped\":99}";
          auto lazy = lazy_document::scan(input);
          auto root = lazy->root();
          auto eager = reflect::json::ondemand::parse(input);
          std::size_t seen = 0;
          auto walked = root->for_each_member(
              [&](std::string_view key, view item) {
                const std::string_view expected_key =
                    eager->root().key_at(seen);
                check_equal_msg(key, std::string_view{expected_key},
                         "wide key mismatch");
                const auto expected_value = eager->root()[std::string{key}];
                check(item.type() == expected_value.type(),
                      "wide value type mismatch");
                check(item.raw() == expected_value.raw(),
                      "wide value raw mismatch");
                ++seen;
              });
          if (!walked) {
            fail("wide iteration failed");
          }
          check_equal_msg(seen, eager->root().size(), "wide member count");
          auto count = root->count_elements();
          if (!count) {
            fail("wide count failed");
          }
          check_equal_msg(*count, eager->root().size(), "wide count mismatch");
          auto escaped = root->find_field("escaped");
          if (!escaped || !escaped->has_value() ||
              (*escaped)->as_int64() != 99) {
            fail("escaped field lookup mismatch");
          }
          auto unordered_escaped =
              root->find_field_unordered("escaped");
          if (!unordered_escaped || !unordered_escaped->has_value() ||
              (*unordered_escaped)->as_int64() != 99) {
            fail("unordered escaped field lookup mismatch");
          }

          // Concurrent const views share the document decode cache safely.
          std::atomic<int> failures{0};
          std::vector<std::thread> threads;
          for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&, t]() {
              for (int round = 0; round < 200; ++round) {
                auto local_doc = lazy_document::scan(input);
                if (!local_doc) {
                  failures.fetch_add(1);
                  continue;
                }
                auto local_root = local_doc->root();
                if (!local_root) {
                  failures.fetch_add(1);
                  continue;
                }
                auto found = local_root->find_field("escaped");
                if (!found || !found->has_value() ||
                    (*found)->as_int64() != 99) {
                  failures.fetch_add(1);
                }
                auto key = local_root->find_field(
                    "k" + std::to_string(t + 10));
                if (!key) {
                  failures.fetch_add(1);
                }
              }
            });
          }
          for (auto& thread : threads) {
            thread.join();
          }
          threads.clear();
          check_equal_msg(failures.load(), 0, "concurrent view failures");

          // Concurrent reads share one document and its escaped-key cache.
          auto shared = lazy_document::scan(input);
          std::atomic<int> shared_failures{0};
          for (int t = 0; t < 4; ++t) {
            threads.emplace_back([&]() {
              for (int round = 0; round < 500; ++round) {
                auto shared_root = shared->root();
                if (!shared_root) {
                  shared_failures.fetch_add(1);
                  continue;
                }
                auto found = shared_root->find_field("escaped");
                if (!found || !found->has_value() ||
                    (*found)->as_int64() != 99) {
                  shared_failures.fetch_add(1);
                }
              }
            });
          }
          for (auto& thread : threads) {
            thread.join();
          }
          check_equal_msg(shared_failures.load(), 0, "shared concurrent failures");
        }};

// @test lazy_scan.view_child_index_reuse
[[maybe_unused]] static const registrar test_lazy_scan_view_child_index_reuse{
    "lazy_scan.view_child_index_reuse", [] {
      using reflect::json::lazy::view;
      const std::string nul_key("\0key", 4);
      const std::string input =
          "{\"a\":1,\"b\":{\"x\":2,\"y\":[3,4]},\"a\":5,"
          "\"\\u0000key\":\"nul\\u0001\",\"esc\\u0041ped\":6}";
      for (const duplicate_keys policy :
           {duplicate_keys::last_wins, duplicate_keys::first_wins}) {
        parse_options options;
        options.duplicates = policy;
        auto lazy = lazy_document::scan(input, options);
        if (!lazy) {
          fail("lazy scan failed for child index input");
        }
        auto eager = reflect::json::ondemand::parse(input, options);
        if (!eager) {
          fail("ondemand parse failed for child index input");
        }
        auto root = lazy->root();
        if (!root) {
          fail("lazy root failed for child index input");
        }
        const auto expected_a = eager->root().find_field("a");
        // Repeated interleaved lookups and container metadata.
        for (int round = 0; round < 4; ++round) {
          auto a = root->find_field("a");
          if (!a || !a->has_value()) {
            fail("repeated field lookup failed");
          }
          check_equal_msg((*a)->as_int64(), expected_a->as_int64(),
                          "duplicate policy lookup mismatch");
          auto nul = root->find_field(nul_key);
          if (!nul || !nul->has_value() ||
              (*nul)->as_string().size() != 4 ||
              (*nul)->as_string()[3] != '\x01') {
            fail("NUL/control key lookup mismatch");
          }
          auto escaped = root->find_field_unordered("escAped");
          if (!escaped || !escaped->has_value() ||
              (*escaped)->as_int64() != 6) {
            fail("escaped key repeated lookup mismatch");
          }
          auto count = root->count_elements();
          if (!count || *count != 5) {
            fail("repeated count mismatch");
          }
          auto missing = root->find_field("missing");
          if (!missing || missing->has_value()) {
            fail("missing repeated lookup mismatch");
          }
        }
        auto b = root->find_field("b");
        if (!b || !b->has_value()) {
          fail("nested container lookup failed");
        }
        for (int round = 0; round < 3; ++round) {
          auto x = (*b)->find_field("x");
          if (!x || !x->has_value() || (*x)->as_int64() != 2) {
            fail("nested repeated lookup mismatch");
          }
          auto y = (*b)->find_field("y");
          if (!y || !y->has_value()) {
            fail("nested array lookup failed");
          }
          for (std::size_t i = 0; i < 2; ++i) {
            auto item = (*y)->at_index(i);
            if (!item || !item->has_value() ||
                (*item)->as_int64() != static_cast<std::int64_t>(i + 3)) {
              fail("nested repeated at_index mismatch");
            }
          }
          auto count = (*b)->count_elements();
          if (!count || *count != 2) {
            fail("nested repeated count mismatch");
          }
        }
        // Copying a view shares the child index without mutating cursor
        // snapshots held by other copies.
        auto snapshot = *root;
        std::vector<std::string> keys_a;
        std::vector<std::string> keys_b;
        auto walk_a = snapshot.for_each_member(
            [&](std::string_view key, view item) {
              keys_a.emplace_back(key);
              (void)item;
            });
        auto walk_b = root->for_each_member(
            [&](std::string_view key, view item) {
              keys_b.emplace_back(key);
              (void)item;
            });
        if (!walk_a || !walk_b || keys_a != keys_b) {
          fail("repeated cache iteration mismatch");
        }
        std::vector<std::string> eager_keys;
        for (const auto member : eager->root().members()) {
          eager_keys.emplace_back(member.key);
        }
        check_equal_msg(keys_a.size(), eager_keys.size(),
                        "cached member count mismatch");
        for (std::size_t i = 0; i < keys_a.size(); ++i) {
          check_equal_msg(keys_a[i], eager_keys[i],
                          "cached member key mismatch");
        }
        // A fresh view reached through streaming iteration populates child
        // caches without changing outer iteration results.
        auto stream_root = lazy->root();
        std::size_t callbacks = 0;
        auto streamed = stream_root->for_each_member(
            [&](std::string_view key, view item) {
              ++callbacks;
              if (key == "b") {
                auto x = item.find_field("x");
                if (!x || !x->has_value() || (*x)->as_int64() != 2) {
                  fail("streamed nested lookup mismatch");
                }
              }
            });
        if (!streamed || callbacks != eager->root().size()) {
          fail("streamed member iteration mismatch");
        }
        auto original = root->find_field("a");
        if (!original || !original->has_value() ||
            (*original)->as_int64() != expected_a->as_int64()) {
          fail("snapshot lookup changed after cache operations");
        }
        check(lazy->validate().has_value(), "validate after cache use");
      }

      // Array child index reuse and snapshot independence.
      const std::string array_input =
          "[{\"k\":1},{\"k\":2},{\"k\":3},{\"k\":4},{\"k\":5}]";
      auto lazy_array = lazy_document::scan(array_input);
      auto array_root = lazy_array->root();
      const std::size_t order[] = {4, 0, 2, 4, 1, 3, 0};
      for (const std::size_t target : order) {
        auto item = array_root->at_index(target);
        if (!item || !item->has_value()) {
          fail("array random at_index failed");
        }
        auto k = (*item)->find_field("k");
        if (!k || !k->has_value() ||
            (*k)->as_int64() != static_cast<std::int64_t>(target + 1)) {
          fail("array random element mismatch");
        }
      }
      auto array_count = array_root->count_elements();
      if (!array_count || *array_count != 5) {
        fail("array count mismatch");
      }
      auto array_copy = *array_root;
      auto out_of_range = array_root->at_index(99);
      if (!out_of_range || out_of_range->has_value()) {
        fail("array out-of-range lookup mismatch");
      }
      std::size_t elements = 0;
      auto iterated = array_copy.for_each_element(
          [&](view item) {
            auto k = item.find_field("k");
            if (!k || !k->has_value() ||
                (*k)->as_int64() != static_cast<std::int64_t>(++elements)) {
              fail("array cached iteration mismatch");
            }
          });
      if (!iterated || elements != 5) {
        fail("array cached iteration count mismatch");
      }
    }};

// @test lazy_scan.view_child_index_errors
[[maybe_unused]] static const registrar test_lazy_scan_view_child_index_errors{
    "lazy_scan.view_child_index_errors", [] {
      using reflect::json::lazy::view;
      const std::string late_error = "{\"a\":{\"x\":1},\"b\":}";
      auto canonical = reflect::json::scanner::build(late_error);
      check(!canonical.has_value(), "canonical must reject late error");
      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto first_doc = lazy_document::scan(late_error, first);
      auto first_root = first_doc->root();
      auto a = first_root->find_field("a");
      if (!a || !a->has_value()) {
        fail("first-wins prefix lookup failed");
      }
      auto x = (*a)->find_field("x");
      if (!x || !x->has_value() || (*x)->as_int64() != 1) {
        fail("first-wins nested prefix lookup failed");
      }
      auto b = first_root->find_field("b");
      if (b) {
        fail("first-wins late lookup must error");
      }
      expect_same_error(b.error(), canonical.error(), late_error);
      // A later error must not poison an earlier cached match.
      auto a_again = first_root->find_field("a");
      if (!a_again || !a_again->has_value()) {
        fail("cached prefix match must survive later error");
      }
      std::size_t callbacks = 0;
      auto iterated = first_root->for_each_member(
          [&](std::string_view key, view) {
            ++callbacks;
            if (key != "a") {
              fail("iteration callback invoked for malformed member");
            }
          });
      if (iterated) {
        fail("iteration must surface malformed member");
      }
      expect_same_error(iterated.error(), canonical.error(), late_error);
      check_equal_msg(callbacks, std::size_t{1},
                      "iteration callback count before error");

      parse_options last;
      last.duplicates = duplicate_keys::last_wins;
      auto last_doc = lazy_document::scan(late_error, last);
      auto last_root = last_doc->root();
      auto poisoned = last_root->find_field("a");
      if (poisoned) {
        fail("last-wins lookup must surface later error");
      }
      expect_same_error(poisoned.error(), canonical.error(), late_error);
      auto poisoned_again = last_root->find_field("a");
      if (poisoned_again) {
        fail("repeated last-wins lookup must keep error");
      }
      expect_same_error(poisoned_again.error(), canonical.error(), late_error);
      auto count = last_root->count_elements();
      if (count) {
        fail("last-wins count must surface later error");
      }
      expect_same_error(count.error(), canonical.error(), late_error);

      // Array lazy prefix: target before malformed suffix remains available.
      const std::string array_error = "[1,2,]";
      auto array_canonical = reflect::json::scanner::build(array_error);
      check(!array_canonical.has_value(), "canonical must reject array error");
      auto array_doc = lazy_document::scan(array_error);
      auto array_root = array_doc->root();
      auto zero = array_root->at_index(0);
      if (!zero || !zero->has_value() || (*zero)->as_int64() != 1) {
        fail("array prefix at_index failed");
      }
      auto two = array_root->at_index(2);
      if (two) {
        fail("array malformed suffix must error");
      }
      expect_same_error(two.error(), array_canonical.error(), array_error);
      auto zero_again = array_root->at_index(0);
      if (!zero_again || !zero_again->has_value() ||
          (*zero_again)->as_int64() != 1) {
        fail("array cached prefix must survive later error");
      }
      std::size_t array_callbacks = 0;
      auto array_iterated = array_root->for_each_element(
          [&](view) { ++array_callbacks; });
      if (array_iterated) {
        fail("array iteration must surface malformed suffix");
      }
      check_equal_msg(array_callbacks, std::size_t{2},
                      "array iteration callback count before error");
      expect_same_error(array_iterated.error(), array_canonical.error(),
                        array_error);

      // Repeated cache access with strict UTF-8 and depth options returns
      // the same canonical diagnostics.
      const std::string utf8_bad =
          bytes({'{', '"', 'k', '"', ':', '"', 0xFF, '"', '}'});
      auto strict_canonical = reflect::json::scanner::build(utf8_bad);
      check(!strict_canonical.has_value(), "strict canonical must reject");
      auto strict_doc = lazy_document::scan(utf8_bad);
      auto strict_root = strict_doc->root();
      for (int round = 0; round < 2; ++round) {
        auto first_count = strict_root->count_elements();
        if (first_count) {
          fail("strict repeated count must error");
        }
        expect_same_error(first_count.error(), strict_canonical.error(),
                          utf8_bad);
        auto first_lookup = strict_root->find_field("k");
        if (first_lookup) {
          fail("strict repeated lookup must error");
        }
        expect_same_error(first_lookup.error(), strict_canonical.error(),
                          utf8_bad);
      }
    }};

// @test lazy_scan.view_compact_snapshot_paths
[[maybe_unused]] static const registrar
    test_lazy_scan_view_compact_snapshot_paths{
        "lazy_scan.view_compact_snapshot_paths", [] {
          using reflect::json::lazy::view;

          // Streaming iteration keeps compact child snapshots valid after the
          // four-slot child index rotates and after cached iteration runs.
          std::string streamed = "[";
          for (int i = 0; i < 8; ++i) {
            if (i != 0) {
              streamed.push_back(',');
            }
            streamed += "{\"id\":" + std::to_string(i) + ",\"box\":{\"k\":\"b" +
                        std::to_string(i) + "\",\"arr\":[" +
                        std::to_string(i) + "," + std::to_string(i + 10) +
                        "]},\"esc\\u0041ped\":" +
                        (i % 2 == 0 ? "true" : "false") + "}";
          }
          streamed.push_back(']');
          auto doc = lazy_document::scan(streamed);
          if (!doc) {
            fail("compact snapshot scan failed");
          }
          auto root = doc->root();
          if (!root || !root->is_array()) {
            fail("compact snapshot root must be an array");
          }
          std::vector<view> saved_records;
          std::vector<view> saved_boxes;
          int streamed_seen = 0;
          auto stream_status = root->for_each_element([&](view record) {
            auto id = record.find_field("id");
            auto box = record.find_field("box");
            auto escaped = record.find_field("escAped");
            if (!id || !box || !escaped || !id->has_value() ||
                !box->has_value() || !escaped->has_value()) {
              fail("streamed nested lookup failed");
              return;
            }
            const std::int64_t expected_id = streamed_seen;
            if ((**id).as_int64() != expected_id) {
              fail("streamed id mismatch");
            }
            if ((**escaped).as_bool() != (streamed_seen % 2 == 0)) {
              fail("streamed escaped-key bool mismatch");
            }
            auto key_value = (**box).find_field("k");
            auto items = (**box).find_field("arr");
            if (!key_value || !items || !key_value->has_value() ||
                !items->has_value()) {
              fail("streamed nested container lookup failed");
            }
            const std::string expected_key = "b" + std::to_string(streamed_seen);
            if ((**key_value).as_string() != expected_key) {
              fail("streamed nested string mismatch");
            }
            auto first_item = (**items).at_index(0);
            auto second_item = (**items).at_index(1);
            if (!first_item || !second_item || !first_item->has_value() ||
                !second_item->has_value() ||
                (**first_item).as_int64() != expected_id ||
                (**second_item).as_int64() != expected_id + 10) {
              fail("streamed nested array lookup mismatch");
            }
            if (streamed_seen < 2) {
              saved_records.push_back(record);
              saved_boxes.push_back(**box);
            }
            ++streamed_seen;
          });
          if (!stream_status || streamed_seen != 8) {
            fail("streamed iteration failed");
          }
          if (saved_records.size() != std::size_t{2} ||
              saved_boxes.size() != std::size_t{2}) {
            fail("streamed snapshots were not saved");
          }
          for (int i = 0; i < 2; ++i) {
            auto id = saved_records[static_cast<std::size_t>(i)].find_field("id");
            auto k = saved_boxes[static_cast<std::size_t>(i)].find_field("k");
            if (!id || !k || !id->has_value() || !k->has_value() ||
                (**id).as_int64() != static_cast<std::int64_t>(i) ||
                (**k).as_string() != "b" + std::to_string(i)) {
              fail("saved compact snapshot became invalid after eviction");
            }
          }
          auto count = root->count_elements();
          if (!count || *count != std::size_t{8}) {
            fail("root count after streaming mismatch");
          }
          int cached_seen = 0;
          auto cached_status = root->for_each_element([&](view record) {
            auto id = record.find_field("id");
            auto box = record.find_field("box");
            if (!id || !box || !id->has_value() || !box->has_value()) {
              fail("cached nested lookup failed");
              return;
            }
            auto arr = (**box).find_field("arr");
            if (!arr || !arr->has_value()) {
              fail("cached nested array lookup failed");
              return;
            }
            auto item = (**arr).at_index(1);
            if (!item || !item->has_value() ||
                (**id).as_int64() != static_cast<std::int64_t>(cached_seen) ||
                (**item).as_int64() !=
                    static_cast<std::int64_t>(cached_seen + 10)) {
              fail("cached snapshot iteration mismatch");
            }
            ++cached_seen;
          });
          if (!cached_status || cached_seen != 8) {
            fail("cached snapshot iteration failed");
          }
          if (!doc->validate().has_value()) {
            fail("validate after compact snapshot cache use failed");
          }

          // Duplicate policies and escaped keys use the compact key span on
          // both streaming and cached lookup paths.
          const std::string duplicate_input =
              "{\"a\":1,\"b\":{\"x\":2},\"a\":3,\"\\u0062\":{\"x\":4},"
              "\"c\":[5,{\"d\":6}]}";
          for (const duplicate_keys policy :
               {duplicate_keys::last_wins, duplicate_keys::first_wins}) {
            parse_options options;
            options.duplicates = policy;
            auto lazy = lazy_document::scan(duplicate_input, options);
            if (!lazy) {
              fail("duplicate compact key scan failed");
            }
            auto lazy_root = lazy->root();
            if (!lazy_root) {
              fail("duplicate compact key root failed");
            }
            for (int round = 0; round < 3; ++round) {
              auto b = lazy_root->find_field("b");
              if (!b || !b->has_value()) {
                fail("duplicate escaped key lookup failed");
              }
              auto x = (**b).find_field("x");
              const std::int64_t expected_x =
                  policy == duplicate_keys::first_wins ? 2 : 4;
              if (!x || !x->has_value() || (**x).as_int64() != expected_x) {
                fail("duplicate escaped key value mismatch");
              }
              auto a = lazy_root->find_field("a");
              if (!a || !a->has_value() ||
                  (**a).as_int64() != (policy == duplicate_keys::first_wins
                                           ? 1
                                           : 3)) {
                fail("duplicate policy lookup mismatch");
              }
            }
            std::vector<std::pair<std::string, std::int64_t>> members;
            auto walked = lazy_root->for_each_member(
                [&](std::string_view key, view item) {
                  members.emplace_back(
                      std::string{key},
                      item.is_scalar() ? item.as_int64() : std::int64_t{-1});
                });
            if (!walked || members.size() != std::size_t{5}) {
              fail("duplicate compact key iteration failed");
            }
            check_equal_msg(members[0].first, std::string{"a"},
                            "first member key");
            check_equal_msg(members[1].first, std::string{"b"},
                            "second member key");
            check_equal_msg(members[2].first, std::string{"a"},
                            "third member key");
            check_equal_msg(members[3].first, std::string{"b"},
                            "decoded escaped member key");
            check_equal_msg(members[4].first, std::string{"c"},
                            "last member key");
          }

          // Canonical-tape documents (duplicate rejection and trailing
          // content) resume compact snapshots from the eager event tape.
          parse_options reject;
          reject.duplicates = duplicate_keys::reject;
          const std::string canonical_input =
              "{\"r\":{\"a\":1,\"arr\":[true,null]},\"t\":\"x\"}";
          auto canonical_doc = lazy_document::scan(canonical_input, reject);
          if (!canonical_doc) {
            fail("canonical tape scan failed");
          }
          auto canonical_root = canonical_doc->root();
          if (!canonical_root || !canonical_root->is_object()) {
            fail("canonical tape root failed");
          }
          auto r = canonical_root->find_field("r");
          if (!r || !r->has_value()) {
            fail("canonical tape nested lookup failed");
          }
          auto canonical_copy = **r;
          auto a = canonical_copy.find_field("a");
          auto arr = canonical_copy.find_field("arr");
          if (!a || !arr || !a->has_value() || !arr->has_value() ||
              (**a).as_int64() != 1) {
            fail("canonical tape snapshot lookup failed");
          }
          auto flag = (**arr).at_index(0);
          auto null_item = (**arr).at_index(1);
          if (!flag || !null_item || !flag->has_value() ||
              !null_item->has_value() || (**flag).as_bool() != true ||
              !(**null_item).is_null()) {
            fail("canonical tape array snapshot mismatch");
          }
          auto canonical_count = (**arr).count_elements();
          if (!canonical_count || *canonical_count != std::size_t{2}) {
            fail("canonical tape array count mismatch");
          }

          parse_options trailing;
          trailing.allow_trailing = true;
          const std::string trailing_input = "{\"r\":[1,{\"a\":\"b\"}]} tail";
          auto trailing_doc = lazy_document::scan(trailing_input, trailing);
          if (!trailing_doc) {
            fail("trailing tape scan failed");
          }
          auto trailing_root = trailing_doc->root();
          if (!trailing_root) {
            fail("trailing tape root failed");
          }
          auto trailing_r = trailing_root->find_field("r");
          if (!trailing_r || !trailing_r->has_value()) {
            fail("trailing tape nested lookup failed");
          }
          auto nested = (**trailing_r).at_index(1);
          if (!nested || !nested->has_value()) {
            fail("trailing tape nested array lookup failed");
          }
          auto nested_a = (**nested).find_field("a");
          if (!nested_a || !nested_a->has_value() ||
              (**nested_a).as_string() != "b") {
            fail("trailing tape nested snapshot mismatch");
          }

          // A late error inside a compact child snapshot reports the exact
          // canonical scanner error; first-wins stops before that error.
          const std::string late = "[{\"a\":1,\"b\":\"\\q\"}]";
          auto late_canonical = reflect::json::scanner::build(late);
          if (late_canonical) {
            fail("late error canonical must fail");
          }
          auto late_doc = lazy_document::scan(late);
          if (!late_doc) {
            fail("stage1 late error scan failed");
          }
          auto late_root = late_doc->root();
          if (!late_root) {
            fail("late error root failed");
          }
          auto late_record = late_root->at_index(0);
          if (!late_record || !late_record->has_value()) {
            fail("late error record lookup failed");
          }
          std::size_t late_members = 0;
          auto late_iterated = (**late_record).for_each_member(
              [&](std::string_view, view) { ++late_members; });
          if (late_iterated) {
            fail("late error iteration must surface");
          }
          expect_same_error(late_iterated.error(), late_canonical.error(),
                            late);
          check_equal_msg(late_members, std::size_t{1},
                          "late error callback count");
          auto late_lookup = (**late_record).find_field("a");
          if (late_lookup) {
            fail("last-wins late error must surface");
          }
          expect_same_error(late_lookup.error(), late_canonical.error(), late);
          parse_options late_first;
          late_first.duplicates = duplicate_keys::first_wins;
          auto late_first_doc = lazy_document::scan(late, late_first);
          if (!late_first_doc) {
            fail("first-wins late scan failed");
          }
          auto late_first_root = late_first_doc->root();
          if (!late_first_root) {
            fail("first-wins late root failed");
          }
          auto first_record = late_first_root->at_index(0);
          if (!first_record || !first_record->has_value()) {
            fail("first-wins late record lookup failed");
          }
          auto first_a = (**first_record).find_field("a");
          if (!first_a || !first_a->has_value() ||
              (**first_a).as_int64() != 1) {
            fail("first-wins late lookup must stop before error");
          }

          // Deep compact snapshots use overflow cursor frames safely.
          std::string deep;
          for (int i = 0; i < 12; ++i) {
            deep += (i % 2 == 0) ? "{\"k\":" : "[";
          }
          const std::size_t deep_limit = deep.size();
          deep += "42";
          for (int i = 11; i >= 0; --i) {
            deep += (i % 2 == 0) ? "}" : "]";
          }
          auto deep_doc = lazy_document::scan(deep);
          if (!deep_doc) {
            fail("deep compact scan failed");
          }
          auto deep_root = deep_doc->root();
          if (!deep_root) {
            fail("deep compact root failed");
          }
          auto deep_count = deep_root->count_elements();
          if (!deep_count || *deep_count != std::size_t{1}) {
            fail("deep compact root count failed");
          }
          view cursor_view = *deep_root;
          for (int i = 0; i < 12; ++i) {
            if (i % 2 == 0) {
              auto next = cursor_view.find_field("k");
              if (!next || !next->has_value()) {
                fail("deep object snapshot lookup failed");
                return;
              }
              cursor_view = **next;
            } else {
              auto next = cursor_view.at_index(0);
              if (!next || !next->has_value()) {
                fail("deep array snapshot lookup failed");
                return;
              }
              cursor_view = **next;
            }
          }
          if (!cursor_view.is_number() || cursor_view.as_int64() != 42) {
            fail("deep compact snapshot leaf mismatch");
          }
          check_equal_msg(cursor_view.offset(),
                          static_cast<std::size_t>(deep_limit),
                          "deep compact leaf offset");
          if (!deep_doc->validate().has_value()) {
            fail("deep compact validate failed");
          }
        }};

template <class T>
void expect_result_equal(const reflect::engine::result<T>& actual,
                         const reflect::engine::result<T>& expected,
                         const std::string& context,
                         std::source_location location =
                             std::source_location::current()) {
  if (actual.has_value() != expected.has_value()) {
    fail("status mismatch: " + context, location);
    return;
  }
  if (actual.has_value()) {
    if (!(*actual == *expected)) {
      fail("value mismatch: " + context, location);
    }
    return;
  }
  expect_same_error(actual.error(), expected.error(), context, location);
}

// @test lazy_scan.view_numeric_getter_parity
[[maybe_unused]] static const registrar test_lazy_scan_view_numeric_getter_parity{
    "lazy_scan.view_numeric_getter_parity", [] {
      using reflect::json::lazy::view;
      const std::vector<std::string> values{
          "0",
          "-0",
          "1",
          "-1",
          "127",
          "128",
          "-128",
          "-129",
          "255",
          "256",
          "-255",
          "-256",
          "32767",
          "32768",
          "-32768",
          "-32769",
          "65535",
          "65536",
          "-65535",
          "-65536",
          "2147483647",
          "2147483648",
          "-2147483648",
          "-2147483649",
          "4294967295",
          "4294967296",
          "-4294967295",
          "-4294967296",
          "9223372036854775807",
          "9223372036854775808",
          "-9223372036854775808",
          "-9223372036854775809",
          "18446744073709551615",
          "18446744073709551616",
          "1.0",
          "1e2",
          "-0.0",
          "1.5e300",
          "true",
          "false",
          "null",
          "\"12\"",
          "\"text\"",
          "[1]",
          "{\"a\":1}",
      };
      std::string input = "{";
      for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
          input.push_back(',');
        }
        input += "\"v" + std::to_string(i) + "\":" + values[i];
      }
      input.push_back('}');

      auto lazy = lazy_document::scan(input);
      if (!lazy) {
        fail("numeric getter lazy scan failed");
        return;
      }
      auto root = lazy->root();
      if (!root || !root->is_object()) {
        fail("numeric getter root must be an object");
        return;
      }
      auto eager = reflect::json::ondemand::parse(input);
      if (!eager) {
        fail("numeric getter ondemand parse failed");
        return;
      }
      const auto eager_root = eager->root();
      for (std::size_t i = 0; i < values.size(); ++i) {
        const std::string key = "v" + std::to_string(i);
        auto found = root->find_field(key);
        if (!found || !found->has_value()) {
          fail("numeric getter lookup failed for " + key);
          continue;
        }
        const view& actual = **found;
        const auto expected = eager_root.find_field(key);
        if (!expected.has_value()) {
          fail("numeric getter ondemand lookup failed for " + key);
          continue;
        }
        const auto& reference = *expected;
        const std::string context = key + " (" + values[i] + ")";
        const auto a_int64 = actual.get_int64();
        const auto e_int64 = reference.get_int64();
        expect_result_equal(a_int64, e_int64, context + " get_int64");
        const auto a_int32 = actual.get_int32();
        const auto e_int32 = reference.get_int32();
        expect_result_equal(a_int32, e_int32, context + " get_int32");
        const auto a_int16 = actual.get_int16();
        const auto e_int16 = reference.get_int16();
        expect_result_equal(a_int16, e_int16, context + " get_int16");
        const auto a_int8 = actual.get_int8();
        const auto e_int8 = reference.get_int8();
        expect_result_equal(a_int8, e_int8, context + " get_int8");
        const auto a_uint64 = actual.get_uint64();
        const auto e_uint64 = reference.get_uint64();
        expect_result_equal(a_uint64, e_uint64, context + " get_uint64");
        const auto a_uint32 = actual.get_uint32();
        const auto e_uint32 = reference.get_uint32();
        expect_result_equal(a_uint32, e_uint32, context + " get_uint32");
        const auto a_uint16 = actual.get_uint16();
        const auto e_uint16 = reference.get_uint16();
        expect_result_equal(a_uint16, e_uint16, context + " get_uint16");
        const auto a_uint8 = actual.get_uint8();
        const auto e_uint8 = reference.get_uint8();
        expect_result_equal(a_uint8, e_uint8, context + " get_uint8");
        const auto a_double = actual.get_double();
        const auto e_double = reference.get_double();
        expect_result_equal(a_double, e_double, context + " get_double");
        const auto a_bool = actual.get_bool();
        const auto e_bool = reference.get_bool();
        expect_result_equal(a_bool, e_bool, context + " get_bool");
        const auto a_string = actual.get_string();
        const auto e_string = reference.get_string();
        expect_result_equal(a_string, e_string, context + " get_string");
      }
    }};

// @test lazy_scan.utf8_strict_and_lenient_matrix
[[maybe_unused]] static const registrar test_lazy_scan_utf8_matrix{
    "lazy_scan.utf8_strict_and_lenient_matrix", [] {
      const std::vector<std::string> corpus{
          bytes({'"', 0xFF, '"'}),
          bytes({'"', 0xC3, '"'}),
          bytes({'"', 0xC3, 0x28, '"'}),
          bytes({'"', 0xE2, 0x82, '"'}),
          bytes({'"', 0xE2, 0x28, 0xA1, '"'}),
          bytes({'"', 0xED, 0xA0, 0x80, '"'}),
          bytes({'"', 0xF0, 0x9F, 0x98, '"'}),
          bytes({'"', 0xF4, 0x90, 0x80, 0x80, '"'}),
          bytes({'"', 0x80, '"'}),
          bytes({'"', 0xBF, '"'}),
          bytes({'"', 0xC0, 0xAF, '"'}),
          bytes({'"', 0xE0, 0x80, 0xAF, '"'}),
          bytes({'"', 0xC3, 0xA9, '"'}),
          bytes({'"', 0xE2, 0x82, 0xAC, '"'}),
          bytes({'"', 0xF0, 0x9F, 0x98, 0x80, '"'}),
          bytes({'{', '"', 'k', '"', ':', '"', 0xFF, '"', '}'}),
          bytes({'{', '"', 'k', '"', ':', '"', 0xC3, '"', '}'}),
          bytes({'{', '"', 0xFF, '"', ':', '1', '}'}),
          bytes({'[', '"', 0xE2, 0x82, '"', ',', '1', ']'}),
          bytes({'[', '1', ',', '"', 0xF4, 0x90, 0x80, 0x80, '"', ']'}),
          bytes({'[', '"', 0xC3, 0xA9, '"', ',', '"', 0xFF, '"', ']'}),
          bytes({'{', '"', 'a', '"', ':', '"', 'o', 'k', '"', ',',
                 '"', 'b', '"', ':', '"', 0xFF, '"', '}'}),
          bytes({'{', '"', 'a', '"', ':', '"', 0xFF, '"', ',',
                 '"', 'b', '"', ':', '1', '}'}),
          bytes({'{', '"', 'a', '"', ':', '[', '"', 'x', '"', ',',
                 '"', 0xC3, '"', ']', '}'}),
          bytes({'"', 'p', 'r', 'e', 'f', 'i', 'x', ' ', 0xFF, ' ', 's',
                 'u', 'f', 'f', 'i', 'x', '"'}),
          bytes({'"', 'a', '\\', '"', 'b', 0xFF, 'c', '"'}),
          bytes({'"', 0xC3, 0xA9, 0xFF, 0xC3, 0xA9, '"'}),
          bytes({'"', 0xFF, 0xFE, '"'}),
          bytes({'{', '"', 'k', '"', ':', '"', '\\', 'n', 0xFF, '"', '}'}),
      };
      parse_options strict;
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const std::string& input : corpus) {
        expect_lazy_parity(input, strict);
        expect_lazy_parity(input, lenient);
        const auto canonical = reflect::json::scanner::build(input, strict);
        auto scanned = lazy_document::scan(input, strict);
        if (canonical) {
          if (!scanned) {
            fail("strict lazy scan failed for valid input " + quote(input));
          }
          check(scanned->stage1_only(), "valid strict uses stage1");
          auto validated = scanned->validate();
          check(validated.has_value(), "strict validate succeeds");
          const std::vector<event> actual = drain(*scanned);
          expect_events_equal(actual, reference_events(*canonical), input);
        } else {
          if (!scanned) {
            fail("strict lazy scan should defer failure for " + quote(input));
          }
          check(scanned->stage1_only(), "invalid utf8 stays stage1");
          auto validated = scanned->validate();
          check(!validated.has_value(), "strict validate reports error");
          if (!validated) {
            expect_same_error(validated.error(), canonical.error(), input);
          }
        }
        const auto lenient_canonical =
            reflect::json::scanner::build(input, lenient);
        if (!lenient_canonical) {
          fail("lenient canonical failed for " + quote(input));
        }
        auto lenient_scan = lazy_document::scan(input, lenient);
        if (!lenient_scan) {
          fail("lenient lazy scan failed for " + quote(input));
        }
        check(lenient_scan->stage1_only(), "lenient uses stage1");
        auto lenient_validated = lenient_scan->validate();
        check(lenient_validated.has_value(), "lenient validate succeeds");
        expect_events_equal(drain(*lenient_scan),
                            reference_events(*lenient_canonical), input);
      }
    }};

// @test lazy_scan.utf8_prefix_and_error_timing
[[maybe_unused]] static const registrar test_lazy_scan_utf8_prefix_timing{
    "lazy_scan.utf8_prefix_and_error_timing", [] {
      const std::string input = bytes(
          {'{', '"', 'o', 'k', '"', ':', '1', ',', '"', 'l', 'i', 's', 't',
           '"', ':', '[', '"', 'a', '"', ',', '"', 'b', '"', ']', ',',
           '"', 'b', 'a', 'd', '"', ':', '"', 0xFF, '"', '}'});
      auto canonical = reflect::json::scanner::build(input);
      check(!canonical.has_value(), "canonical rejects invalid utf8");
      auto scanned = lazy_document::scan(input);
      if (!scanned) {
        fail("lazy scan must defer invalid utf8");
      }
      check(scanned->stage1_only(), "deferred input uses stage1");
      auto walker = scanned->walk();
      std::vector<event> prefix;
      for (int step = 0; step < 6; ++step) {
        event item{};
        const cursor_status status = walker.next(item);
        if (status != cursor_status::event) {
          fail("prefix step should emit event");
        }
        check(!walker.has_error(), "prefix cursor has no error yet");
        prefix.push_back(item);
      }
      check_eq(prefix.size(), std::size_t{6});
      event item{};
      bool saw_error = false;
      for (;;) {
        const cursor_status status = walker.next(item);
        if (status == cursor_status::error) {
          saw_error = true;
          break;
        }
        if (status == cursor_status::end) {
          break;
        }
        prefix.push_back(item);
      }
      check(saw_error, "invalid utf8 must fail during traversal");
      if (!canonical) {
        expect_same_error(walker.error(), canonical.error(), input);
      }
      check(walker.has_error(), "cursor error state set");
      event ignored{};
      check(walker.next(ignored) == cursor_status::error,
            "cursor error is sticky");
      if (!canonical) {
        expect_same_error(walker.error(), canonical.error(), input);
      }
      const std::string malformed_escape =
          "{\"a\":1,\"b\":[true,false],\"c\":\"bad\\q\"}";
      auto escape_canonical =
          reflect::json::scanner::build(malformed_escape);
      check(!escape_canonical.has_value(), "malformed escape rejected");
      auto escape_scan = lazy_document::scan(malformed_escape);
      if (!escape_scan) {
        fail("lazy scan must defer escape validation");
      }
      check(escape_scan->stage1_only(), "escape input uses stage1");
      auto escape_validated = escape_scan->validate();
      check(!escape_validated.has_value(), "escape validate fails");
      if (!escape_validated && !escape_canonical) {
        expect_same_error(escape_validated.error(),
                          escape_canonical.error(), malformed_escape);
      }
      auto escape_walker = escape_scan->walk();
      bool escaped_error = false;
      for (;;) {
        event current{};
        const cursor_status status = escape_walker.next(current);
        if (status == cursor_status::error) {
          escaped_error = true;
          break;
        }
        if (status == cursor_status::end) {
          break;
        }
      }
      check(escaped_error, "cursor reports escape error on traversal");
      if (!escape_canonical) {
        expect_same_error(escape_walker.error(),
                          escape_canonical.error(), malformed_escape);
      }
      check(escape_walker.fell_back(),
            "escape failure triggers canonical fallback");
    }};

// @test lazy_scan.escaped_validation_matrix
[[maybe_unused]] static const registrar test_lazy_scan_escaped_matrix{
    "lazy_scan.escaped_validation_matrix", [] {
      const std::vector<std::string> corpus{
          R"("plain")",
          R"("a\nb")",
          R"("a\tb\rc\bd\fe")",
          R"("quote\"slash\\solidus\/")",
          R"("\u0041\u00e9\u20ac")",
          R"("\uD83D\uDE00")",
          R"("\uDBFF\uDFFF")",
          R"("\u0000")",
          R"("\q")",
          R"("\")",
          R"("\u")",
          R"("\u0")",
          R"("\u00")",
          R"("\u000")",
          R"("\u00G1")",
          R"("\uD800")",
          R"("\uDBFF")",
          R"("\uDC00")",
          R"("\uDFFF")",
          R"("\uD800\u0041")",
          R"("\uD800x")",
          R"("\uD800\uD800")",
          R"("\uD800\uDC00")",
          R"("\uDC00\uD800")",
          R"("a\")",
          R"("a\\")",
          R"("a\\\")",
          R"("a\\\\")",
          R"("unterminated)",
          R"("control: )" "\x01" R"(")",
          R"("backspace: )" "\x08" R"(")",
          R"("\u0020\u007e")",
          R"("\u2028\u2029")",
          R"("line1
line2")",
          std::string{"\""} + std::string(120, 'x') + "\\n" +
              std::string(64, 'y') + "\"",
          std::string{"\""} + std::string(63, 'x') + "\\uD83D\\uDE00" +
              std::string(65, 'y') + "\"",
          std::string{"\""} + std::string(128, 'x') + "\\\\" +
              std::string(128, 'y') + "\"",
          bytes({'"', 'a', 0x01, 'b', '"'}),
          bytes({'"', 'a', 0x1F, 'b', '"'}),
          bytes({'{', '"', 'k', '"', ':', '"', 'v', '"', ',', '"',
                 'e', '"', ':', '"', '\\', 'q', '"', '}'}),
          bytes({'{', '"', 'k', '"', ':', '"', '\\', 'u', 'D', '8', '0', '0',
                 '"', '}'}),
          bytes({'{', '"', 'e', 's', 'c', '\\', 'u', '0', '0', '6', '1',
                 '"', ':', '1', '}'}),
          bytes({'[', '"', 'a', '\\', 'u', '0', '0', '4', '1', '"', ',',
                 '"', 'b', '\\', 'q', '"', ']'}),
      };
      parse_options strict;
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const std::string& input : corpus) {
        expect_lazy_parity(input, strict);
        expect_lazy_parity(input, lenient);
        const auto canonical = reflect::json::scanner::build(input, strict);
        auto scanned = lazy_document::scan(input, strict);
        if (canonical) {
          check(scanned.has_value(), "valid escape scan succeeds");
          if (scanned) {
            check(scanned->validate().has_value(),
                  "valid escape validate succeeds");
            expect_events_equal(drain(*scanned), reference_events(*canonical),
                                input);
          }
        } else if (scanned) {
          auto failed = scanned->validate();
          check(!failed.has_value(), "invalid escape validate fails");
          if (!failed) {
            expect_same_error(failed.error(), canonical.error(), input);
          }
        }
      }
      const std::string boundary =
          "{\"k\":\"" + std::string(250, 'a') + "\\uD800" +
          std::string(250, 'b') + "\"}";
      auto boundary_canonical = reflect::json::scanner::build(boundary);
      auto boundary_scan = lazy_document::scan(boundary);
      check(!boundary_canonical.has_value(),
            "boundary surrogate canonical fails");
      check(boundary_scan.has_value(), "boundary surrogate lazy scan defers");
      if (boundary_scan) {
        check(boundary_scan->stage1_only(), "boundary uses stage1");
        auto boundary_error = boundary_scan->validate();
        check(!boundary_error.has_value(), "boundary validate fails");
        if (!boundary_error && !boundary_canonical) {
          expect_same_error(boundary_error.error(),
                            boundary_canonical.error(), boundary);
        }
      }
    }};

// @test lazy_scan.utf8_long_string_blocks
[[maybe_unused]] static const registrar test_lazy_scan_utf8_blocks{
    "lazy_scan.utf8_long_string_blocks", [] {
      const std::size_t offsets[] = {0,   1,   7,   8,    9,    31,  32,
                                     62,  63,  64,  65,   95,   96,  127,
                                     128, 129, 255, 256,  257,  511, 512};
      const std::vector<std::string> bad_sequences{
          bytes({0xFF}),
          bytes({0xC3}),
          bytes({0xC3, 0x28}),
          bytes({0xE2, 0x82}),
          bytes({0xE2, 0x28, 0xA1}),
          bytes({0xED, 0xA0, 0x80}),
          bytes({0xF4, 0x90, 0x80, 0x80}),
          bytes({0xC0, 0xAF}),
      };
      parse_options strict;
      parse_options lenient;
      lenient.validate_utf8 = false;
      for (const std::size_t offset : offsets) {
        for (const std::string& bad : bad_sequences) {
          std::string input{"\""};
          input.append(offset, 'a');
          input += bad;
          input.append(64, 'b');
          input += "\"";
          expect_lazy_parity(input, strict);
          expect_lazy_parity(input, lenient);
          auto canonical = reflect::json::scanner::build(input, strict);
          check(!canonical.has_value(), "bad sequence canonical fails");
          auto scanned = lazy_document::scan(input, strict);
          if (!scanned) {
            fail("invalid utf8 lazy scan should defer");
          }
          check(scanned->stage1_only(), "bad sequence stays stage1");
          auto error_result = scanned->validate();
          check(!error_result.has_value(), "bad sequence validate fails");
          if (!error_result && !canonical) {
            expect_same_error(error_result.error(), canonical.error(), input);
          }
          auto walker = scanned->walk();
          event item{};
          bool saw_error = false;
          for (;;) {
            const cursor_status status = walker.next(item);
            if (status == cursor_status::error) {
              saw_error = true;
              break;
            }
            if (status == cursor_status::end) {
              break;
            }
          }
          check(saw_error, "bad sequence cursor error");
          if (!canonical) {
            expect_same_error(walker.error(), canonical.error(), input);
          }
          check(walker.fell_back(), "bad sequence fallback");
        }
        std::string valid{"\""};
        valid.append(offset, 'a');
        valid += bytes({0xE2, 0x82, 0xAC});
        valid.append(32, 'c');
        valid += bytes({0xF0, 0x9F, 0x98, 0x80});
        valid.push_back('"');
        expect_lazy_parity(valid, strict);
        expect_lazy_parity(valid, lenient);
        auto valid_scan = lazy_document::scan(valid, strict);
        check(valid_scan.has_value(), "valid utf8 scan succeeds");
        if (valid_scan) {
          check(valid_scan->validate().has_value(),
                "valid utf8 validate succeeds");
          check(valid_scan->stage1_only(), "valid utf8 stage1");
          const auto events = drain(*valid_scan);
          check_eq(events.size(), std::size_t{1});
          if (!events.empty()) {
            check_eq(events[0].kind,
                     reflect::json::scanner::token_kind::string);
            check_eq(events[0].begin, std::uint32_t{0});
            check_eq(events[0].end,
                     static_cast<std::uint32_t>(valid.size()));
          }
        }
      }
    }};

// @test lazy_scan.options_and_view_matrix
[[maybe_unused]] static const registrar test_lazy_scan_options_view_matrix{
    "lazy_scan.options_and_view_matrix", [] {
      const std::vector<std::string> corpus{
          "null",
          "true",
          "123",
          "-0.5e+2",
          "\"plain\"",
          "\"a\\nb\\u00e9\"",
          bytes({'"', 0xFF, '"'}),
          bytes({'"', 0xC3, 0xA9, '"'}),
          "[]",
          "{}",
          "[1,2,3]",
          "{\"a\":1,\"b\":[true,null]}",
          "{\"a\":1,\"a\":2}",
          "{\"a\":1,\"\\u0061\":2}",
          bytes({'{', '"', 'k', '"', ':', '"', 0xFF, '"', '}'}),
          bytes({'{', '"', 0xFF, '"', ':', '1', '}'}),
          bytes({'{', '"', 'k', '"', ':', '"', '\\', 'q', '"', '}'}),
          "{\"a\":1,}",
          "[1,]",
          "\"\\uD800\"",
          "\"unterminated",
      };
      for (const std::size_t max_depth : {std::size_t{0}, std::size_t{1},
                                          std::size_t{512}}) {
        for (const bool allow_trailing : {false, true}) {
          for (const bool validate_utf8 : {true, false}) {
            for (const duplicate_keys duplicates :
                 {duplicate_keys::last_wins, duplicate_keys::first_wins,
                  duplicate_keys::reject}) {
              parse_options options;
              options.max_depth = max_depth;
              options.allow_trailing = allow_trailing;
              options.validate_utf8 = validate_utf8;
              options.duplicates = duplicates;
              for (const std::string& input : corpus) {
                expect_lazy_parity(input, options);
              }
            }
          }
        }
      }
      const std::string utf8_doc =
          bytes({'{', '"', 'k', '"', ':', '"', 'v', 0xFF, '"', ',',
                 '"', 'n', '"', ':', '[', '1', ',', '2', ']', '}'});
      parse_options strict;
      parse_options lenient;
      lenient.validate_utf8 = false;
      auto strict_doc = lazy_document::scan(utf8_doc, strict);
      auto lenient_doc = lazy_document::scan(utf8_doc, lenient);
      if (!strict_doc || !lenient_doc) {
        fail("utf8 view documents must scan");
      }
      check(strict_doc->stage1_only(), "strict utf8 doc stage1");
      check(lenient_doc->stage1_only(), "lenient utf8 doc stage1");
      auto strict_root = strict_doc->root();
      auto lenient_root = lenient_doc->root();
      auto strict_count = strict_root->count_elements();
      auto lenient_count = lenient_root->count_elements();
      check(!strict_count.has_value(),
            "strict view rejects invalid utf8 string");
      check(lenient_count.has_value() && *lenient_count == 2,
            "lenient view counts fields");
      if (!strict_count) {
        auto canonical = reflect::json::scanner::build(utf8_doc, strict);
        check(!canonical.has_value(), "strict canonical rejects utf8 doc");
        if (!canonical) {
          expect_same_error(strict_count.error(), canonical.error(), utf8_doc);
        }
      }
      auto strict_field = strict_root->find_field("k");
      check(!strict_field.has_value(),
            "strict field access surfaces utf8 error");
      if (!strict_field) {
        auto canonical = reflect::json::scanner::build(utf8_doc, strict);
        if (!canonical) {
          expect_same_error(strict_field.error(), canonical.error(),
                            utf8_doc);
        }
      }
      const std::string escaped_key = bytes(
          {'{', '"', 'k', '\\', 'u', '0', '0', 'e', '9', '"', ':',
           '"', '\\', 'u', 'D', '8', '3', 'D', '\\', 'u', 'D', 'E', '0', '0',
           '"', '}'});
      auto key_doc = lazy_document::scan(escaped_key, strict);
      if (!key_doc) {
        fail("escaped key document scans");
      }
      auto key_root = key_doc->root();
      auto key_view = key_root->find_field(bytes({'k', 0xC3, 0xA9}));
      if (!key_view || !key_view->has_value()) {
        fail("escaped utf8 key lookup fails");
      }
      const std::string key_value = std::string{(*key_view)->as_string()};
      check_eq(key_value, bytes({0xF0, 0x9F, 0x98, 0x80}));
      const std::string raw_key =
          bytes({'{', '"', 'k', 0xC3, 0xA9, '"', ':', '1', '}'});
      auto raw_doc = lazy_document::scan(raw_key, strict);
      if (!raw_doc) {
        fail("raw key document scans");
      }
      auto raw_root = raw_doc->root();
      auto raw_view = raw_root->find_field(bytes({'k', 0xC3, 0xA9}));
      check(raw_view.has_value() && raw_view->has_value(),
            "raw utf8 key lookup succeeds");
      if (raw_view && raw_view->has_value()) {
        check((*raw_view)->as_int64() == 1, "raw utf8 field value");
      }
      const std::string gated = bytes({'"', 0xFF, '"'});
      parse_options gated_options;
      gated_options.allow_trailing = true;
      auto gated_doc = lazy_document::scan(gated, gated_options);
      check(!gated_doc.has_value(),
            "eager-gated invalid utf8 fails at scan");
      parse_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      const std::string duplicate_doc = "{\"a\":1,\"a\":2}";
      auto reject_scan = lazy_document::scan(duplicate_doc, reject_options);
      check(!reject_scan.has_value(),
            "eager-gated duplicate rejects at scan");
    }};

// @test lazy_scan.stage1_storage_accounting
[[maybe_unused]] static const registrar test_lazy_scan_stage1_accounting{
    "lazy_scan.stage1_storage_accounting", [] {
      const std::vector<std::string> inputs{
          "null",
          "[1,2,3]",
          "{\"a\":1,\"b\":[true,false,null],\"c\":\"x\"}",
          "{\"k\":\"\\u00e9\",\"nested\":{\"q\":\"v\"}}",
          bytes({'"', 0xC3, 0xA9, '"'}),
          "[[[[[1]]]]]",
          "{\"empty\":[],\"object\":{}}",
          "[\"a\\nb\",\"c\\\\d\",\"e\\\"f\"]",
      };
      for (const std::string& input : inputs) {
        auto scanned = lazy_document::scan(input);
        if (!scanned) {
          fail("storage probe scan failed for " + quote(input));
        }
        check(scanned->stage1_only(), "storage probe stage1 only");
        check_eq(scanned->stage1_event_count(),
                 scanned->stage1_events().size());
        check_eq(scanned->stage1_close_count(),
                 scanned->stage1_closes().size());
        if (!input.empty()) {
          check(scanned->stage1_event_count() > 0,
                "nonempty input records events");
        }
        const std::size_t event_count = scanned->stage1_event_count();
        const std::size_t close_count = scanned->stage1_close_count();
        auto walker = scanned->walk();
        check(!walker.canonical_tape(),
              "stage1 cursor starts without canonical tape");
        check(!walker.fell_back(), "fresh stage1 cursor not fallen back");
        std::vector<event> events;
        for (;;) {
          event current{};
          const cursor_status status = walker.next(current);
          if (status == cursor_status::end) {
            break;
          }
          if (status == cursor_status::error) {
            fail("storage probe traversal failed");
          }
          events.push_back(current);
        }
        check_eq(walker.emitted(), events.size());
        if (event_count == 0) {
          check(events.empty(), "empty event storage drains empty");
        }
        auto second_walker = scanned->walk();
        std::vector<event> second_events;
        for (;;) {
          event item{};
          const cursor_status status = second_walker.next(item);
          if (status == cursor_status::end) {
            break;
          }
          if (status == cursor_status::error) {
            fail("second cursor traversal failed");
          }
          second_events.push_back(item);
        }
        check_eq(second_events.size(), events.size());
        for (std::size_t i = 0; i < events.size(); ++i) {
          check_eq(second_events[i].begin, events[i].begin);
          check_eq(second_events[i].end, events[i].end);
          check_eq(second_events[i].kind, events[i].kind);
          check_eq(second_events[i].is_key, events[i].is_key);
        }
        check_eq(scanned->stage1_event_count(), event_count);
        check_eq(scanned->stage1_close_count(), close_count);
      }
      const std::string valid = "{\"a\":1,\"b\":[2,3]}";
      parse_options trailing;
      trailing.allow_trailing = true;
      auto eager = lazy_document::scan(valid, trailing);
      if (!eager) {
        fail("trailing-gated scan failed");
      }
      check(!eager->stage1_only(), "trailing gate uses canonical tape");
      check_eq(eager->stage1_event_count(), std::size_t{0});
      check_eq(eager->stage1_close_count(), std::size_t{0});
      check(eager->stage1_events().empty(), "gated events empty");
      check(eager->stage1_closes().empty(), "gated closes empty");
      auto eager_walker = eager->walk();
      check(eager_walker.canonical_tape(),
            "gated cursor starts on canonical tape");
      auto eager_events = drain(*eager);
      auto canonical = reflect::json::scanner::build(valid);
      if (!canonical) {
        fail("canonical control build failed");
      }
      expect_events_equal(eager_events, reference_events(*canonical), valid);
      parse_options reject_duplicates;
      reject_duplicates.duplicates = duplicate_keys::reject;
      const std::string duplicate_doc = "{\"k\":1,\"k\":2}";
      auto rejected = lazy_document::scan(duplicate_doc, reject_duplicates);
      check(!rejected.has_value(), "reject duplicate gated scan errors");
      const std::string valid_duplicate = "{\"k\":1,\"k\":2}";
      parse_options last_wins;
      auto lazy_duplicate = lazy_document::scan(valid_duplicate, last_wins);
      if (!lazy_duplicate) {
        fail("last wins duplicate scan failed");
      }
      check(lazy_duplicate->stage1_only(), "last wins stays stage1");
      auto duplicate_events = drain(*lazy_duplicate);
      auto duplicate_canonical = reflect::json::scanner::build(valid_duplicate);
      if (!duplicate_canonical) {
        fail("duplicate canonical build failed");
      }
      expect_events_equal(duplicate_events,
                          reference_events(*duplicate_canonical),
                          valid_duplicate);
    }};

// @test lazy_scan.extended_corpus_parity
[[maybe_unused]] static const registrar test_lazy_scan_extended_corpus_parity{
    "lazy_scan.extended_corpus_parity", [] {
      const std::vector<std::string> valid_corpus{
          "null",
          "true",
          "false",
          "0",
          "-0",
          "0.0",
          "-0.0",
          "1",
          "-1",
          "1.5",
          "-1.5",
          "1e0",
          "1e+0",
          "1e-0",
          "0e10",
          "1E10",
          "1e-10",
          "1234567890123456789",
          "-9223372036854775808",
          "18446744073709551615",
          "\"\"",
          "\"a\"",
          "\"\\\"\"",
          "\"\\\\\"",
          "\"\\/\"",
          "\"\\b\\f\\n\\r\\t\"",
          "\"\\u0000\"",
          "\"\\u001f\"",
          "\"\\u007f\"",
          "\"\\u0080\"",
          "\"\\u00e9\"",
          "\"\\u20ac\"",
          "\"\\uD83D\\uDE00\"",
          "\"plain text\"",
          "\"0123456789abcdefghijklmnopqrstuvwxyz\"",
          "\"0123456789abcdefghijklmnopqrstuvwxyz0123456789abcdefghijklmnopqrstuvwxyz\"",
          "[]",
          "{}",
          "[null]",
          "[true,false]",
          "[0,1,2,3,4,5,6,7]",
          "[[[]]]",
          "[{},[]]",
          "{\"a\":1}",
          "{\"a\":null,\"b\":true,\"c\":false}",
          "{\"a\":0,\"b\":-1,\"c\":1.25,\"d\":1e5}",
          "{\"a\":[],\"b\":{},\"c\":[1,2,3]}",
          "{\"a\":{\"b\":{\"c\":{\"d\":1}}}}",
          "{\"\":1}",
          "{\" \":1}",
          "{\"a b\":1}",
          "{\"a\\tb\":1}",
          "{\"a\\nb\":1}",
          "{\"a\\\"b\":1}",
          "{\"a\\\\b\":1}",
          "{\"a\\u0000b\":1}",
          "{\"a\\u00e9b\":1}",
          "{\"a\\uD83D\\uDE00b\":1}",
          "{\"a\":1,\"a\":2}",
          "{\"a\":1,\"b\":2,\"a\":3}",
          "{\"x\":{\"y\":[1,{\"z\":\"w\"}]}}",
          "   null   ",
          "\t\r\n true \t\r\n",
          " \t\r\n [ 1 , 2 , 3 ] \n",
          " { \"a\" : [ true , false , null ] } ",
          "{\"long\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa\"}",
          "[\"a\\nb\",\"c\\td\",\"e\\\"f\",\"g\\\\h\"]",
          "{\"nested\":[[[[[{\"leaf\":42}]]]]]}",
          "{\"num\":-12.345e-67,\"exp\":9.87e+65}",
          bytes({'"', 0xC2, 0xA2, 0xE2, 0x82, 0xAC, 0xF0, 0x9F, 0x98, 0x80,
                 '"'}),
          bytes({'{', '"', 'k', 0xC3, 0xA9, '"', ':', '"', 'v', 0xE4, 0xB8,
                 0xAD, '"', '}'}),
      };
      const std::vector<std::string> invalid_corpus{
          "",
          " ",
          "\t\r\n",
          "[",
          "]",
          "{",
          "}",
          "[1",
          "{\"a\":1",
          "{\"a\"",
          "{\"a\":",
          "{\"a\":1,",
          "[1,",
          "[1,]",
          "{\"a\":1,}",
          "[1 2]",
          "[1;2]",
          "{\"a\" 1}",
          "{\"a\":1 \"b\":2}",
          "{\"a\":1,,\"b\":2}",
          "nul",
          "nulll",
          "tru",
          "truee",
          "fals",
          "falsee",
          "00",
          "01",
          "-",
          "- 1",
          "+1",
          ".1",
          "1.",
          "1e",
          "1e+",
          "1e-",
          "1e++1",
          "0x10",
          "\"",
          "\"abc",
          "\"a\\q\"",
          "\"a\\u12\"",
          "\"\\uD800\"",
          "\"\\uDC00\"",
          "\"\\uD800\\uD800\"",
          "\"\\uD83D\\u0041\"",
          bytes({'"', 0xFF, '"'}),
          bytes({'"', 0xC3, '"'}),
          bytes({'"', 0xE2, 0x82, '"'}),
          bytes({'"', 0xF0, 0x9F, 0x98, '"'}),
          bytes({'"', 'a', '\n', 'b', '"'}),
          bytes({'"', 'a', '\t', 'b', '"'}),
          "1 2",
          "null x",
          "[] []",
          "[1] extra",
          "{\"a\":1}{\"b\":2}",
          "[1,2,3,4,5,6,7,8,9,]",
          "{\"a\":[1,{\"b\":]}}",
          "{\"a\":{\"b\":{\"c\":}}}",
          bytes({0xC3, 0xA9}),
          "\x01",
      };
      std::vector<parse_options> matrix;
      for (const std::uint32_t depth : {0U, 1U, 2U, 8U, 64U}) {
        for (const bool trailing : {false, true}) {
          for (const bool utf8 : {false, true}) {
            for (const duplicate_keys duplicates :
                 {duplicate_keys::last_wins, duplicate_keys::first_wins,
                  duplicate_keys::reject}) {
              parse_options options;
              options.max_depth = depth;
              options.allow_trailing = trailing;
              options.validate_utf8 = utf8;
              options.duplicates = duplicates;
              matrix.push_back(options);
            }
          }
        }
      }
      for (const parse_options& options : matrix) {
        for (const std::string& input : valid_corpus) {
          expect_lazy_parity(input, options);
        }
        for (const std::string& input : invalid_corpus) {
          expect_lazy_parity(input, options);
        }
      }
    }};

struct json_body_holder {
  std::string json;
  explicit json_body_holder(std::string_view body) {
    json.reserve(body.size() * 2U + 2U);
    json.push_back('"');
    for (const char raw : body) {
      const unsigned char ch = static_cast<unsigned char>(raw);
      switch (ch) {
        case '"':
          json += "\\\"";
          break;
        case '\\':
          json += "\\\\";
          break;
        case '\n':
          json += "\\n";
          break;
        case '\t':
          json += "\\t";
          break;
        case 0x01U:
          json += "\\u0001";
          break;
        default:
          if (ch < 0x20U) {
            static constexpr char digits[] = "0123456789abcdef";
            json += "\\u00";
            json.push_back(digits[(ch >> 4U) & 0x0FU]);
            json.push_back(digits[ch & 0x0FU]);
          } else {
            json.push_back(raw);
          }
          break;
      }
    }
    json.push_back('"');
  }
};

// @test lazy_scan.large_string_escape_blocks
[[maybe_unused]] static const registrar test_lazy_scan_large_escape_blocks{
    "lazy_scan.large_string_escape_blocks", [] {
      const std::size_t lengths[] = {
          0U, 1U, 7U, 8U, 9U, 15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U,
          65U, 127U, 128U, 129U, 255U, 256U, 257U, 511U, 512U, 513U,
      };
      for (const std::size_t length : lengths) {
        for (const std::size_t escape_step : {std::size_t{0},
                                              std::size_t{17},
                                              std::size_t{63}}) {
          std::string body;
          body.reserve(length);
          for (std::size_t i = 0; i < length; ++i) {
            char ch = 'a';
            if (escape_step != 0U && i % escape_step == 0U) {
              switch ((i / escape_step) % 6U) {
                case 0:
                  ch = '"';
                  break;
                case 1:
                  ch = '\\';
                  break;
                case 2:
                  ch = '\n';
                  break;
                case 3:
                  ch = '\t';
                  break;
                case 4:
                  ch = '\x01';
                  break;
                default:
                  ch = '/';
                  break;
              }
            }
            body.push_back(ch);
          }
          const json_body_holder holder{body};
          expect_lazy_parity(holder.json, parse_options{});
          parse_options lenient;
          lenient.validate_utf8 = false;
          expect_lazy_parity(holder.json, lenient);
          auto scanned = lazy_document::scan(holder.json);
          if (!scanned) {
            fail("large string scan failed");
          }
          auto root = scanned->root();
          if (!root || !root->is_string()) {
            fail("large string root mismatch");
          }
          check_eq(root->as_string(), body);
          check(scanned->validate().has_value(), "large string validate");
        }
      }
    }};

// @test lazy_scan.view_extended_cache_replay
[[maybe_unused]] static const registrar test_lazy_scan_view_extended_cache_replay{
    "lazy_scan.view_extended_cache_replay", [] {
      using reflect::json::lazy::view;
      const std::string multiple =
          "{\"a\":{\"x\":1,\"y\":[10,11]},\"b\":{\"x\":2,\"y\":[20,21]},"
          "\"c\":{\"x\":3,\"y\":[30,31]},\"d\":{\"x\":4,\"y\":[40,41]},"
          "\"e\":{\"x\":5,\"y\":[50,51]},\"f\":{\"x\":6,\"y\":[60,61]},"
          "\"g\":[1,2,3,4,5,6,7,8],\"h\":{\"nested\":{\"deep\":\"value\"}}}";
      auto lazy = lazy_document::scan(multiple);
      if (!lazy) {
        fail("extended cache scan failed");
      }
      auto root = lazy->root();
      if (!root || !root->is_object()) {
        fail("extended cache root failed");
      }
      auto count_result = root->count_elements();
      if (!count_result) {
        fail("extended cache count failed");
        return;
      }
      check_eq(*count_result, std::size_t{8});
      const std::vector<std::string> keys{"a", "b", "c", "d",
                                          "e", "f", "g", "h"};
      for (const std::string& key : keys) {
        auto found = root->find_field(key);
        if (!found || !found->has_value()) {
          fail("extended cache lookup failed for " + key);
          continue;
        }
        if (key != "g" && key != "h") {
          auto x = (*found)->find_field("x");
          if (!x || !x->has_value()) {
            fail("extended cache nested lookup failed for " + key);
            continue;
          }
          const std::int64_t expected =
              static_cast<std::int64_t>(key[0] - 'a' + 1);
          check_eq((*x)->as_int64(), expected);
          auto y = (*found)->find_field("y");
          if (!y || !y->has_value()) {
            fail("extended cache nested array failed for " + key);
            continue;
          }
          auto nested_count_result = (*y)->count_elements();
          if (!nested_count_result ||
              *nested_count_result != std::size_t{2}) {
            fail("extended cache nested array count failed for " + key);
          }
          for (std::size_t i = 0; i < 2; ++i) {
            auto item = (*y)->at_index(i);
            if (!item || !item->has_value()) {
              fail("extended cache nested index failed for " + key);
              continue;
            }
            const std::int64_t base =
                static_cast<std::int64_t>((key[0] - 'a' + 1) * 10);
            check_eq((*item)->as_int64(),
                     base + static_cast<std::int64_t>(i));
          }
        }
      }
      auto g = root->find_field("g");
      if (!g || !g->has_value()) {
        fail("extended cache array lookup failed");
      } else {
        for (std::size_t target : {std::size_t{7}, std::size_t{0},
                                   std::size_t{4}, std::size_t{7},
                                   std::size_t{2}}) {
          auto item = (*g)->at_index(target);
          if (!item || !item->has_value() ||
              (*item)->as_int64() != static_cast<std::int64_t>(target + 1)) {
            fail("extended cache array index mismatch");
          }
        }
        auto missing = (*g)->at_index(8);
        if (!missing || missing->has_value()) {
          fail("extended cache array out of range mismatch");
        }
      }
      auto h = root->find_field("h");
      if (!h || !h->has_value()) {
        fail("extended cache deep lookup failed");
      } else {
        auto nested = (*h)->find_field("nested");
        if (!nested || !nested->has_value()) {
          fail("extended cache deep nested lookup failed");
        } else {
          auto deep = (*nested)->find_field("deep");
          if (!deep || !deep->has_value() ||
              (*deep)->as_string() != "value") {
            fail("extended cache deep value mismatch");
          }
        }
      }
      view copied = *root;
      view moved = std::move(copied);
      auto copied_count = moved.count_elements();
      if (!copied_count || *copied_count != 8) {
        fail("moved view count mismatch");
      }
      std::size_t members = 0;
      auto iterated = moved.for_each_member(
          [&](std::string_view key, view item) {
            ++members;
            if (!item.valid()) {
              fail("extended cache callback invalid view");
            }
            if (key.empty()) {
              fail("extended cache callback empty key");
            }
          });
      if (!iterated || members != 8) {
        fail("extended cache iteration mismatch");
      }

      const std::string malformed =
          "{\"a\":{\"x\":1},\"b\":[1,2,3],\"c\":{\"y\":2},\"d\":}";
      auto canonical = reflect::json::scanner::build(malformed);
      check(!canonical.has_value(), "extended malformed canonical rejects");
      parse_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      auto malformed_doc = lazy_document::scan(malformed, first_options);
      if (!malformed_doc) {
        fail("extended malformed scan failed");
      }
      auto malformed_root = malformed_doc->root();
      if (!malformed_root) {
        fail("extended malformed root failed");
      }
      auto a = malformed_root->find_field("a");
      if (!a || !a->has_value()) {
        fail("extended malformed prefix lookup failed");
      }
      auto b = malformed_root->find_field("b");
      if (!b || !b->has_value()) {
        fail("extended malformed array prefix failed");
      } else {
        auto item = (*b)->at_index(2);
        if (!item || !item->has_value() || (*item)->as_int64() != 3) {
          fail("extended malformed array index failed");
        }
      }
      auto d = malformed_root->find_field("d");
      if (d) {
        fail("extended malformed lookup must error");
      }
      if (!canonical) {
        expect_same_error(d.error(), canonical.error(), malformed);
      }
      auto d_again = malformed_root->find_field("d");
      if (d_again) {
        fail("extended malformed lookup replay must error");
      }
      if (!canonical) {
        expect_same_error(d_again.error(), canonical.error(), malformed);
      }
      auto a_again = malformed_root->find_field("a");
      if (!a_again || !a_again->has_value()) {
        fail("extended malformed cached prefix lost");
      }
      auto true_root = reflect::json::lazy::view{};
      check(!true_root.valid(), "default view must be invalid");
      check(true_root.source().empty(), "default view source empty");
      check(true_root.kind() == reflect::json::scanner::token_kind::null_value,
            "default view kind null");
    }};

// @test lazy_scan.default_and_moved_cursor
[[maybe_unused]] static const registrar
    test_lazy_scan_default_and_moved_cursor{
        "lazy_scan.default_and_moved_cursor", [] {
          using reflect::json::lazy::cursor;
          cursor detached;
          event item{};
          check(detached.next(item) == cursor_status::end,
                "default cursor next must end");
          check(detached.next(item) == cursor_status::end,
                "default cursor repeated next must end");
          check(!detached.has_error(), "default cursor has no error");
          check_eq(detached.emitted(), std::size_t{0});
          check(!detached.canonical_tape(),
                "default cursor must not use a tape");
          check(!detached.fell_back(),
                "default cursor must not report fallback");

          std::string input(9, '[');
          input += '0';
          input.append(9, ']');
          auto doc = lazy_document::scan(input);
          if (!doc) {
            fail("deep cursor scan failed");
          }
          check(doc->stage1_only(), "deep input must stay stage1");
          cursor walker{*doc};
          for (int i = 0; i < 9; ++i) {
            check(walker.next(item) == cursor_status::event,
                  "deep opening event missing");
            check(!item.container_end && item.kind == token_kind::array,
                  "deep opening event mismatch");
          }
          cursor moved{std::move(walker)};
          check(walker.next(item) == cursor_status::end,
                "moved-from deep cursor next must end");
          check(walker.next(item) == cursor_status::end,
                "moved-from deep cursor repeated next must end");
          check(!walker.has_error(), "moved-from cursor has no error");
          check_eq(walker.emitted(), std::size_t{0});
          check(moved.next(item) == cursor_status::event,
                "moved deep cursor scalar missing");
          check(item.kind == token_kind::number, "deep scalar kind mismatch");
          check_eq(item.begin, std::uint32_t{9});
          for (int i = 0; i < 9; ++i) {
            check(moved.next(item) == cursor_status::event,
                  "deep closing event missing");
            check(item.container_end && item.kind == token_kind::array,
                  "deep closing event mismatch");
          }
          check(moved.next(item) == cursor_status::end,
                "moved deep cursor must end");
          check_eq(moved.emitted(), std::size_t{19});

          cursor source{*doc};
          check(source.next(item) == cursor_status::event,
                "move-assign source first event");
          cursor target;
          target = std::move(source);
          check(source.next(item) == cursor_status::end,
                "move-assigned-from cursor next must end");
          check(!source.has_error(), "move-assigned-from has no error");
          check(source.emitted() == std::size_t{0},
                "move-assigned-from emitted reset");
          check(target.next(item) == cursor_status::event,
                "move assignment destination must continue");
          check_eq(target.emitted(), std::size_t{2});
        }};

// @test lazy_scan.callback_exception_propagation
[[maybe_unused]] static const registrar
    test_lazy_scan_callback_exception_propagation{
        "lazy_scan.callback_exception_propagation", [] {
          using reflect::json::lazy::view;
          const std::string_view object_input = R"({"a":1,"b":2})";
          for (const bool cached : {true, false}) {
            auto doc = lazy_document::scan(object_input);
            if (!doc) {
              fail("callback object scan failed");
            }
            auto root = doc->root();
            if (!root) {
              fail("callback object root failed");
            }
            if (cached) {
              auto count = root->count_elements();
              if (!count || *count != std::size_t{2}) {
                fail("callback object cache setup failed");
              }
            }
            std::vector<std::string> seen;
            bool threw = false;
            bool propagated = false;
            try {
              auto result = root->for_each_member(
                  [&](std::string_view key, view) {
                    seen.emplace_back(key);
                    if (!threw) {
                      threw = true;
                      throw std::bad_alloc{};
                    }
                  });
              if (result) {
                fail("callback bad_alloc must not report success");
              }
            } catch (const std::bad_alloc&) {
              propagated = true;
            }
            if (!propagated) {
              fail("callback bad_alloc must propagate for object");
            }
            check_eq(seen.size(), std::size_t{1});
            if (!seen.empty()) {
              check_eq(seen.front(), std::string{"a"});
            }
            check(cached || root->valid(), "callback object view state");
          }

          const std::string_view array_input = "[1,2,3]";
          for (const bool cached : {true, false}) {
            auto doc = lazy_document::scan(array_input);
            if (!doc) {
              fail("callback array scan failed");
            }
            auto root = doc->root();
            if (!root) {
              fail("callback array root failed");
            }
            if (cached) {
              auto count = root->count_elements();
              if (!count || *count != std::size_t{3}) {
                fail("callback array cache setup failed");
              }
            }
            std::vector<std::int64_t> seen;
            bool threw = false;
            bool propagated = false;
            try {
              auto result = root->for_each_element([&](view item) {
                seen.push_back(item.as_int64());
                if (!threw) {
                  threw = true;
                  throw std::bad_alloc{};
                }
              });
              if (result) {
                fail("callback element bad_alloc must not report success");
              }
            } catch (const std::bad_alloc&) {
              propagated = true;
            }
            if (!propagated) {
              fail("callback bad_alloc must propagate for array");
            }
            check_eq(seen.size(), std::size_t{1});
            if (!seen.empty()) {
              check_eq(seen.front(), std::int64_t{1});
            }
          }
        }};
