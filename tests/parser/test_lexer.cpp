#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <source_location>
#include <string>
#include <string_view>
#include <vector>

import reflect.engine;
import reflect.json.lexer;
import reflect.simd;
import reflect.test.harness;

using reflect::engine::error;
using reflect::json::lexer::cursor;
using reflect::json::lexer::token_kind;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::describe;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string bytes(std::initializer_list<unsigned char> values) {
  std::string result;
  for (const unsigned char byte : values) {
    result.push_back(static_cast<char>(byte));
  }
  return result;
}

std::string quoted_bytes(std::initializer_list<unsigned char> content,
                         bool closing_quote = true) {
  std::string result;
  result.push_back('"');
  for (const unsigned char byte : content) {
    result.push_back(static_cast<char>(byte));
  }
  if (closing_quote) {
    result.push_back('"');
  }
  return result;
}

void expect_string_ok(std::string_view input, std::string expected_output,
                      std::size_t expected_pos, std::size_t start_pos = 0,
                      std::string initial_output = "",
                      std::source_location location =
                          std::source_location::current()) {
  cursor state{input, start_pos};
  std::string output = std::move(initial_output);
  error failure;
  if (!state.scan_string(output, failure)) {
    fail("expected scan_string to succeed for " + quote(input) +
             " but failed with " + describe(failure),
         location);
  }
  check_eq(output, expected_output, location);
  check_eq(state.pos, expected_pos, location);
}

void expect_string_failure(std::string_view input,
                           std::size_t expected_offset,
                           std::string_view expected_message,
                           std::size_t start_pos = 0,
                           std::string initial_output = "",
                           std::source_location location =
                               std::source_location::current()) {
  cursor state{input, start_pos};
  std::string output = std::move(initial_output);
  const std::string original_output = output;
  error failure;
  if (state.scan_string(output, failure)) {
    fail("expected scan_string to fail for " + quote(input), location);
  }
  check_eq(failure.offset, expected_offset, location);
  check_eq(std::string_view{failure.message}, expected_message, location);
  check_eq(output, original_output, location);
  check_eq(state.pos, start_pos, location);
}

void expect_number_ok(std::string_view input, std::string_view expected_raw,
                      std::size_t expected_pos, std::size_t start_pos = 0,
                      std::source_location location =
                          std::source_location::current()) {
  cursor state{input, start_pos};
  std::string_view raw{"sentinel"};
  error failure;
  if (!state.scan_number(raw, failure)) {
    fail("expected scan_number to succeed for " + quote(input) +
             " but failed with " + describe(failure),
         location);
  }
  check_eq(raw, expected_raw, location);
  check_eq(state.pos, expected_pos, location);
}

void expect_number_failure(std::string_view input,
                           std::size_t expected_offset,
                           std::string_view expected_message,
                           std::size_t start_pos = 0,
                           std::source_location location =
                               std::source_location::current()) {
  cursor state{input, start_pos};
  std::string_view raw{"sentinel"};
  error failure;
  if (state.scan_number(raw, failure)) {
    fail("expected scan_number to fail for " + quote(input), location);
  }
  check_eq(failure.offset, expected_offset, location);
  check_eq(std::string_view{failure.message}, expected_message, location);
  check_eq(raw, std::string_view{"sentinel"}, location);
  check_eq(state.pos, start_pos, location);
}

// @test lexer.cursor.default_state
[[maybe_unused]] static const registrar test_lexer_cursor_default_state{
    "lexer.cursor.default_state", [] {
      const cursor state{};
      check(state.input.empty(), "default input empty");
      check_eq(state.pos, std::size_t{0});
      check(state.eof(), "default cursor at eof");
      check_eq(state.peek(), '\0');
    }};

// @test lexer.cursor.eof_empty
[[maybe_unused]] static const registrar test_lexer_cursor_eof_empty{
    "lexer.cursor.eof_empty", [] {
      const cursor state{"", 0};
      check(state.eof(), "empty input is eof");
      check_eq(state.peek(), '\0');
    }};

// @test lexer.cursor.eof_mid
[[maybe_unused]] static const registrar test_lexer_cursor_eof_mid{
    "lexer.cursor.eof_mid", [] {
      const cursor state{"abc", 1};
      check(!state.eof(), "middle is not eof");
      check_eq(state.peek(), 'b');
    }};

// @test lexer.cursor.eof_at_end
[[maybe_unused]] static const registrar test_lexer_cursor_eof_at_end{
    "lexer.cursor.eof_at_end", [] {
      const cursor state{"abc", 3};
      check(state.eof(), "pos == size is eof");
      check_eq(state.peek(), '\0');
    }};

// @test lexer.cursor.eof_beyond_end
[[maybe_unused]] static const registrar test_lexer_cursor_eof_beyond_end{
    "lexer.cursor.eof_beyond_end", [] {
      const cursor state{"abc", 9};
      check(state.eof(), "pos > size is eof");
      check_eq(state.peek(), '\0');
    }};

// @test lexer.cursor.peek_at_positions
[[maybe_unused]] static const registrar test_lexer_cursor_peek_at_positions{
    "lexer.cursor.peek_at_positions", [] {
      const std::string_view input{"hello"};
      for (std::size_t index = 0; index < input.size(); ++index) {
        const cursor state{input, index};
        check_eq(state.peek(), input[index]);
      }
    }};

// @test lexer.whitespace.skip_empty
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_empty{
    "lexer.whitespace.skip_empty", [] {
      cursor state{"", 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{0});
      check(state.eof(), "still eof");
    }};

// @test lexer.whitespace.skip_all_four
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_all_four{
    "lexer.whitespace.skip_all_four", [] {
      for (const char whitespace : std::string_view{" \t\n\r"}) {
        cursor state{std::string_view{&whitespace, 1}, 0};
        state.skip_whitespace();
        check_eq(state.pos, std::size_t{1});
        check(state.eof(), "single whitespace consumed");
      }
    }};

// @test lexer.whitespace.skip_mixed_sequence
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_mixed_sequence{
    "lexer.whitespace.skip_mixed_sequence", [] {
      cursor state{std::string_view{" \t\r\n \t xyz"}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{7});
      check_eq(state.peek(), 'x');
    }};

// @test lexer.whitespace.skip_stops_at_text
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_stops_at_text{
    "lexer.whitespace.skip_stops_at_text", [] {
      cursor state{std::string_view{"  abc"}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{2});
      check_eq(state.peek(), 'a');
    }};

// @test lexer.whitespace.skip_from_middle
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_from_middle{
    "lexer.whitespace.skip_from_middle", [] {
      cursor state{std::string_view{"abc   def"}, 3};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{6});
      check_eq(state.peek(), 'd');
    }};

// @test lexer.whitespace.skip_at_end_no_change
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_at_end_no_change{
    "lexer.whitespace.skip_at_end_no_change", [] {
      cursor state{std::string_view{"abc"}, 3};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{3});
    }};

// @test lexer.whitespace.skip_only_whitespace_reaches_eof
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_only_whitespace_reaches_eof{
    "lexer.whitespace.skip_only_whitespace_reaches_eof", [] {
      cursor state{std::string_view{"\n\r\t "}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{4});
      check(state.eof(), "whitespace-only input at eof");
    }};

// @test lexer.whitespace.skip_idempotent
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_idempotent{
    "lexer.whitespace.skip_idempotent", [] {
      cursor state{std::string_view{"  abc"}, 0};
      state.skip_whitespace();
      const std::size_t first = state.pos;
      state.skip_whitespace();
      check_eq(state.pos, first);
    }};

// @test lexer.whitespace.skip_rejects_vertical_tab
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_rejects_vertical_tab{
    "lexer.whitespace.skip_rejects_vertical_tab", [] {
      cursor state{std::string_view{"\vabc"}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{0});
      check_eq(state.peek(), '\v');
    }};

// @test lexer.whitespace.skip_rejects_form_feed
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_rejects_form_feed{
    "lexer.whitespace.skip_rejects_form_feed", [] {
      cursor state{std::string_view{"\fabc"}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{0});
      check_eq(state.peek(), '\f');
    }};

// @test lexer.whitespace.skip_rejects_nul
[[maybe_unused]] static const registrar test_lexer_whitespace_skip_rejects_nul{
    "lexer.whitespace.skip_rejects_nul", [] {
      const std::string input{"\0abc", 4};
      cursor state{input, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{0});
    }};

// @test lexer.literal.exact_match_advances
[[maybe_unused]] static const registrar test_lexer_literal_exact_match_advances{
    "lexer.literal.exact_match_advances", [] {
      cursor state{std::string_view{"true"}, 0};
      check(state.consume_literal("true"), "literal consumed");
      check_eq(state.pos, std::size_t{4});
      check(state.eof(), "at eof after literal");
    }};

// @test lexer.literal.match_at_offset
[[maybe_unused]] static const registrar test_lexer_literal_match_at_offset{
    "lexer.literal.match_at_offset", [] {
      cursor state{std::string_view{"xxfalse"}, 2};
      check(state.consume_literal("false"), "literal consumed from offset");
      check_eq(state.pos, std::size_t{7});
    }};

// @test lexer.literal.partial_prefix_no_advance
[[maybe_unused]] static const registrar test_lexer_literal_partial_prefix_no_advance{
    "lexer.literal.partial_prefix_no_advance", [] {
      cursor state{std::string_view{"truX"}, 0};
      check(!state.consume_literal("true"), "mismatch fails");
      check_eq(state.pos, std::size_t{0});
    }};

// @test lexer.literal.prefix_too_short_no_advance
[[maybe_unused]] static const registrar test_lexer_literal_prefix_too_short_no_advance{
    "lexer.literal.prefix_too_short_no_advance", [] {
      cursor state{std::string_view{"tru"}, 0};
      check(!state.consume_literal("true"), "short input fails");
      check_eq(state.pos, std::size_t{0});
    }};

// @test lexer.literal.empty_literal_succeeds
[[maybe_unused]] static const registrar test_lexer_literal_empty_literal_succeeds{
    "lexer.literal.empty_literal_succeeds", [] {
      cursor state{std::string_view{"abc"}, 1};
      check(state.consume_literal(""), "empty literal matches");
      check_eq(state.pos, std::size_t{1});
    }};

// @test lexer.literal.empty_literal_beyond_end_fails
[[maybe_unused]] static const registrar test_lexer_literal_empty_literal_beyond_end_fails{
    "lexer.literal.empty_literal_beyond_end_fails", [] {
      cursor state{std::string_view{"abc"}, 5};
      check(!state.consume_literal(""), "empty literal beyond end fails");
      check_eq(state.pos, std::size_t{5});
    }};

// @test lexer.literal.extra_input_left_untouched
[[maybe_unused]] static const registrar test_lexer_literal_extra_input_left_untouched{
    "lexer.literal.extra_input_left_untouched", [] {
      cursor state{std::string_view{"trueish"}, 0};
      check(state.consume_literal("true"), "prefix literal consumed");
      check_eq(state.pos, std::size_t{4});
      check_eq(state.peek(), 'i');
    }};

// @test lexer.literal.multiple_consumes
[[maybe_unused]] static const registrar test_lexer_literal_multiple_consumes{
    "lexer.literal.multiple_consumes", [] {
      cursor state{std::string_view{"false true"}, 0};
      check(state.consume_literal("false"), "first literal");
      check_eq(state.pos, std::size_t{5});
      state.skip_whitespace();
      check(state.consume_literal("true"), "second literal");
      check_eq(state.pos, std::size_t{10});
      check(state.eof(), "both consumed");
    }};

// @test lexer.literal.no_match_at_nonzero_pos
[[maybe_unused]] static const registrar test_lexer_literal_no_match_at_nonzero_pos{
    "lexer.literal.no_match_at_nonzero_pos", [] {
      cursor state{std::string_view{"truefalse"}, 4};
      check(!state.consume_literal("true"), "true does not match at offset 4");
      check_eq(state.pos, std::size_t{4});
      cursor second{std::string_view{"truefalse"}, 4};
      check(second.consume_literal("false"), "false matches at offset 4");
      check_eq(second.pos, std::size_t{9});
    }};

// @test lexer.string.basic_ascii
[[maybe_unused]] static const registrar test_lexer_string_basic_ascii{
    "lexer.string.basic_ascii", [] {
      expect_string_ok(std::string_view{"\"hello\""}, "hello", 7);
    }};

// @test lexer.string.empty
[[maybe_unused]] static const registrar test_lexer_string_empty{
    "lexer.string.empty", [] {
      expect_string_ok(std::string_view{"\"\""}, "", 2);
    }};

// @test lexer.string.keeps_existing_output_prefix
[[maybe_unused]] static const registrar test_lexer_string_keeps_existing_output_prefix{
    "lexer.string.keeps_existing_output_prefix", [] {
      expect_string_ok(std::string_view{"\"world\""}, "prefixworld", 7, 0,
                       "prefix");
    }};

// @test lexer.string.advances_past_closing_quote
[[maybe_unused]] static const registrar test_lexer_string_advances_past_closing_quote{
    "lexer.string.advances_past_closing_quote", [] {
      cursor state{std::string_view{"\"a\" tail"}, 0};
      std::string output;
      error failure;
      check(state.scan_string(output, failure), "scan succeeds");
      check_eq(state.pos, std::size_t{3});
      check_eq(state.peek(), ' ');
      check(state.consume_literal(" tail"), "remainder readable");
    }};

// @test lexer.string.starts_at_nonzero_position
[[maybe_unused]] static const registrar test_lexer_string_starts_at_nonzero_position{
    "lexer.string.starts_at_nonzero_position", [] {
      expect_string_ok(std::string_view{"xx\"abc\"yy"}, "abc", 7, 2);
    }};

// @test lexer.string.ascii_punctuation
[[maybe_unused]] static const registrar test_lexer_string_ascii_punctuation{
    "lexer.string.ascii_punctuation", [] {
      expect_string_ok(std::string_view{"\"!@#$%^&*()_+-=[]{}|;:',.<>?/~`\""},
                       "!@#$%^&*()_+-=[]{}|;:',.<>?/~`", 32);
    }};

// @test lexer.string.escaped_quote
[[maybe_unused]] static const registrar test_lexer_string_escaped_quote{
    "lexer.string.escaped_quote", [] {
      expect_string_ok(std::string_view{R"json("a\"b")json"}, "a\"b", 6);
    }};

// @test lexer.string.escaped_backslash
[[maybe_unused]] static const registrar test_lexer_string_escaped_backslash{
    "lexer.string.escaped_backslash", [] {
      expect_string_ok(std::string_view{R"json("a\\b")json"}, "a\\b", 6);
    }};

// @test lexer.string.escaped_slash
[[maybe_unused]] static const registrar test_lexer_string_escaped_slash{
    "lexer.string.escaped_slash", [] {
      expect_string_ok(std::string_view{R"json("a\/b")json"}, "a/b", 6);
    }};

// @test lexer.string.escaped_backspace
[[maybe_unused]] static const registrar test_lexer_string_escaped_backspace{
    "lexer.string.escaped_backspace", [] {
      expect_string_ok(std::string_view{R"json("a\bb")json"}, "a\bb", 6);
    }};

// @test lexer.string.escaped_form_feed
[[maybe_unused]] static const registrar test_lexer_string_escaped_form_feed{
    "lexer.string.escaped_form_feed", [] {
      expect_string_ok(std::string_view{R"json("a\fb")json"}, "a\fb", 6);
    }};

// @test lexer.string.escaped_newline
[[maybe_unused]] static const registrar test_lexer_string_escaped_newline{
    "lexer.string.escaped_newline", [] {
      expect_string_ok(std::string_view{R"json("a\nb")json"}, "a\nb", 6);
    }};

// @test lexer.string.escaped_carriage_return
[[maybe_unused]] static const registrar test_lexer_string_escaped_carriage_return{
    "lexer.string.escaped_carriage_return", [] {
      expect_string_ok(std::string_view{R"json("a\rb")json"}, "a\rb", 6);
    }};

// @test lexer.string.escaped_tab
[[maybe_unused]] static const registrar test_lexer_string_escaped_tab{
    "lexer.string.escaped_tab", [] {
      expect_string_ok(std::string_view{R"json("a\tb")json"}, "a\tb", 6);
    }};

// @test lexer.string.all_simple_escapes_combined
[[maybe_unused]] static const registrar test_lexer_string_all_simple_escapes_combined{
    "lexer.string.all_simple_escapes_combined", [] {
      const std::string_view input{R"json("\"\\\/\b\f\n\r\t")json"};
      const std::string expected = "\"\\/\b\f\n\r\t";
      expect_string_ok(input, expected, input.size());
    }};

// @test lexer.string.escape_unicode_ascii_letter
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_ascii_letter{
    "lexer.string.escape_unicode_ascii_letter", [] {
      expect_string_ok(std::string_view{R"json("\u0041")json"}, "A", 8);
    }};

// @test lexer.string.escape_unicode_nul
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_nul{
    "lexer.string.escape_unicode_nul", [] {
      const std::string expected{"\0", 1};
      expect_string_ok(std::string_view{R"json("\u0000")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_007f
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_007f{
    "lexer.string.escape_unicode_007f", [] {
      expect_string_ok(std::string_view{R"json("\u007f")json"}, "\x7f", 8);
    }};

// @test lexer.string.escape_unicode_0080
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_0080{
    "lexer.string.escape_unicode_0080", [] {
      const std::string expected = bytes({0xC2, 0x80});
      expect_string_ok(std::string_view{R"json("\u0080")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_07ff
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_07ff{
    "lexer.string.escape_unicode_07ff", [] {
      const std::string expected = bytes({0xDF, 0xBF});
      expect_string_ok(std::string_view{R"json("\u07ff")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_0800
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_0800{
    "lexer.string.escape_unicode_0800", [] {
      const std::string expected = bytes({0xE0, 0xA0, 0x80});
      expect_string_ok(std::string_view{R"json("\u0800")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_20ac
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_20ac{
    "lexer.string.escape_unicode_20ac", [] {
      const std::string expected = bytes({0xE2, 0x82, 0xAC});
      expect_string_ok(std::string_view{R"json("\u20ac")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_ffff
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_ffff{
    "lexer.string.escape_unicode_ffff", [] {
      const std::string expected = bytes({0xEF, 0xBF, 0xBF});
      expect_string_ok(std::string_view{R"json("\uffff")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_uppercase_hex
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_uppercase_hex{
    "lexer.string.escape_unicode_uppercase_hex", [] {
      const std::string expected = bytes({0xE2, 0x82, 0xAC});
      expect_string_ok(std::string_view{R"json("\u20AC")json"}, expected, 8);
    }};

// @test lexer.string.escape_unicode_mixed_hex
[[maybe_unused]] static const registrar test_lexer_string_escape_unicode_mixed_hex{
    "lexer.string.escape_unicode_mixed_hex", [] {
      const std::string expected = bytes({0xE2, 0x82, 0xAC});
      expect_string_ok(std::string_view{R"json("\u20aC")json"}, expected, 8);
    }};

// @test lexer.string.unicode_boundary_d7ff
[[maybe_unused]] static const registrar test_lexer_string_unicode_boundary_d7ff{
    "lexer.string.unicode_boundary_d7ff", [] {
      const std::string expected = bytes({0xED, 0x9F, 0xBF});
      expect_string_ok(std::string_view{R"json("\ud7ff")json"}, expected, 8);
    }};

// @test lexer.string.unicode_boundary_e000
[[maybe_unused]] static const registrar test_lexer_string_unicode_boundary_e000{
    "lexer.string.unicode_boundary_e000", [] {
      const std::string expected = bytes({0xEE, 0x80, 0x80});
      expect_string_ok(std::string_view{R"json("\ue000")json"}, expected, 8);
    }};

// @test lexer.string.surrogate_pair_basic
[[maybe_unused]] static const registrar test_lexer_string_surrogate_pair_basic{
    "lexer.string.surrogate_pair_basic", [] {
      const std::string expected = bytes({0xF0, 0x9F, 0x98, 0x80});
      expect_string_ok(std::string_view{R"json("\uD83D\uDE00")json"}, expected,
                       14);
    }};

// @test lexer.string.surrogate_pair_10000
[[maybe_unused]] static const registrar test_lexer_string_surrogate_pair_10000{
    "lexer.string.surrogate_pair_10000", [] {
      const std::string expected = bytes({0xF0, 0x90, 0x80, 0x80});
      expect_string_ok(std::string_view{R"json("\uD800\uDC00")json"}, expected,
                       14);
    }};

// @test lexer.string.surrogate_pair_10ffff
[[maybe_unused]] static const registrar test_lexer_string_surrogate_pair_10ffff{
    "lexer.string.surrogate_pair_10ffff", [] {
      const std::string expected = bytes({0xF4, 0x8F, 0xBF, 0xBF});
      expect_string_ok(std::string_view{R"json("\uDBFF\uDFFF")json"}, expected,
                       14);
    }};

// @test lexer.string.surrogate_pairs_multiple
[[maybe_unused]] static const registrar test_lexer_string_surrogate_pairs_multiple{
    "lexer.string.surrogate_pairs_multiple", [] {
      const std::string expected = bytes(
          {0xF0, 0x9F, 0x98, 0x80, ' ', 0xF0, 0x90, 0x80, 0x80});
      expect_string_ok(std::string_view{R"json("\uD83D\uDE00 \uD800\uDC00")json"},
                       expected, 27);
    }};

// @test lexer.string.raw_utf8_two_byte
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_two_byte{
    "lexer.string.raw_utf8_two_byte", [] {
      const std::string input = quoted_bytes({0xC2, 0xA9});
      expect_string_ok(input, bytes({0xC2, 0xA9}), input.size());
    }};

// @test lexer.string.raw_utf8_three_byte
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_three_byte{
    "lexer.string.raw_utf8_three_byte", [] {
      const std::string input = quoted_bytes({0xE2, 0x82, 0xAC});
      expect_string_ok(input, bytes({0xE2, 0x82, 0xAC}), input.size());
    }};

// @test lexer.string.raw_utf8_four_byte
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_four_byte{
    "lexer.string.raw_utf8_four_byte", [] {
      const std::string input = quoted_bytes({0xF0, 0x9F, 0x98, 0x80});
      expect_string_ok(input, bytes({0xF0, 0x9F, 0x98, 0x80}), input.size());
    }};

// @test lexer.string.raw_utf8_mixed_with_ascii
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_mixed_with_ascii{
    "lexer.string.raw_utf8_mixed_with_ascii", [] {
      std::string input{"\"a"};
      input += bytes({0xE2, 0x82, 0xAC});
      input += "b";
      input += bytes({0xF0, 0x9F, 0x98, 0x80});
      input += "c\"";
      std::string expected{"a"};
      expected += bytes({0xE2, 0x82, 0xAC});
      expected += "b";
      expected += bytes({0xF0, 0x9F, 0x98, 0x80});
      expected += "c";
      expect_string_ok(input, expected, input.size());
    }};

// @test lexer.string.raw_utf8_mixed_with_escapes
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_mixed_with_escapes{
    "lexer.string.raw_utf8_mixed_with_escapes", [] {
      std::string input{"\""};
      input += bytes({0xC2, 0xA9});
      input += R"json(\n\u20ac)json";
      input += bytes({0xE2, 0x82, 0xAC});
      input += "\"";
      std::string expected = bytes({0xC2, 0xA9});
      expected += "\n";
      expected += bytes({0xE2, 0x82, 0xAC});
      expected += bytes({0xE2, 0x82, 0xAC});
      expect_string_ok(input, expected, input.size());
    }};

// @test lexer.string.raw_utf8_all_two_byte_leads
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_all_two_byte_leads{
    "lexer.string.raw_utf8_all_two_byte_leads", [] {
      for (std::uint32_t lead = 0xC2U; lead <= 0xDFU; ++lead) {
        const std::string input = quoted_bytes(
            {static_cast<unsigned char>(lead), 0x80});
        expect_string_ok(input, input.substr(1, 2), input.size());
        const std::string upper = quoted_bytes(
            {static_cast<unsigned char>(lead), 0xBF});
        expect_string_ok(upper, upper.substr(1, 2), upper.size());
      }
    }};

// @test lexer.string.raw_utf8_all_three_byte_boundaries
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_all_three_byte_boundaries{
    "lexer.string.raw_utf8_all_three_byte_boundaries", [] {
      const std::vector<std::string> contents{
          bytes({0xE0, 0xA0, 0x80}), bytes({0xE0, 0xBF, 0xBF}),
          bytes({0xE1, 0x80, 0x80}), bytes({0xEC, 0xBF, 0xBF}),
          bytes({0xED, 0x80, 0x80}), bytes({0xED, 0x9F, 0xBF}),
          bytes({0xEE, 0x80, 0x80}), bytes({0xEF, 0xBF, 0xBF})};
      for (const auto& content : contents) {
        std::string input = "\"";
        input += content;
        input += "\"";
        expect_string_ok(input, content, input.size());
      }
    }};

// @test lexer.string.raw_utf8_all_four_byte_boundaries
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_all_four_byte_boundaries{
    "lexer.string.raw_utf8_all_four_byte_boundaries", [] {
      const std::vector<std::string> contents{
          bytes({0xF0, 0x90, 0x80, 0x80}),
          bytes({0xF0, 0xBF, 0xBF, 0xBF}),
          bytes({0xF1, 0x80, 0x80, 0x80}),
          bytes({0xF3, 0xBF, 0xBF, 0xBF}),
          bytes({0xF4, 0x80, 0x80, 0x80}),
          bytes({0xF4, 0x8F, 0xBF, 0xBF})};
      for (const auto& content : contents) {
        std::string input = "\"";
        input += content;
        input += "\"";
        expect_string_ok(input, content, input.size());
      }
    }};

// @test lexer.string.raw_utf8_repeated_sequences
[[maybe_unused]] static const registrar test_lexer_string_raw_utf8_repeated_sequences{
    "lexer.string.raw_utf8_repeated_sequences", [] {
      std::string content;
      for (int iteration = 0; iteration < 32; ++iteration) {
        content += bytes({0xE2, 0x82, 0xAC});
      }
      std::string input = "\"";
      input += content;
      input += "\"";
      expect_string_ok(input, content, input.size());
    }};

// @test lexer.string.raw_del_byte_allowed
[[maybe_unused]] static const registrar test_lexer_string_raw_del_byte_allowed{
    "lexer.string.raw_del_byte_allowed", [] {
      const std::string input = quoted_bytes({0x7F});
      expect_string_ok(input, bytes({0x7F}), input.size());
    }};

// @test lexer.string.embedded_nul_via_escape
[[maybe_unused]] static const registrar test_lexer_string_embedded_nul_via_escape{
    "lexer.string.embedded_nul_via_escape", [] {
      const std::string expected{"a\0b", 3};
      expect_string_ok(std::string_view{R"json("a\u0000b")json"}, expected, 10);
    }};

// @test lexer.string.long_ascii
[[maybe_unused]] static const registrar test_lexer_string_long_ascii{
    "lexer.string.long_ascii", [] {
      std::string content(10000, 'z');
      content[0] = 'a';
      content[content.size() - 1] = 'b';
      std::string input = "\"";
      input += content;
      input += "\"";
      expect_string_ok(input, content, input.size());
    }};

// @test lexer.string.swar_boundary_lengths
[[maybe_unused]] static const registrar test_lexer_string_swar_boundary_lengths{
    "lexer.string.swar_boundary_lengths", [] {
      for (std::size_t length = 0; length <= 40; ++length) {
        const std::string content(length, 'a');
        std::string input = "\"";
        input += content;
        input += "\"";
        expect_string_ok(input, content, input.size());
      }
    }};

// @test lexer.string.swar_escape_positions
[[maybe_unused]] static const registrar test_lexer_string_swar_escape_positions{
    "lexer.string.swar_escape_positions", [] {
      for (std::size_t position = 0; position <= 24; ++position) {
        std::string content(position, 'a');
        content += "\\\"";
        content.append(3, 'b');
        std::string input = "\"";
        input += content;
        input += "\"";
        std::string expected(position, 'a');
        expected += '"';
        expected.append(3, 'b');
        expect_string_ok(input, expected, input.size());
      }
    }};

// @test lexer.string.swar_high_bit_positions
[[maybe_unused]] static const registrar test_lexer_string_swar_high_bit_positions{
    "lexer.string.swar_high_bit_positions", [] {
      for (std::size_t position = 0; position <= 24; ++position) {
        const std::string utf8 = bytes({0xC2, 0xA9});
        std::string input = "\"";
        input.append(position, 'a');
        input += utf8;
        input.append(2, 'b');
        input += "\"";
        std::string expected(position, 'a');
        expected += utf8;
        expected.append(2, 'b');
        expect_string_ok(input, expected, input.size());
      }
    }};

// @test lexer.string.swar_control_error_positions
[[maybe_unused]] static const registrar test_lexer_string_swar_control_error_positions{
    "lexer.string.swar_control_error_positions", [] {
      for (std::size_t position = 0; position <= 16; ++position) {
        std::string input = "\"";
        input.append(position, 'a');
        input.push_back('\n');
        input += "tail\"";
        expect_string_failure(input, position + 1,
                              "control character in string");
      }
    }};

// @test lexer.string.adjacent_strings_scan_twice
[[maybe_unused]] static const registrar test_lexer_string_adjacent_strings_scan_twice{
    "lexer.string.adjacent_strings_scan_twice", [] {
      cursor state{std::string_view{"\"one\"\"two\""}, 0};
      std::string first;
      error failure;
      check(state.scan_string(first, failure), "first string scanned");
      check_eq(first, std::string{"one"});
      check_eq(state.pos, std::size_t{5});
      std::string second;
      check(state.scan_string(second, failure), "second string scanned");
      check_eq(second, std::string{"two"});
      check_eq(state.pos, std::size_t{10});
    }};

// @test lexer.string.error.empty_input
[[maybe_unused]] static const registrar test_lexer_string_error_empty_input{
    "lexer.string.error.empty_input", [] {
      expect_string_failure(std::string_view{""}, 0, "expected string");
    }};

// @test lexer.string.error.not_quote_at_start
[[maybe_unused]] static const registrar test_lexer_string_error_not_quote_at_start{
    "lexer.string.error.not_quote_at_start", [] {
      expect_string_failure(std::string_view{"abc"}, 0, "expected string");
    }};

// @test lexer.string.error.not_quote_at_offset
[[maybe_unused]] static const registrar test_lexer_string_error_not_quote_at_offset{
    "lexer.string.error.not_quote_at_offset", [] {
      expect_string_failure(std::string_view{"xxabc"}, 2, "expected string", 2);
    }};

// @test lexer.string.error.pos_at_end
[[maybe_unused]] static const registrar test_lexer_string_error_pos_at_end{
    "lexer.string.error.pos_at_end", [] {
      expect_string_failure(std::string_view{"\"x\""}, 3, "expected string", 3);
    }};

// @test lexer.string.error.pos_beyond_end
[[maybe_unused]] static const registrar test_lexer_string_error_pos_beyond_end{
    "lexer.string.error.pos_beyond_end", [] {
      expect_string_failure(std::string_view{"\"x\""}, 3, "expected string", 9);
    }};

// @test lexer.string.error.unterminated_open_quote
[[maybe_unused]] static const registrar test_lexer_string_error_unterminated_open_quote{
    "lexer.string.error.unterminated_open_quote", [] {
      expect_string_failure(std::string_view{"\""}, 1, "unterminated string");
    }};

// @test lexer.string.error.unterminated_ascii
[[maybe_unused]] static const registrar test_lexer_string_error_unterminated_ascii{
    "lexer.string.error.unterminated_ascii", [] {
      expect_string_failure(std::string_view{"\"abc"}, 4, "unterminated string");
    }};

// @test lexer.string.error.unterminated_backslash_at_end
[[maybe_unused]] static const registrar test_lexer_string_error_unterminated_backslash_at_end{
    "lexer.string.error.unterminated_backslash_at_end", [] {
      expect_string_failure(std::string_view{"\"\\"}, 2, "unterminated string");
    }};

// @test lexer.string.error.unterminated_after_escape
[[maybe_unused]] static const registrar test_lexer_string_error_unterminated_after_escape{
    "lexer.string.error.unterminated_after_escape", [] {
      expect_string_failure(std::string_view{R"json("abc\n)json"}, 6,
                            "unterminated string");
    }};

// @test lexer.string.error.unterminated_after_unicode
[[maybe_unused]] static const registrar test_lexer_string_error_unterminated_after_unicode{
    "lexer.string.error.unterminated_after_unicode", [] {
      expect_string_failure(std::string_view{R"json("abc\u0041)json"}, 10,
                            "unterminated string");
    }};

// @test lexer.string.error.control_nul
[[maybe_unused]] static const registrar test_lexer_string_error_control_nul{
    "lexer.string.error.control_nul", [] {
      const std::string input = quoted_bytes({0x00});
      expect_string_failure(input, 1, "control character in string");
    }};

// @test lexer.string.error.control_all_raw_controls
[[maybe_unused]] static const registrar test_lexer_string_error_control_all_raw_controls{
    "lexer.string.error.control_all_raw_controls", [] {
      for (std::uint32_t control = 0; control < 0x20U; ++control) {
        const std::string input =
            quoted_bytes({static_cast<unsigned char>(control)});
        expect_string_failure(input, 1, "control character in string");
      }
    }};

// @test lexer.string.error.control_after_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_control_after_prefix{
    "lexer.string.error.control_after_prefix", [] {
      std::string input{"\"ab"};
      input.push_back('\t');
      input += "cd\"";
      expect_string_failure(input, 3, "control character in string");
    }};

// @test lexer.string.error.control_restores_output_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_control_restores_output_prefix{
    "lexer.string.error.control_restores_output_prefix", [] {
      std::string input{"\"ok"};
      input.push_back('\x01');
      input += "\"";
      expect_string_failure(input, 3, "control character in string", 0,
                            "prefix");
    }};

// @test lexer.string.error.invalid_escape_x
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_x{
    "lexer.string.error.invalid_escape_x", [] {
      expect_string_failure(std::string_view{R"json("\x")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_single_quote
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_single_quote{
    "lexer.string.error.invalid_escape_single_quote", [] {
      expect_string_failure(std::string_view{R"json("\'")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_a
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_a{
    "lexer.string.error.invalid_escape_a", [] {
      expect_string_failure(std::string_view{R"json("\a")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_zero
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_zero{
    "lexer.string.error.invalid_escape_zero", [] {
      expect_string_failure(std::string_view{R"json("\0")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_space
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_space{
    "lexer.string.error.invalid_escape_space", [] {
      expect_string_failure(std::string_view{R"json("\ ")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_uppercase_u
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_uppercase_u{
    "lexer.string.error.invalid_escape_uppercase_u", [] {
      expect_string_failure(std::string_view{R"json("\U0041")json"}, 2,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.invalid_escape_after_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_invalid_escape_after_prefix{
    "lexer.string.error.invalid_escape_after_prefix", [] {
      expect_string_failure(std::string_view{R"json("ab\q")json"}, 4,
                            "invalid escape sequence");
    }};

// @test lexer.string.error.unicode_escape_missing_digits
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_missing_digits{
    "lexer.string.error.unicode_escape_missing_digits", [] {
      expect_string_failure(std::string_view{R"json("\u")json"}, 3,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_one_digit
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_one_digit{
    "lexer.string.error.unicode_escape_one_digit", [] {
      expect_string_failure(std::string_view{R"json("\u1")json"}, 4,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_two_digits
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_two_digits{
    "lexer.string.error.unicode_escape_two_digits", [] {
      expect_string_failure(std::string_view{R"json("\u12")json"}, 5,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_three_digits
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_three_digits{
    "lexer.string.error.unicode_escape_three_digits", [] {
      expect_string_failure(std::string_view{R"json("\u123")json"}, 6,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_non_hex_first
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_non_hex_first{
    "lexer.string.error.unicode_escape_non_hex_first", [] {
      expect_string_failure(std::string_view{R"json("\uZZZZ")json"}, 3,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_non_hex_last
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_non_hex_last{
    "lexer.string.error.unicode_escape_non_hex_last", [] {
      expect_string_failure(std::string_view{R"json("\u12G4")json"}, 5,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.unicode_escape_truncated_at_eof
[[maybe_unused]] static const registrar test_lexer_string_error_unicode_escape_truncated_at_eof{
    "lexer.string.error.unicode_escape_truncated_at_eof", [] {
      expect_string_failure(std::string_view{R"json("\u123)json"}, 6,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.high_surrogate_at_end
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_at_end{
    "lexer.string.error.high_surrogate_at_end", [] {
      expect_string_failure(std::string_view{R"json("\uD800)json"}, 1,
                            "unpaired high surrogate");
    }};

// @test lexer.string.error.high_surrogate_followed_by_quote
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_followed_by_quote{
    "lexer.string.error.high_surrogate_followed_by_quote", [] {
      expect_string_failure(std::string_view{R"json("\uD800")json"}, 1,
                            "unpaired high surrogate");
    }};

// @test lexer.string.error.high_surrogate_followed_by_ascii
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_followed_by_ascii{
    "lexer.string.error.high_surrogate_followed_by_ascii", [] {
      expect_string_failure(std::string_view{R"json("\uD800x")json"}, 1,
                            "unpaired high surrogate");
    }};

// @test lexer.string.error.high_surrogate_followed_by_escape
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_followed_by_escape{
    "lexer.string.error.high_surrogate_followed_by_escape", [] {
      expect_string_failure(std::string_view{R"json("\uD800\\")json"}, 1,
                            "unpaired high surrogate");
      expect_string_failure(std::string_view{R"json("\uD800\")json"}, 1,
                            "unpaired high surrogate");
    }};

// @test lexer.string.error.high_surrogate_followed_by_high_surrogate
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_followed_by_high_surrogate{
    "lexer.string.error.high_surrogate_followed_by_high_surrogate", [] {
      expect_string_failure(std::string_view{R"json("\uD800\uD800")json"}, 1,
                            "unpaired high surrogate");
    }};

// @test lexer.string.error.high_surrogate_low_invalid_hex
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_low_invalid_hex{
    "lexer.string.error.high_surrogate_low_invalid_hex", [] {
      expect_string_failure(std::string_view{R"json("\uD800\uZZZZ")json"}, 9,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.high_surrogate_low_short
[[maybe_unused]] static const registrar test_lexer_string_error_high_surrogate_low_short{
    "lexer.string.error.high_surrogate_low_short", [] {
      expect_string_failure(std::string_view{R"json("\uD800\u123")json"}, 12,
                            "invalid unicode escape");
    }};

// @test lexer.string.error.low_surrogate_dc00
[[maybe_unused]] static const registrar test_lexer_string_error_low_surrogate_dc00{
    "lexer.string.error.low_surrogate_dc00", [] {
      expect_string_failure(std::string_view{R"json("\uDC00")json"}, 1,
                            "unpaired low surrogate");
    }};

// @test lexer.string.error.low_surrogate_dfff
[[maybe_unused]] static const registrar test_lexer_string_error_low_surrogate_dfff{
    "lexer.string.error.low_surrogate_dfff", [] {
      expect_string_failure(std::string_view{R"json("\uDFFF")json"}, 1,
                            "unpaired low surrogate");
    }};

// @test lexer.string.error.low_surrogate_after_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_low_surrogate_after_prefix{
    "lexer.string.error.low_surrogate_after_prefix", [] {
      expect_string_failure(std::string_view{R"json("ab\uDC00")json"}, 3,
                            "unpaired low surrogate", 0, "keep");
    }};

// @test lexer.string.error.utf8_continuation_alone
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_continuation_alone{
    "lexer.string.error.utf8_continuation_alone", [] {
      const std::string input = quoted_bytes({0x80});
      expect_string_failure(input, 1, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_invalid_leads
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_invalid_leads{
    "lexer.string.error.utf8_invalid_leads", [] {
      const unsigned char leads[] = {
          static_cast<unsigned char>(0x80), static_cast<unsigned char>(0x9F),
          static_cast<unsigned char>(0xBF), static_cast<unsigned char>(0xC0),
          static_cast<unsigned char>(0xC1), static_cast<unsigned char>(0xF5),
          static_cast<unsigned char>(0xFE), static_cast<unsigned char>(0xFF)};
      for (const unsigned char lead : leads) {
        const std::string input = quoted_bytes({lead, 0x80});
        expect_string_failure(input, 1, "invalid UTF-8");
      }
    }};

// @test lexer.string.error.utf8_two_byte_followed_by_ascii
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_two_byte_followed_by_ascii{
    "lexer.string.error.utf8_two_byte_followed_by_ascii", [] {
      const std::string input = quoted_bytes({0xC2, 'x'});
      expect_string_failure(input, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_two_byte_followed_by_quote
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_two_byte_followed_by_quote{
    "lexer.string.error.utf8_two_byte_followed_by_quote", [] {
      const std::string input = quoted_bytes({0xC2});
      expect_string_failure(input, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_two_byte_bad_continuation
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_two_byte_bad_continuation{
    "lexer.string.error.utf8_two_byte_bad_continuation", [] {
      const std::string input = quoted_bytes({0xC2, 0x7F});
      expect_string_failure(input, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_three_byte_overlong
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_overlong{
    "lexer.string.error.utf8_three_byte_overlong", [] {
      const std::string lower = quoted_bytes({0xE0, 0x80, 0x80});
      expect_string_failure(lower, 2, "invalid UTF-8");
      const std::string upper = quoted_bytes({0xE0, 0x9F, 0xBF});
      expect_string_failure(upper, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_three_byte_surrogate
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_surrogate{
    "lexer.string.error.utf8_three_byte_surrogate", [] {
      const std::string lower = quoted_bytes({0xED, 0xA0, 0x80});
      expect_string_failure(lower, 2, "invalid UTF-8");
      const std::string upper = quoted_bytes({0xED, 0xBF, 0xBF});
      expect_string_failure(upper, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_three_byte_bad_third
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_bad_third{
    "lexer.string.error.utf8_three_byte_bad_third", [] {
      const std::string input = quoted_bytes({0xE1, 0x80, 'x'});
      expect_string_failure(input, 3, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_three_byte_truncated_before_quote
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_truncated_before_quote{
    "lexer.string.error.utf8_three_byte_truncated_before_quote", [] {
      const std::string input = quoted_bytes({0xE2, 0x82});
      expect_string_failure(input, 3, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_three_byte_truncated_at_eof
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_truncated_at_eof{
    "lexer.string.error.utf8_three_byte_truncated_at_eof", [] {
      const std::string input = quoted_bytes({0xE2, 0x82}, false);
      expect_string_failure(input, 3, "unterminated string");
    }};

// @test lexer.string.error.utf8_three_byte_lead_then_quote
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_three_byte_lead_then_quote{
    "lexer.string.error.utf8_three_byte_lead_then_quote", [] {
      const std::string input = quoted_bytes({0xE2});
      expect_string_failure(input, 3, "unterminated string");
    }};

// @test lexer.string.error.utf8_four_byte_out_of_range
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_out_of_range{
    "lexer.string.error.utf8_four_byte_out_of_range", [] {
      const std::string input = quoted_bytes({0xF4, 0x90, 0x80, 0x80});
      expect_string_failure(input, 2, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_four_byte_bad_third
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_bad_third{
    "lexer.string.error.utf8_four_byte_bad_third", [] {
      const std::string input = quoted_bytes({0xF1, 0x80, 'x', 0x80});
      expect_string_failure(input, 3, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_four_byte_bad_fourth
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_bad_fourth{
    "lexer.string.error.utf8_four_byte_bad_fourth", [] {
      const std::string input = quoted_bytes({0xF1, 0x80, 0x80, 'x'});
      expect_string_failure(input, 4, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_four_byte_truncated_before_quote
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_truncated_before_quote{
    "lexer.string.error.utf8_four_byte_truncated_before_quote", [] {
      const std::string input = quoted_bytes({0xF0, 0x90, 0x80});
      expect_string_failure(input, 4, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_four_byte_truncated_at_eof
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_truncated_at_eof{
    "lexer.string.error.utf8_four_byte_truncated_at_eof", [] {
      const std::string input = quoted_bytes({0xF0, 0x90, 0x80}, false);
      expect_string_failure(input, 4, "unterminated string");
    }};

// @test lexer.string.error.utf8_four_byte_lead_then_quote
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_four_byte_lead_then_quote{
    "lexer.string.error.utf8_four_byte_lead_then_quote", [] {
      const std::string input = quoted_bytes({0xF0});
      expect_string_failure(input, 3, "unterminated string");
    }};

// @test lexer.string.error.utf8_invalid_after_ascii_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_invalid_after_ascii_prefix{
    "lexer.string.error.utf8_invalid_after_ascii_prefix", [] {
      std::string input{"\"ok"};
      input.push_back(static_cast<char>(0x80));
      input += "\"";
      expect_string_failure(input, 3, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_invalid_after_valid_sequence
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_invalid_after_valid_sequence{
    "lexer.string.error.utf8_invalid_after_valid_sequence", [] {
      const std::string input = quoted_bytes({0xC2, 0xA9, 0x80});
      expect_string_failure(input, 3, "invalid UTF-8");
    }};

// @test lexer.string.error.utf8_restores_output_prefix
[[maybe_unused]] static const registrar test_lexer_string_error_utf8_restores_output_prefix{
    "lexer.string.error.utf8_restores_output_prefix", [] {
      const std::string input = quoted_bytes({0xC2, 0x20});
      expect_string_failure(input, 2, "invalid UTF-8", 0, "keep");
    }};

// @test lexer.number.zero
[[maybe_unused]] static const registrar test_lexer_number_zero{
    "lexer.number.zero", [] {
      expect_number_ok(std::string_view{"0"}, "0", 1);
    }};

// @test lexer.number.positive_integers
[[maybe_unused]] static const registrar test_lexer_number_positive_integers{
    "lexer.number.positive_integers", [] {
      expect_number_ok(std::string_view{"1"}, "1", 1);
      expect_number_ok(std::string_view{"9"}, "9", 1);
      expect_number_ok(std::string_view{"10"}, "10", 2);
      expect_number_ok(std::string_view{"1234567890"}, "1234567890", 10);
    }};

// @test lexer.number.negative_integers
[[maybe_unused]] static const registrar test_lexer_number_negative_integers{
    "lexer.number.negative_integers", [] {
      expect_number_ok(std::string_view{"-1"}, "-1", 2);
      expect_number_ok(std::string_view{"-42"}, "-42", 3);
      expect_number_ok(std::string_view{"-9876543210"}, "-9876543210", 11);
    }};

// @test lexer.number.int64_bounds_lexical
[[maybe_unused]] static const registrar test_lexer_number_int64_bounds_lexical{
    "lexer.number.int64_bounds_lexical", [] {
      const std::string_view maximum{"9223372036854775807"};
      expect_number_ok(maximum, maximum, maximum.size());
      const std::string_view minimum{"-9223372036854775808"};
      expect_number_ok(minimum, minimum, minimum.size());
    }};

// @test lexer.number.long_digits_lexical
[[maybe_unused]] static const registrar test_lexer_number_long_digits_lexical{
    "lexer.number.long_digits_lexical", [] {
      const std::string input(1000, '7');
      expect_number_ok(input, input, input.size());
    }};

// @test lexer.number.fractions
[[maybe_unused]] static const registrar test_lexer_number_fractions{
    "lexer.number.fractions", [] {
      expect_number_ok(std::string_view{"0.5"}, "0.5", 3);
      expect_number_ok(std::string_view{"-0.5"}, "-0.5", 4);
      expect_number_ok(std::string_view{"123.456"}, "123.456", 7);
      expect_number_ok(std::string_view{"0.000"}, "0.000", 5);
      expect_number_ok(std::string_view{"999999.1"}, "999999.1", 8);
    }};

// @test lexer.number.exponents
[[maybe_unused]] static const registrar test_lexer_number_exponents{
    "lexer.number.exponents", [] {
      expect_number_ok(std::string_view{"1e0"}, "1e0", 3);
      expect_number_ok(std::string_view{"1E0"}, "1E0", 3);
      expect_number_ok(std::string_view{"1e10"}, "1e10", 4);
      expect_number_ok(std::string_view{"1E10"}, "1E10", 4);
      expect_number_ok(std::string_view{"0e0"}, "0e0", 3);
    }};

// @test lexer.number.exponent_signs
[[maybe_unused]] static const registrar test_lexer_number_exponent_signs{
    "lexer.number.exponent_signs", [] {
      expect_number_ok(std::string_view{"1e+10"}, "1e+10", 5);
      expect_number_ok(std::string_view{"1e-10"}, "1e-10", 5);
      expect_number_ok(std::string_view{"1E+2"}, "1E+2", 4);
      expect_number_ok(std::string_view{"1E-2"}, "1E-2", 4);
    }};

// @test lexer.number.fraction_and_exponent
[[maybe_unused]] static const registrar test_lexer_number_fraction_and_exponent{
    "lexer.number.fraction_and_exponent", [] {
      expect_number_ok(std::string_view{"1.5e-3"}, "1.5e-3", 6);
      expect_number_ok(std::string_view{"-2.5E+7"}, "-2.5E+7", 7);
      expect_number_ok(std::string_view{"0.0e0"}, "0.0e0", 5);
      expect_number_ok(std::string_view{"12.25e10"}, "12.25e10", 8);
    }};

// @test lexer.number.negative_zero
[[maybe_unused]] static const registrar test_lexer_number_negative_zero{
    "lexer.number.negative_zero", [] {
      expect_number_ok(std::string_view{"-0"}, "-0", 2);
      expect_number_ok(std::string_view{"-0.0"}, "-0.0", 4);
      expect_number_ok(std::string_view{"-0e0"}, "-0e0", 4);
    }};

// @test lexer.number.starts_at_offset
[[maybe_unused]] static const registrar test_lexer_number_starts_at_offset{
    "lexer.number.starts_at_offset", [] {
      cursor state{std::string_view{"   12.5x"}, 3};
      std::string_view raw;
      error failure;
      check(state.scan_number(raw, failure), "number scanned at offset");
      check_eq(raw, std::string_view{"12.5"});
      check_eq(state.pos, std::size_t{7});
      check(raw.data() == state.input.data() + 3, "raw points into input");
    }};

// @test lexer.number.stops_before_alpha
[[maybe_unused]] static const registrar test_lexer_number_stops_before_alpha{
    "lexer.number.stops_before_alpha", [] {
      expect_number_ok(std::string_view{"123abc"}, "123", 3);
      expect_number_ok(std::string_view{"1.5x"}, "1.5", 3);
      expect_number_ok(std::string_view{"0x10"}, "0", 1);
    }};

// @test lexer.number.stops_before_second_dot
[[maybe_unused]] static const registrar test_lexer_number_stops_before_second_dot{
    "lexer.number.stops_before_second_dot", [] {
      expect_number_ok(std::string_view{"1.2.3"}, "1.2", 3);
      expect_number_ok(std::string_view{"1.2e3.4"}, "1.2e3", 5);
    }};

// @test lexer.number.stops_before_second_exponent
[[maybe_unused]] static const registrar test_lexer_number_stops_before_second_exponent{
    "lexer.number.stops_before_second_exponent", [] {
      expect_number_ok(std::string_view{"1e2e3"}, "1e2", 3);
      expect_number_ok(std::string_view{"1e2+"}, "1e2", 3);
      expect_number_ok(std::string_view{"1e2-"}, "1e2", 3);
    }};

// @test lexer.number.followed_by_delimiters
[[maybe_unused]] static const registrar test_lexer_number_followed_by_delimiters{
    "lexer.number.followed_by_delimiters", [] {
      expect_number_ok(std::string_view{"12,"}, "12", 2);
      expect_number_ok(std::string_view{"12]"}, "12", 2);
      expect_number_ok(std::string_view{"12}"}, "12", 2);
      expect_number_ok(std::string_view{"12 "}, "12", 2);
      expect_number_ok(std::string_view{"12\n"}, "12", 2);
    }};

// @test lexer.number.error.empty_input
[[maybe_unused]] static const registrar test_lexer_number_error_empty_input{
    "lexer.number.error.empty_input", [] {
      expect_number_failure(std::string_view{""}, 0, "invalid number");
    }};

// @test lexer.number.error.single_minus
[[maybe_unused]] static const registrar test_lexer_number_error_single_minus{
    "lexer.number.error.single_minus", [] {
      expect_number_failure(std::string_view{"-"}, 1, "invalid number");
    }};

// @test lexer.number.error.minus_then_letter
[[maybe_unused]] static const registrar test_lexer_number_error_minus_then_letter{
    "lexer.number.error.minus_then_letter", [] {
      expect_number_failure(std::string_view{"-a"}, 1, "invalid number");
    }};

// @test lexer.number.error.minus_then_space
[[maybe_unused]] static const registrar test_lexer_number_error_minus_then_space{
    "lexer.number.error.minus_then_space", [] {
      expect_number_failure(std::string_view{"- 1"}, 1, "invalid number");
    }};

// @test lexer.number.error.double_minus
[[maybe_unused]] static const registrar test_lexer_number_error_double_minus{
    "lexer.number.error.double_minus", [] {
      expect_number_failure(std::string_view{"--1"}, 1, "invalid number");
    }};

// @test lexer.number.error.plus_sign
[[maybe_unused]] static const registrar test_lexer_number_error_plus_sign{
    "lexer.number.error.plus_sign", [] {
      expect_number_failure(std::string_view{"+1"}, 0, "invalid number");
    }};

// @test lexer.number.error.starting_letter
[[maybe_unused]] static const registrar test_lexer_number_error_starting_letter{
    "lexer.number.error.starting_letter", [] {
      expect_number_failure(std::string_view{"x"}, 0, "invalid number");
    }};

// @test lexer.number.error.starting_dot
[[maybe_unused]] static const registrar test_lexer_number_error_starting_dot{
    "lexer.number.error.starting_dot", [] {
      expect_number_failure(std::string_view{".5"}, 0, "invalid number");
    }};

// @test lexer.number.error.leading_zero_zero_one
[[maybe_unused]] static const registrar test_lexer_number_error_leading_zero_zero_one{
    "lexer.number.error.leading_zero_zero_one", [] {
      expect_number_failure(std::string_view{"01"}, 1,
                            "leading zero in number");
    }};

// @test lexer.number.error.leading_zero_double_zero
[[maybe_unused]] static const registrar test_lexer_number_error_leading_zero_double_zero{
    "lexer.number.error.leading_zero_double_zero", [] {
      expect_number_failure(std::string_view{"00"}, 1,
                            "leading zero in number");
    }};

// @test lexer.number.error.leading_zero_negative
[[maybe_unused]] static const registrar test_lexer_number_error_leading_zero_negative{
    "lexer.number.error.leading_zero_negative", [] {
      expect_number_failure(std::string_view{"-01"}, 2,
                            "leading zero in number");
    }};

// @test lexer.number.error.leading_zero_fraction
[[maybe_unused]] static const registrar test_lexer_number_error_leading_zero_fraction{
    "lexer.number.error.leading_zero_fraction", [] {
      expect_number_failure(std::string_view{"01.5"}, 1,
                            "leading zero in number");
    }};

// @test lexer.number.error.leading_zero_exponent
[[maybe_unused]] static const registrar test_lexer_number_error_leading_zero_exponent{
    "lexer.number.error.leading_zero_exponent", [] {
      expect_number_failure(std::string_view{"01e2"}, 1,
                            "leading zero in number");
    }};

// @test lexer.number.error.fraction_no_digit_eof
[[maybe_unused]] static const registrar test_lexer_number_error_fraction_no_digit_eof{
    "lexer.number.error.fraction_no_digit_eof", [] {
      expect_number_failure(std::string_view{"1."}, 2,
                            "expected digit in fraction");
    }};

// @test lexer.number.error.fraction_no_digit_letter
[[maybe_unused]] static const registrar test_lexer_number_error_fraction_no_digit_letter{
    "lexer.number.error.fraction_no_digit_letter", [] {
      expect_number_failure(std::string_view{"1.x"}, 2,
                            "expected digit in fraction");
    }};

// @test lexer.number.error.fraction_no_digit_dot
[[maybe_unused]] static const registrar test_lexer_number_error_fraction_no_digit_dot{
    "lexer.number.error.fraction_no_digit_dot", [] {
      expect_number_failure(std::string_view{"1.."}, 2,
                            "expected digit in fraction");
    }};

// @test lexer.number.error.fraction_no_digit_bracket
[[maybe_unused]] static const registrar test_lexer_number_error_fraction_no_digit_bracket{
    "lexer.number.error.fraction_no_digit_bracket", [] {
      expect_number_failure(std::string_view{"1.]"}, 2,
                            "expected digit in fraction");
    }};

// @test lexer.number.error.exponent_no_digit_eof
[[maybe_unused]] static const registrar test_lexer_number_error_exponent_no_digit_eof{
    "lexer.number.error.exponent_no_digit_eof", [] {
      expect_number_failure(std::string_view{"1e"}, 2,
                            "expected digit in exponent");
      expect_number_failure(std::string_view{"1E"}, 2,
                            "expected digit in exponent");
    }};

// @test lexer.number.error.exponent_no_digit_letter
[[maybe_unused]] static const registrar test_lexer_number_error_exponent_no_digit_letter{
    "lexer.number.error.exponent_no_digit_letter", [] {
      expect_number_failure(std::string_view{"1ex"}, 2,
                            "expected digit in exponent");
    }};

// @test lexer.number.error.exponent_plus_no_digit
[[maybe_unused]] static const registrar test_lexer_number_error_exponent_plus_no_digit{
    "lexer.number.error.exponent_plus_no_digit", [] {
      expect_number_failure(std::string_view{"1e+"}, 3,
                            "expected digit in exponent");
      expect_number_failure(std::string_view{"1e+x"}, 3,
                            "expected digit in exponent");
      expect_number_failure(std::string_view{"1e++1"}, 3,
                            "expected digit in exponent");
    }};

// @test lexer.number.error.exponent_minus_no_digit
[[maybe_unused]] static const registrar test_lexer_number_error_exponent_minus_no_digit{
    "lexer.number.error.exponent_minus_no_digit", [] {
      expect_number_failure(std::string_view{"1e-"}, 3,
                            "expected digit in exponent");
      expect_number_failure(std::string_view{"1E-"}, 3,
                            "expected digit in exponent");
      expect_number_failure(std::string_view{"1E-x"}, 3,
                            "expected digit in exponent");
    }};

// @test lexer.number.error.offset_with_prefix
[[maybe_unused]] static const registrar test_lexer_number_error_offset_with_prefix{
    "lexer.number.error.offset_with_prefix", [] {
      expect_number_failure(std::string_view{" 01"}, 2,
                            "leading zero in number", 1);
      expect_number_failure(std::string_view{"  1."}, 4,
                            "expected digit in fraction", 2);
      expect_number_failure(std::string_view{"  1e+"}, 5,
                            "expected digit in exponent", 2);
    }};

// @test lexer.number.error.keeps_pos_and_raw_on_failure
[[maybe_unused]] static const registrar test_lexer_number_error_keeps_pos_and_raw_on_failure{
    "lexer.number.error.keeps_pos_and_raw_on_failure", [] {
      cursor state{std::string_view{"  1.x"}, 2};
      std::string_view raw{"sentinel"};
      error failure;
      check(!state.scan_number(raw, failure), "scan fails");
      check_eq(state.pos, std::size_t{2});
      check_eq(raw, std::string_view{"sentinel"});
      check_eq(failure.offset, std::size_t{4});
      check_eq(std::string_view{failure.message},
               std::string_view{"expected digit in fraction"});
    }};

// @test lexer.integration.skip_then_scan_string
[[maybe_unused]] static const registrar test_lexer_integration_skip_then_scan_string{
    "lexer.integration.skip_then_scan_string", [] {
      cursor state{std::string_view{" \t \"abc\""}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{3});
      std::string output;
      error failure;
      check(state.scan_string(output, failure), "string after whitespace");
      check_eq(output, std::string{"abc"});
      check_eq(state.pos, std::size_t{8});
    }};

// @test lexer.integration.skip_then_scan_number
[[maybe_unused]] static const registrar test_lexer_integration_skip_then_scan_number{
    "lexer.integration.skip_then_scan_number", [] {
      cursor state{std::string_view{"\n\t-12.5e2 "}, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{2});
      std::string_view raw;
      error failure;
      check(state.scan_number(raw, failure), "number after whitespace");
      check_eq(raw, std::string_view{"-12.5e2"});
      check_eq(state.pos, std::size_t{9});
      check_eq(state.peek(), ' ');
    }};

// @test lexer.token_kind.values_distinct
[[maybe_unused]] static const registrar test_lexer_token_kind_values_distinct{
    "lexer.token_kind.values_distinct", [] {
      const std::vector<token_kind> kinds{
          token_kind::end_of_input, token_kind::null_value,
          token_kind::boolean,       token_kind::number,
          token_kind::string,        token_kind::array_begin,
          token_kind::array_end,     token_kind::object_begin,
          token_kind::object_end};
      for (std::size_t first = 0; first < kinds.size(); ++first) {
        for (std::size_t second = first + 1; second < kinds.size(); ++second) {
          check(kinds[first] != kinds[second], "token kinds distinct");
        }
      }
    }};

// @test lexer.c3.long_plain_string_simd_boundaries
[[maybe_unused]] static const registrar test_lexer_c3_long_plain_string_simd_boundaries{
    "lexer.c3.long_plain_string_simd_boundaries", [] {
      for (const std::size_t length : {31U, 32U, 63U, 64U, 65U, 129U}) {
        std::string input;
        input.reserve(length + 2);
        input.push_back('"');
        input.append(length, 'a');
        input.push_back('"');
        cursor state{input, 0};
        std::string out;
        error failure;
        check(state.scan_string(out, failure), "long string scanned");
        check_eq(out.size(), length);
        check_eq(state.pos, length + 2);
      }
    }};

// @test lexer.c3.long_whitespace_runs
[[maybe_unused]] static const registrar test_lexer_c3_long_whitespace_runs{
    "lexer.c3.long_whitespace_runs", [] {
      std::string input;
      input.append(16, ' ');
      input.append(48, '\n');
      input += "x";
      cursor state{input, 0};
      state.skip_whitespace();
      check_eq(state.pos, std::size_t{64});
      check_eq(state.peek(), 'x');
      const std::string end_input{"   "};
      cursor end_state{end_input, 0};
      end_state.skip_whitespace();
      check_eq(end_state.pos, std::size_t{3});
    }};

// @test lexer.c3.long_number_and_escaped_string
[[maybe_unused]] static const registrar test_lexer_c3_long_number_and_escaped_string{
    "lexer.c3.long_number_and_escaped_string", [] {
      std::string digits(72, '7');
      const std::string number_input = digits + " ";
      cursor number_state{number_input, 0};
      std::string_view raw;
      error failure;
      check(number_state.scan_number(raw, failure), "long digit run scanned");
      check_eq(raw.size(), std::size_t{72});
      check_eq(number_state.pos, std::size_t{72});
      std::string escaped = "\"";
      escaped.append(40, 'a');
      escaped += "\\n\"";
      cursor string_state{escaped, 0};
      std::string out;
      check(string_state.scan_string(out, failure), "long escaped string");
      check_eq(out.size(), std::size_t{41});
      check_eq(out.back(), '\n');
    }};


// @test lexer.c2.block_boundary_masks
[[maybe_unused]] static const registrar test_lexer_c2_block_boundary_masks{
    "lexer.c2.block_boundary_masks", [] {
      std::string whitespace(63, ' ');
      whitespace += "\n\t\r ";
      whitespace += "7";
      cursor ws_state{whitespace, 0};
      ws_state.skip_whitespace();
      check_eq(ws_state.pos, std::size_t{67});
      check_eq(ws_state.peek(), '7');

      std::string escaped;
      escaped.push_back('"');
      escaped.append(70, 'a');
      escaped += "\\t";
      escaped.append(70, 'b');
      escaped.push_back('"');
      cursor string_state{escaped, 0};
      std::string out;
      error failure;
      check(string_state.scan_string(out, failure), "block string scanned");
      check_eq(out.size(), std::size_t{141});
      check_eq(out[70], '\t');
      check_eq(string_state.pos, escaped.size());

      std::string digits(70, '1');
      std::string number_input = digits + ".";
      number_input.append(70, '2');
      number_input += "e+10";
      cursor number_state{number_input, 0};
      std::string_view raw;
      check(number_state.scan_number(raw, failure), "block number scanned");
      check_eq(raw, std::string_view{number_input});

      std::string lenient = "\"";
      lenient.append(64, '\xC3');
      lenient.push_back('"');
      cursor loose{lenient, 0};
      loose.validate_utf8 = false;
      std::string loose_out;
      check(loose.scan_string(loose_out, failure), "lenient utf8 scanned");
      check_eq(loose_out.size(), std::size_t{64});
      cursor strict{lenient, 0};
      check(!strict.scan_string(loose_out, failure), "strict rejects invalid utf8");
      check_eq(failure.offset, std::size_t{2});
      check_eq(std::string_view{failure.message},
               std::string_view{"invalid UTF-8"});
    }};


// @test lexer.string.word_simd_boundary_lengths
[[maybe_unused]] static const registrar test_lexer_string_word_simd_boundary_lengths{
    "lexer.string.word_simd_boundary_lengths", [] {
      const std::string utf8 = bytes({0xC3, 0xA9});
      for (const std::size_t length :
           {1U, 7U, 8U, 9U, 31U, 32U, 33U, 63U, 64U, 65U, 95U, 96U, 97U,
            127U, 128U, 129U, 191U, 192U, 193U, 255U, 256U, 257U}) {
        const std::string content(length, 'm');
        std::string input = "\"";
        input += content;
        input += "\"";
        expect_string_ok(input, content, input.size());
      }
      for (const std::size_t position :
           {0U, 1U, 7U, 8U, 15U, 16U, 31U, 32U, 33U, 62U, 63U, 64U, 65U,
            95U, 96U, 97U, 127U, 128U, 129U, 255U, 256U}) {
        std::string input = "\"";
        input.append(position, 'a');
        input += utf8;
        input.append(3, 'b');
        input += "\"";
        std::string expected(position, 'a');
        expected += utf8;
        expected.append(3, 'b');
        expect_string_ok(input, expected, input.size());
      }
    }};

// @test lexer.string.utf8_and_escape_boundaries
[[maybe_unused]] static const registrar test_lexer_string_utf8_and_escape_boundaries{
    "lexer.string.utf8_and_escape_boundaries", [] {
      const std::string euro = bytes({0xE2, 0x82, 0xAC});
      const std::string utf8 = bytes({0xC3, 0xA9});
      const std::size_t positions[] = {0U, 7U, 8U, 31U, 32U, 33U, 63U,
                                       64U, 65U, 95U, 96U, 97U, 127U,
                                       128U, 129U, 255U, 256U};
      for (const std::size_t position : positions) {
        std::string input = "\"";
        input.append(position, 'a');
        input += euro;
        input += "\\n\\u20AC\\\"";
        input.append(3, 'b');
        input += "\"";
        std::string expected(position, 'a');
        expected += euro;
        expected.push_back('\n');
        expected += euro;
        expected.push_back('"');
        expected.append(3, 'b');
        expect_string_ok(input, expected, input.size());

        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xC3, 0x20});
          bad += "tail\"";
          expect_string_failure(bad, position + 2, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xC0});
          bad += "tail\"";
          expect_string_failure(bad, position + 1, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xE0, 0x80, 0x80});
          bad += "\"";
          expect_string_failure(bad, position + 2, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xED, 0xA0, 0x80});
          bad += "\"";
          expect_string_failure(bad, position + 2, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xF4, 0x90, 0x80, 0x80});
          bad += "\"";
          expect_string_failure(bad, position + 2, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xE2, 0x82, 0x20});
          bad += "\"";
          expect_string_failure(bad, position + 3, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xF0, 0x90, 0x80, 0x20});
          bad += "\"";
          expect_string_failure(bad, position + 4, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xE2, 0x82});
          bad += "\"";
          expect_string_failure(bad, position + 3, "invalid UTF-8");
        }
        {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xE2, 0x82});
          expect_string_failure(bad, bad.size(), "unterminated string");
        }
      }
    }};

// @test lexer.string.word_lane_order
[[maybe_unused]] static const registrar test_lexer_string_word_lane_order{
    "lexer.string.word_lane_order", [] {
      // Every byte lane in an 8-byte SWAR word must report its own position
      // as the first special byte on every host byte order.
      for (std::size_t position = 0; position < 32; ++position) {
        std::string control = "\"";
        control.append(position, 'a');
        control.push_back('\x01');
        control += "rest\"";
        expect_string_failure(control, position + 1,
                              "control character in string");

        std::string escaped = "\"";
        escaped.append(position, 'a');
        escaped += "\\n";
        escaped.append(3, 'b');
        escaped += "\"";
        std::string expected(position, 'a');
        expected.push_back('\n');
        expected.append(3, 'b');
        expect_string_ok(escaped, expected, escaped.size());

        std::string utf8 = "\"";
        utf8.append(position, 'a');
        utf8 += bytes({0xC3, 0x20});
        utf8 += "\"";
        expect_string_failure(utf8, position + 2, "invalid UTF-8");
      }
      for (std::size_t position = 0; position < 16; ++position) {
        std::string input = "\"";
        input.append(position, 'a');
        input += "\"trailing";
        expect_string_ok(input, std::string(position, 'a'), position + 2);
      }
    }};

// @test lexer.string.error.boundary_codes_and_locations
[[maybe_unused]] static const registrar test_lexer_string_error_boundary_codes_and_locations{
    "lexer.string.error.boundary_codes_and_locations", [] {
      const std::size_t positions[] = {0U, 7U, 8U, 31U, 32U, 33U, 63U,
                                       64U, 65U, 95U, 96U, 97U, 127U,
                                       128U, 129U, 255U};
      for (const std::size_t position : positions) {
        {
          std::string input = "\"";
          input.append(position, 'a');
          input.push_back('\t');
          input += "tail\"";
          cursor state{input, 0};
          std::string out;
          error failure;
          check(!state.scan_string(out, failure), "control rejected");
          check_eq(failure.offset, position + 1);
          check_eq(std::string_view{failure.message},
                   std::string_view{"control character in string"});
          check_eq(failure.code,
                   reflect::engine::error_code::invalid_string);
          check_eq(failure.line, std::uint32_t{1});
          check_eq(failure.column,
                   static_cast<std::uint32_t>(position + 2));
        }
        {
          std::string input = "\"";
          input.append(position, 'a');
          input += "\\qtail\"";
          cursor state{input, 0};
          std::string out;
          error failure;
          check(!state.scan_string(out, failure), "escape rejected");
          check_eq(failure.offset, position + 2);
          check_eq(std::string_view{failure.message},
                   std::string_view{"invalid escape sequence"});
          check_eq(failure.code,
                   reflect::engine::error_code::invalid_escape);
          check_eq(failure.line, std::uint32_t{1});
          check_eq(failure.column,
                   static_cast<std::uint32_t>(position + 3));
        }
        for (std::size_t digit = 0; digit < 4; ++digit) {
          std::string input = "\"";
          input.append(position, 'a');
          input += "\\u";
          input.append(digit, '1');
          input.push_back('G');
          input += "\"";
          cursor state{input, 0};
          std::string out;
          error failure;
          check(!state.scan_string(out, failure), "hex rejected");
          check_eq(failure.offset, position + 3 + digit);
          check_eq(std::string_view{failure.message},
                   std::string_view{"invalid unicode escape"});
          check_eq(failure.code,
                   reflect::engine::error_code::invalid_escape);
          check_eq(failure.line, std::uint32_t{1});
          check_eq(failure.column,
                   static_cast<std::uint32_t>(position + 4 + digit));
        }
      }
      {
        const std::string input{"xx\n\"a\\q\""};
        cursor state{input, 3};
        std::string out;
        error failure;
        check(!state.scan_string(out, failure), "multiline escape rejected");
        check_eq(failure.offset, std::size_t{6});
        check_eq(std::string_view{failure.message},
                 std::string_view{"invalid escape sequence"});
        check_eq(failure.code, reflect::engine::error_code::invalid_escape);
        check_eq(failure.line, std::uint32_t{2});
        check_eq(failure.column, std::uint32_t{4});
      }
    }};

// @test lexer.number.digit_run_word_boundaries
[[maybe_unused]] static const registrar test_lexer_number_digit_run_word_boundaries{
    "lexer.number.digit_run_word_boundaries", [] {
      for (const std::size_t length :
           {1U, 2U, 7U, 8U, 9U, 15U, 16U, 17U, 31U, 32U, 33U, 62U, 63U,
            64U, 65U, 66U, 127U, 128U, 129U, 191U, 192U, 193U, 255U,
            256U, 257U}) {
        const std::string digits(length, '6');
        {
          const std::string input = digits + ",";
          expect_number_ok(input, digits, length);
        }
        {
          const std::string input = "-" + digits + " ";
          const std::string expected = "-" + digits;
          expect_number_ok(input, expected, expected.size());
        }
        {
          const std::string input = "0." + digits + "e+1";
          expect_number_ok(input, input, input.size());
        }
        {
          const std::string input = "1e+" + digits + "x";
          const std::string expected = "1e+" + digits;
          expect_number_ok(input, expected, expected.size());
        }
      }
    }};

// @test lexer.number.non_digit_word_positions
[[maybe_unused]] static const registrar test_lexer_number_non_digit_word_positions{
    "lexer.number.non_digit_word_positions", [] {
      for (std::size_t position = 0; position <= 16; ++position) {
        for (std::uint32_t candidate = 0; candidate <= 255U; ++candidate) {
          std::string input = "1";
          input.append(position, '2');
          input.push_back(static_cast<char>(candidate));
          input += " 123456789";
          const std::size_t prefix_length = 1 + position;
          const std::string_view view{input};
          const bool digit = candidate >= 0x30U && candidate <= 0x39U;
          if (digit) {
            expect_number_ok(input, view.substr(0, prefix_length + 1),
                             prefix_length + 1);
          } else if (candidate == 0x2EU) {
            expect_number_failure(input, prefix_length + 1,
                                  "expected digit in fraction");
          } else if (candidate == 0x65U || candidate == 0x45U) {
            expect_number_failure(input, prefix_length + 1,
                                  "expected digit in exponent");
          } else {
            expect_number_ok(input, view.substr(0, prefix_length),
                             prefix_length);
          }
        }
      }
    }};

// @test lexer.whitespace.boundary_lengths
[[maybe_unused]] static const registrar test_lexer_whitespace_boundary_lengths{
    "lexer.whitespace.boundary_lengths", [] {
      for (const std::size_t length :
           {0U, 1U, 2U, 3U, 7U, 8U, 9U, 15U, 16U, 17U, 31U, 32U, 33U,
            63U, 64U, 65U, 95U, 96U, 97U, 127U, 128U, 129U, 255U,
            256U, 257U}) {
        std::string spaces(length, ' ');
        spaces.push_back('x');
        cursor space_state{spaces, 0};
        space_state.skip_whitespace();
        check_eq(space_state.pos, length);
        check_eq(space_state.peek(), 'x');

        std::string mixed;
        mixed.reserve(length + 2);
        for (std::size_t i = 0; i < length; ++i) {
          mixed.push_back(" \t\n\r"[i % 4U]);
        }
        mixed.push_back('x');
        cursor mixed_state{mixed, 0};
        mixed_state.skip_whitespace();
        check_eq(mixed_state.pos, length);
        check_eq(mixed_state.peek(), 'x');

        std::string stopped = std::string(length, ' ');
        stopped.push_back('\v');
        stopped.push_back('x');
        cursor stop_state{stopped, 0};
        stop_state.skip_whitespace();
        check_eq(stop_state.pos, length);
        check_eq(stop_state.peek(), '\v');
      }
    }};

// @test lexer.number.error.codes_and_locations
[[maybe_unused]] static const registrar test_lexer_number_error_codes_and_locations{
    "lexer.number.error.codes_and_locations", [] {
      {
        cursor state{std::string_view{""}, 0};
        std::string_view raw{"sentinel"};
        error failure;
        check(!state.scan_number(raw, failure), "empty rejected");
        check_eq(failure.offset, std::size_t{0});
        check_eq(std::string_view{failure.message},
                 std::string_view{"invalid number"});
        check_eq(failure.code, reflect::engine::error_code::invalid_number);
        check_eq(failure.line, std::uint32_t{1});
        check_eq(failure.column, std::uint32_t{1});
      }
      {
        cursor state{std::string_view{"01"}, 0};
        std::string_view raw{"sentinel"};
        error failure;
        check(!state.scan_number(raw, failure), "leading zero rejected");
        check_eq(failure.offset, std::size_t{1});
        check_eq(std::string_view{failure.message},
                 std::string_view{"leading zero in number"});
        check_eq(failure.code, reflect::engine::error_code::invalid_number);
        check_eq(failure.line, std::uint32_t{1});
        check_eq(failure.column, std::uint32_t{2});
      }
      {
        const std::string input{"x\n  01"};
        cursor state{input, 4};
        std::string_view raw{"sentinel"};
        error failure;
        check(!state.scan_number(raw, failure), "multiline leading zero");
        check_eq(failure.offset, std::size_t{5});
        check_eq(failure.code, reflect::engine::error_code::invalid_number);
        check_eq(failure.line, std::uint32_t{2});
        check_eq(failure.column, std::uint32_t{4});
      }
      {
        const std::string input{"x\n 1."};
        cursor state{input, 3};
        std::string_view raw{"sentinel"};
        error failure;
        check(!state.scan_number(raw, failure), "multiline fraction");
        check_eq(failure.offset, std::size_t{5});
        check_eq(std::string_view{failure.message},
                 std::string_view{"expected digit in fraction"});
        check_eq(failure.code, reflect::engine::error_code::invalid_number);
        check_eq(failure.line, std::uint32_t{2});
        check_eq(failure.column, std::uint32_t{4});
      }
      {
        cursor state{std::string_view{"1e+"}, 0};
        std::string_view raw{"sentinel"};
        error failure;
        check(!state.scan_number(raw, failure), "exponent rejected");
        check_eq(failure.offset, std::size_t{3});
        check_eq(std::string_view{failure.message},
                 std::string_view{"expected digit in exponent"});
        check_eq(failure.code, reflect::engine::error_code::invalid_number);
      }
    }};

// @test lexer.isa.kernel_parity
[[maybe_unused]] static const registrar test_lexer_isa_kernel_parity{
    "lexer.isa.kernel_parity", [] {
      struct parity_state {
        std::uint64_t strings = 0;
        std::uint64_t numbers = 0;
        std::uint64_t whitespace = 0;
        std::uint64_t errors = 0;
      };
      const auto mix = [](std::uint64_t seed, std::uint64_t value) {
        return (seed ^ value) * 1099511628211ULL;
      };
      const auto collect = [&mix]() {
        parity_state state;
        const std::uint64_t string_lengths[] = {
            0U, 1U, 7U, 8U, 9U, 31U, 32U, 33U, 63U, 64U, 65U, 95U,
            96U, 97U, 127U, 128U, 129U, 255U, 256U, 257U, 511U, 512U,
            513U};
        for (const std::size_t length : string_lengths) {
          std::string input = "\"";
          input.append(length, 'a');
          input += "\"";
          cursor cursor_state{input, 0};
          std::string out;
          error failure;
          if (!cursor_state.scan_string(out, failure)) {
            state.errors = mix(state.errors, failure.offset);
            state.errors = mix(state.errors, 1U);
            continue;
          }
          state.strings = mix(state.strings, out.size());
          state.strings = mix(state.strings, cursor_state.pos);
        }
        for (const std::size_t position :
             {0U, 31U, 32U, 33U, 63U, 64U, 65U, 127U, 128U, 129U}) {
          std::string input = "\"";
          input.append(position, 'b');
          input += bytes({0xE2, 0x82, 0xAC});
          input += "\\n\\u20ac\\\"";
          input.append(2, 'c');
          input += "\"";
          cursor cursor_state{input, 0};
          std::string out;
          error failure;
          if (!cursor_state.scan_string(out, failure)) {
            state.errors = mix(state.errors, failure.offset);
            state.errors = mix(state.errors, 2U);
            continue;
          }
          state.strings = mix(state.strings, out.size());
          state.strings = mix(state.strings,
                              static_cast<unsigned char>(out.back()));
        }
        for (const std::size_t position : {0U, 31U, 63U, 64U, 65U, 128U}) {
          std::string bad = "\"";
          bad.append(position, 'a');
          bad += bytes({0xC2, 0x20});
          bad += "\"";
          cursor cursor_state{bad, 0};
          std::string out;
          error failure;
          if (cursor_state.scan_string(out, failure)) {
            state.errors = mix(state.errors, 999U);
          } else {
            state.errors = mix(state.errors, failure.offset);
            state.errors = mix(state.errors,
                               static_cast<std::uint64_t>(failure.code));
          }
        }
        const std::uint64_t number_lengths[] = {
            1U, 2U, 7U, 8U, 9U, 31U, 32U, 33U, 63U, 64U, 65U, 127U,
            128U, 129U, 255U, 256U, 257U};
        for (const std::size_t length : number_lengths) {
          const std::string digits(length, '6');
          const std::string inputs[] = {digits + ",",
                                        "-" + digits + " ",
                                        "0." + digits + "e+1",
                                        "1e+" + digits + "x"};
          for (const std::string& input : inputs) {
            cursor cursor_state{input, 0};
            std::string_view raw;
            error failure;
            if (!cursor_state.scan_number(raw, failure)) {
              state.errors = mix(state.errors, failure.offset);
              state.errors = mix(state.errors, 3U);
              continue;
            }
            state.numbers = mix(state.numbers, raw.size());
            state.numbers = mix(state.numbers, cursor_state.pos);
            state.numbers = mix(
                state.numbers,
                static_cast<unsigned char>(raw[raw.size() - 1U]));
          }
        }
        const std::uint64_t whitespace_lengths[] = {
            0U, 1U, 3U, 15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U, 65U,
            127U, 128U, 129U};
        for (const std::size_t length : whitespace_lengths) {
          std::string input(length, ' ');
          input.push_back('x');
          cursor cursor_state{input, 0};
          cursor_state.skip_whitespace();
          state.whitespace = mix(state.whitespace, cursor_state.pos);
          state.whitespace = mix(
              state.whitespace,
              static_cast<unsigned char>(cursor_state.peek()));
        }
        return state;
      };
      const auto compare = [](const parity_state& actual,
                              const parity_state& expected) {
        check_eq(actual.strings, expected.strings);
        check_eq(actual.numbers, expected.numbers);
        check_eq(actual.whitespace, expected.whitespace);
        check_eq(actual.errors, expected.errors);
      };
      reflect::simd::clear_isa_override();
      const parity_state reference = collect();
      for (const reflect::simd::isa candidate :
           {reflect::simd::isa::swar, reflect::simd::isa::sse2,
            reflect::simd::isa::sse42, reflect::simd::isa::avx2,
            reflect::simd::isa::avx512, reflect::simd::isa::neon}) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "apply isa override");
        compare(collect(), reference);
      }
      reflect::simd::clear_isa_override();
      compare(collect(), reference);
    }};

// @test lexer.string.escape_table_matches_reference
[[maybe_unused]] static const registrar test_lexer_string_escape_table_matches_reference{
    "lexer.string.escape_table_matches_reference", [] {
      for (std::uint32_t escaped = 0; escaped <= 0xFFU; ++escaped) {
        const unsigned char byte = static_cast<unsigned char>(escaped);
        std::string input = "\"x\\";
        input.push_back(static_cast<char>(byte));
        if (byte == 'u') {
          input += "0041";
        }
        input += "y\"";
        std::string expected;
        bool ok = true;
        switch (byte) {
          case '"':
            expected = "x\"y";
            break;
          case '\\':
            expected = "x\\y";
            break;
          case '/':
            expected = "x/y";
            break;
          case 'b':
            expected = "x\by";
            break;
          case 'f':
            expected = "x\fy";
            break;
          case 'n':
            expected = "x\ny";
            break;
          case 'r':
            expected = "x\ry";
            break;
          case 't':
            expected = "x\ty";
            break;
          case 'u':
            expected = "xAy";
            break;
          default:
            ok = false;
            break;
        }
        if (ok) {
          expect_string_ok(input, expected, input.size());
        } else {
          expect_string_failure(input, 3, "invalid escape sequence");
        }
      }
    }};

// @test lexer.string.long_segment_boundaries
[[maybe_unused]] static const registrar test_lexer_string_long_segment_boundaries{
    "lexer.string.long_segment_boundaries", [] {
      const std::string euro = bytes({0xE2, 0x82, 0xAC});
      const std::string emoji = bytes({0xF0, 0x9F, 0x98, 0x80});
      const std::size_t prefix_lengths[] = {0U,   1U,   7U,   63U,  64U,
                                            65U,  127U, 128U, 255U, 256U,
                                            257U, 300U};
      const std::size_t suffix_lengths[] = {0U, 1U, 31U, 64U, 129U, 257U};
      for (const std::size_t prefix_length : prefix_lengths) {
        for (const std::size_t suffix_length : suffix_lengths) {
          const std::string prefix(prefix_length, 'a');
          const std::string suffix(suffix_length, 's');
          std::string input = "\"";
          input += prefix;
          input += "\\\"\\n\\u20ac";
          input += suffix;
          input += "\\t\\ud83d\\ude00\"";
          std::string expected = prefix;
          expected.push_back('"');
          expected.push_back('\n');
          expected += euro;
          expected += suffix;
          expected.push_back('\t');
          expected += emoji;
          expect_string_ok(input, expected, input.size());
        }
      }
      {
        std::string input = "\"";
        input.append(300, 'z');
        input += "\\n\\u20ac";
        input += "\\q\"";
        const std::size_t bad_offset = input.rfind("\\q") + 1U;
        expect_string_failure(input, bad_offset, "invalid escape sequence", 0,
                              "keep");
      }
      {
        std::string input = "\"";
        input.append(260, 'q');
        input += "\\n\\u20ac";
        expect_string_failure(input, input.size(), "unterminated string", 0,
                              "keep");
      }
    }};

// @test lexer.number.word_and_block_boundaries
[[maybe_unused]] static const registrar test_lexer_number_word_and_block_boundaries{
    "lexer.number.word_and_block_boundaries", [] {
      const std::string tail =
          " 1234567890123456789012345678901234567890123456789012345678901234567890";
      const std::size_t positions[] = {0U,  6U,  7U,  8U,  9U,  14U, 15U,
                                       16U, 17U, 30U, 31U, 32U, 33U, 61U,
                                       62U, 63U, 64U, 65U, 66U, 94U, 95U,
                                       96U, 97U};
      for (const std::size_t position : positions) {
        for (std::uint32_t candidate = 0; candidate <= 255U; ++candidate) {
          std::string input = "1";
          input.append(position, '2');
          input.push_back(static_cast<char>(candidate));
          input += tail;
          const std::size_t prefix_length = 1U + position;
          const std::string_view view{input};
          const bool digit = candidate >= 0x30U && candidate <= 0x39U;
          if (digit) {
            expect_number_ok(input, view.substr(0, prefix_length + 1U),
                             prefix_length + 1U);
          } else if (candidate == 0x2EU) {
            expect_number_failure(input, prefix_length + 1U,
                                  "expected digit in fraction");
          } else if (candidate == 0x65U || candidate == 0x45U) {
            expect_number_failure(input, prefix_length + 1U,
                                  "expected digit in exponent");
          } else {
            expect_number_ok(input, view.substr(0, prefix_length),
                             prefix_length);
          }
        }
      }
      for (const std::size_t length :
           {31U, 32U, 33U, 63U, 64U, 65U, 95U, 96U, 97U, 128U, 129U,
            257U}) {
        const std::string digits(length, '9');
        const std::string input = digits + "," + tail;
        expect_number_ok(input, std::string_view{input}.substr(0, length),
                         length);
      }
    }};

// @test lexer.whitespace.delegate_boundary_bytes
[[maybe_unused]] static const registrar test_lexer_whitespace_delegate_boundary_bytes{
    "lexer.whitespace.delegate_boundary_bytes", [] {
      for (std::uint32_t candidate = 0; candidate <= 255U; ++candidate) {
        const char byte = static_cast<char>(candidate);
        const bool is_whitespace =
            byte == ' ' || byte == '\t' || byte == '\n' || byte == '\r';
        std::string input(16, ' ');
        input.push_back(byte);
        input += "x";
        cursor state{input, 0};
        state.skip_whitespace();
        check_eq(state.pos, is_whitespace ? std::size_t{17}
                                          : std::size_t{16});
        check_eq(state.peek(), is_whitespace ? 'x' : byte);
      }
      for (const std::size_t length :
           {15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U, 65U, 127U, 128U,
            129U}) {
        std::string input;
        for (std::size_t i = 0; i < length; ++i) {
          input.push_back(" \t\n\r"[i % 4U]);
        }
        input += " \t";
        input.push_back('x');
        cursor state{input, 0};
        state.skip_whitespace();
        check_eq(state.pos, length + 2U);
        check_eq(state.peek(), 'x');
      }
    }};

// @test lexer.literal.generic_lengths_and_mismatch_offsets
[[maybe_unused]] static const registrar test_lexer_literal_generic_lengths_and_mismatch_offsets{
    "lexer.literal.generic_lengths_and_mismatch_offsets", [] {
      for (const std::size_t length : {1U, 2U, 3U, 4U, 5U, 6U, 7U, 11U}) {
        std::string literal(length, 'k');
        std::string input = "xx" + literal + "yy";
        cursor exact{input, 2};
        check(exact.consume_literal(literal), "exact literal matches");
        check_eq(exact.pos, 2U + length);
        for (std::size_t mismatch = 0; mismatch < length; ++mismatch) {
          std::string mismatch_literal = literal;
          mismatch_literal[mismatch] =
              static_cast<char>(mismatch_literal[mismatch] + 1);
          cursor failed{input, 2};
          check(!failed.consume_literal(mismatch_literal),
                "mismatch rejects literal");
          check_eq(failed.pos, std::size_t{2});
        }
        std::string short_input = "xx";
        short_input.append(length - 1U, 'k');
        cursor short_state{short_input, 2};
        check(!short_state.consume_literal(literal), "short input rejects");
        check_eq(short_state.pos, std::size_t{2});
      }
    }};

// @test lexer.isa.word_and_buffer_boundary_parity
[[maybe_unused]] static const registrar test_lexer_isa_word_and_buffer_boundary_parity{
    "lexer.isa.word_and_buffer_boundary_parity", [] {
      const auto mix = [](std::uint64_t seed, std::uint64_t value) {
        return (seed ^ value) * 1099511628211ULL;
      };
      const auto collect = [&mix]() {
        std::uint64_t checksum = 1469598103934665603ULL;
        const std::string tail =
            " 123456789012345678901234567890123456789012345678901234567890"
            "12345678901234567890";
        const std::size_t string_lengths[] = {63U,  64U,  65U,  127U,
                                              128U, 129U, 257U};
        for (const std::size_t length : string_lengths) {
          std::string input = "\"";
          input.append(length, 'a');
          input += "\\n\\u20ac\"";
          cursor state{input, 0};
          std::string out;
          error failure;
          if (!state.scan_string(out, failure)) {
            checksum = mix(checksum, 1000U + failure.offset);
            continue;
          }
          checksum = mix(checksum, state.pos);
          checksum = mix(checksum, out.size());
          checksum = mix(checksum, static_cast<unsigned char>(out.back()));
          std::string escaped = "\"";
          escaped.append(length, 'b');
          escaped += "\\\"\\u20ac";
          escaped.append(70, 'c');
          escaped += "\\ud83d\\ude00\"";
          cursor escaped_state{escaped, 0};
          out.clear();
          if (!escaped_state.scan_string(out, failure)) {
            checksum = mix(checksum, 2000U + failure.offset);
          } else {
            checksum = mix(checksum, escaped_state.pos);
            checksum = mix(checksum, out.size());
            checksum = mix(checksum,
                           static_cast<unsigned char>(out[out.size() / 2U]));
          }
        }
        const std::size_t number_lengths[] = {
            15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U, 65U, 96U, 97U, 129U};
        for (const std::size_t length : number_lengths) {
          const std::string digits(length, '5');
          const std::string inputs[] = {digits + "," + tail,
                                        "-" + digits + ".25e+10" + tail,
                                        "0." + digits + "e-2" + tail};
          for (const std::string& input : inputs) {
            cursor state{input, 0};
            std::string_view raw;
            error failure;
            if (!state.scan_number(raw, failure)) {
              checksum = mix(checksum, 3000U + failure.offset);
              continue;
            }
            checksum = mix(checksum, state.pos);
            checksum = mix(checksum, raw.size());
            checksum = mix(checksum, static_cast<unsigned char>(raw.back()));
          }
          for (const std::size_t position :
               {31U, 32U, 33U, 63U, 64U, 65U}) {
            std::string input = "1";
            input.append(position, '2');
            input += "q" + tail;
            cursor state{input, 0};
            std::string_view raw;
            error failure;
            if (!state.scan_number(raw, failure)) {
              checksum = mix(checksum, 4000U + failure.offset);
            } else {
              checksum = mix(checksum, state.pos);
              checksum = mix(checksum, raw.size());
            }
          }
        }
        const std::size_t whitespace_lengths[] = {
            0U, 7U, 15U, 16U, 17U, 31U, 32U, 33U, 63U, 64U, 65U, 129U};
        for (const std::size_t length : whitespace_lengths) {
          std::string input(length, ' ');
          input += "\t\n x";
          cursor state{input, 0};
          state.skip_whitespace();
          checksum = mix(checksum, state.pos);
          checksum = mix(checksum, static_cast<unsigned char>(state.peek()));
        }
        return checksum;
      };
      reflect::simd::clear_isa_override();
      const std::uint64_t reference = collect();
      for (const reflect::simd::isa candidate :
           {reflect::simd::isa::swar, reflect::simd::isa::sse2,
            reflect::simd::isa::sse42, reflect::simd::isa::avx2,
            reflect::simd::isa::avx512, reflect::simd::isa::neon}) {
        if (!reflect::simd::is_isa_supported(candidate)) {
          continue;
        }
        check(reflect::simd::set_isa_override(candidate),
              "apply isa override");
        check_eq(collect(), reference);
      }
      reflect::simd::clear_isa_override();
      check_eq(collect(), reference);
    }};

// @test lexer.number.swar_digit_run_offsets
[[maybe_unused]] static const registrar test_lexer_number_swar_digit_run_offsets{
    "lexer.number.swar_digit_run_offsets", [] {
      for (std::size_t position = 0; position <= 16; ++position) {
        std::string fraction = "0.";
        fraction.append(position + 1, '8');
        fraction.push_back('x');
        expect_number_ok(fraction,
                         std::string_view{fraction}.substr(
                             0, fraction.size() - 1),
                         fraction.size() - 1);

        std::string exponent = "1e-";
        exponent.append(position + 1, '4');
        exponent.push_back('q');
        expect_number_ok(exponent,
                         std::string_view{exponent}.substr(
                             0, exponent.size() - 1),
                         exponent.size() - 1);

        std::string integer{'-'};
        integer.append(position + 1, '7');
        integer.push_back('z');
        expect_number_ok(integer,
                         std::string_view{integer}.substr(
                             0, integer.size() - 1),
                         integer.size() - 1);
      }
      std::string long_fraction = "0.";
      long_fraction.append(40, '5');
      long_fraction += "e+";
      long_fraction.append(40, '6');
      long_fraction.push_back('x');
      expect_number_ok(
          long_fraction,
          std::string_view{long_fraction}.substr(0, long_fraction.size() - 1),
          long_fraction.size() - 1);
    }};

// @test lexer.string.utf8_table_ranges_and_offsets
[[maybe_unused]] static const registrar test_lexer_string_utf8_table_ranges_and_offsets{
    "lexer.string.utf8_table_ranges_and_offsets", [] {
      const auto expect_sequence_ok = [](std::initializer_list<unsigned char> content) {
        const std::string input = quoted_bytes(content);
        std::string expected;
        for (const unsigned char byte : content) {
          expected.push_back(static_cast<char>(byte));
        }
        expect_string_ok(input, expected, input.size());
      };
      for (std::uint32_t lead = 0x80U; lead <= 0xFFU; ++lead) {
        const unsigned char first = static_cast<unsigned char>(lead);
        if (lead >= 0xC2U && lead <= 0xDFU) {
          expect_sequence_ok({first, 0x80});
          expect_sequence_ok({first, 0xBF});
          expect_string_failure(quoted_bytes({first, 0x7F}), 2,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, 0xC0}), 2,
                                "invalid UTF-8");
          continue;
        }
        if (lead >= 0xE0U && lead <= 0xEFU) {
          unsigned char low = 0x80;
          unsigned char high = 0xBF;
          if (lead == 0xE0U) {
            low = 0xA0;
          } else if (lead == 0xEDU) {
            high = 0x9F;
          }
          expect_sequence_ok({first, low, 0x80});
          expect_sequence_ok({first, high, 0xBF});
          if (low > 0x80U) {
            expect_string_failure(quoted_bytes({first, 0x9F, 0x80}), 2,
                                  "invalid UTF-8");
          }
          if (high < 0xBFU) {
            expect_string_failure(quoted_bytes({first, 0xA0, 0x80}), 2,
                                  "invalid UTF-8");
          }
          expect_string_failure(quoted_bytes({first, 0x7F, 0x80}), 2,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, 0xC0, 0x80}), 2,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, low, 0x7F}), 3,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, low, 0xC0}), 3,
                                "invalid UTF-8");
          continue;
        }
        if (lead >= 0xF0U && lead <= 0xF4U) {
          unsigned char low = 0x80;
          unsigned char high = 0xBF;
          if (lead == 0xF0U) {
            low = 0x90;
          } else if (lead == 0xF4U) {
            high = 0x8F;
          }
          expect_sequence_ok({first, low, 0x80, 0x80});
          expect_sequence_ok({first, high, 0xBF, 0xBF});
          if (low > 0x80U) {
            expect_string_failure(quoted_bytes({first, 0x8F, 0x80, 0x80}), 2,
                                  "invalid UTF-8");
          }
          if (high < 0xBFU) {
            expect_string_failure(quoted_bytes({first, 0x90, 0x80, 0x80}), 2,
                                  "invalid UTF-8");
          }
          expect_string_failure(quoted_bytes({first, 0x7F, 0x80, 0x80}), 2,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, 0xC0, 0x80, 0x80}), 2,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, low, 0x7F, 0x80}), 3,
                                "invalid UTF-8");
          expect_string_failure(quoted_bytes({first, low, 0x80, 0x7F}), 4,
                                "invalid UTF-8");
          continue;
        }
        expect_string_failure(quoted_bytes({first, 0x80}), 1, "invalid UTF-8");
      }
    }};

// @test lexer.literal.word_compare_offsets
[[maybe_unused]] static const registrar test_lexer_literal_word_compare_offsets{
    "lexer.literal.word_compare_offsets", [] {
      const std::string_view literals[] = {"true", "null", "false"};
      for (std::size_t offset = 0; offset <= 15; ++offset) {
        for (const std::string_view literal : literals) {
          std::string input(offset, 'x');
          input += literal;
          input += "tail";
          cursor matched{input, offset};
          check(matched.consume_literal(literal), "literal matches unaligned");
          check_eq(matched.pos, offset + literal.size());
          check_eq(matched.peek(), 't');
          for (std::size_t index = 0; index < literal.size(); ++index) {
            std::string mismatch{literal};
            mismatch[index] = static_cast<char>(mismatch[index] + 1);
            cursor rejected{input, offset};
            check(!rejected.consume_literal(mismatch),
                  "mismatch rejects unaligned literal");
            check_eq(rejected.pos, offset);
          }
          const std::string short_input = input.substr(0, offset + literal.size() - 1U);
          cursor short_cursor{short_input, offset};
          check(!short_cursor.consume_literal(literal),
                "short unaligned input rejected");
          check_eq(short_cursor.pos, offset);
        }
      }
    }};

}  // namespace
