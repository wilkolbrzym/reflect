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
