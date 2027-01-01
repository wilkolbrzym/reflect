#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error_code;
using reflect::json::clean::canonical;
using reflect::json::clean::canonical_options;
using reflect::engine::format::duplicate_keys;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

std::string clean_ok(reflect::engine::result<std::string> value,
                     std::string_view what) {
  if (!value) {
    fail(std::string{what} + " failed: " +
         reflect::test::describe(value.error()));
  }
  return std::move(*value);
}

void expect_error(const reflect::engine::result<std::string>& value,
                  std::size_t offset, error_code code,
                  std::string_view message, std::string_view what) {
  if (value) {
    fail(std::string{what} + " unexpectedly succeeded with " +
         quote(*value));
  }
  const auto& error = value.error();
  if (error.offset != offset || error.code != code ||
      std::string_view{error.message} != message) {
    fail(std::string{what} + " wrong error: got " +
         reflect::test::describe(error) + " code " +
         std::to_string(static_cast<unsigned int>(error.code)) +
         " expected offset " + std::to_string(offset) + " code " +
         std::to_string(static_cast<unsigned int>(code)) + " message " +
         quote(message));
  }
}

std::string raw_string_document(std::string_view body) {
  std::string input;
  input.reserve(body.size() + 2);
  input.push_back('"');
  input.append(body);
  input.push_back('"');
  return input;
}

void append_reference_utf8(std::string& out, std::uint32_t codepoint) {
  if (codepoint <= 0x7FU) {
    out.push_back(static_cast<char>(codepoint));
  } else if (codepoint <= 0x7FFU) {
    out.push_back(static_cast<char>(0xC0U | (codepoint >> 6U)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else if (codepoint <= 0xFFFFU) {
    out.push_back(static_cast<char>(0xE0U | (codepoint >> 12U)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  } else {
    out.push_back(static_cast<char>(0xF0U | (codepoint >> 18U)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 12U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | ((codepoint >> 6U) & 0x3FU)));
    out.push_back(static_cast<char>(0x80U | (codepoint & 0x3FU)));
  }
}

int reference_hex_digit(unsigned char byte) {
  if (byte >= '0' && byte <= '9') {
    return static_cast<int>(byte - '0');
  }
  if (byte >= 'a' && byte <= 'f') {
    return static_cast<int>(byte - 'a' + 10);
  }
  if (byte >= 'A' && byte <= 'F') {
    return static_cast<int>(byte - 'A' + 10);
  }
  return -1;
}

std::uint32_t reference_hex4(std::string_view body, std::size_t pos) {
  std::uint32_t value = 0;
  for (std::size_t i = 0; i < 4; ++i) {
    value = (value << 4U) |
            static_cast<std::uint32_t>(
                reference_hex_digit(
                    static_cast<unsigned char>(body[pos + i])));
  }
  return value;
}

// Independent scalar decoder: converts a validated JSON string body into its
// decoded UTF-8 bytes.
std::string reference_decode(std::string_view body) {
  std::string out;
  std::size_t i = 0;
  while (i < body.size()) {
    const unsigned char byte = static_cast<unsigned char>(body[i]);
    if (byte != '\\') {
      out.push_back(body[i]);
      ++i;
      continue;
    }
    const char escaped = body[i + 1];
    i += 2;
    switch (escaped) {
      case '"':
        out.push_back('"');
        break;
      case '\\':
        out.push_back('\\');
        break;
      case '/':
        out.push_back('/');
        break;
      case 'b':
        out.push_back('\b');
        break;
      case 'f':
        out.push_back('\f');
        break;
      case 'n':
        out.push_back('\n');
        break;
      case 'r':
        out.push_back('\r');
        break;
      case 't':
        out.push_back('\t');
        break;
      case 'u': {
        std::uint32_t first = reference_hex4(body, i);
        i += 4;
        std::uint32_t codepoint = first;
        if (first >= 0xD800U && first <= 0xDBFFU) {
          const std::uint32_t second = reference_hex4(body, i + 2);
          i += 6;
          codepoint = 0x10000U + ((first - 0xD800U) << 10U) +
                      (second - 0xDC00U);
        }
        append_reference_utf8(out, codepoint);
        break;
      }
      default:
        break;
    }
  }
  return out;
}

void reference_escape_ascii(std::string& out, unsigned char byte) {
  switch (byte) {
    case 0x22U:
      out += "\\\"";
      break;
    case 0x5CU:
      out += "\\\\";
      break;
    case 0x08U:
      out += "\\b";
      break;
    case 0x0CU:
      out += "\\f";
      break;
    case 0x0AU:
      out += "\\n";
      break;
    case 0x0DU:
      out += "\\r";
      break;
    case 0x09U:
      out += "\\t";
      break;
    default:
      if (byte < 0x20U) {
        static constexpr char hex[] = "0123456789abcdef";
        out += "\\u00";
        out.push_back(hex[(byte >> 4U) & 0x0FU]);
        out.push_back(hex[byte & 0x0FU]);
      } else {
        out.push_back(static_cast<char>(byte));
      }
      break;
  }
}

void reference_unicode_escape(std::string& out, std::uint32_t unit) {
  static constexpr char hex[] = "0123456789abcdef";
  out += "\\u";
  out.push_back(hex[(unit >> 12U) & 0x0FU]);
  out.push_back(hex[(unit >> 8U) & 0x0FU]);
  out.push_back(hex[(unit >> 4U) & 0x0FU]);
  out.push_back(hex[unit & 0x0FU]);
}

// Independent scalar canonicalizer for a validated JSON string body.
std::string reference_canonical_string(std::string_view body,
                                       bool ascii_only) {
  const std::string decoded = reference_decode(body);
  std::string out;
  out.push_back('"');
  std::size_t i = 0;
  while (i < decoded.size()) {
    const unsigned char byte = static_cast<unsigned char>(decoded[i]);
    if (byte < 0x80U) {
      reference_escape_ascii(out, byte);
      ++i;
      continue;
    }
    if (!ascii_only) {
      out.push_back(decoded[i]);
      ++i;
      continue;
    }
    std::uint32_t codepoint = 0;
    std::size_t length = 1;
    if (byte >= 0xC2U && byte <= 0xDFU && i + 1 < decoded.size()) {
      codepoint = ((byte & 0x1FU) << 6U) |
                  (static_cast<unsigned char>(decoded[i + 1]) & 0x3FU);
      length = 2;
    } else if (byte >= 0xE0U && byte <= 0xEFU && i + 2 < decoded.size()) {
      codepoint = ((byte & 0x0FU) << 12U) |
                  ((static_cast<unsigned char>(decoded[i + 1]) & 0x3FU)
                   << 6U) |
                  (static_cast<unsigned char>(decoded[i + 2]) & 0x3FU);
      length = 3;
    } else if (byte >= 0xF0U && byte <= 0xF4U &&
               i + 3 < decoded.size()) {
      codepoint = ((byte & 0x07U) << 18U) |
                  ((static_cast<unsigned char>(decoded[i + 1]) & 0x3FU)
                   << 12U) |
                  ((static_cast<unsigned char>(decoded[i + 2]) & 0x3FU)
                   << 6U) |
                  (static_cast<unsigned char>(decoded[i + 3]) & 0x3FU);
      length = 4;
    } else {
      reference_unicode_escape(out, byte);
      ++i;
      continue;
    }
    if (codepoint <= 0xFFFFU) {
      reference_unicode_escape(out, codepoint);
    } else {
      const std::uint32_t adjusted = codepoint - 0x10000U;
      reference_unicode_escape(out, 0xD800U + (adjusted >> 10U));
      reference_unicode_escape(out, 0xDC00U + (adjusted & 0x3FFU));
    }
    i += length;
  }
  out.push_back('"');
  return out;
}

// @test clean.canonical.perf_escaped_strings
[[maybe_unused]] static const registrar test_canonical_perf_escapes{
    "clean.canonical.perf_escaped_strings", [] {
      const std::pair<std::string_view, std::string_view> cases[] = {
          {R"("plain")", R"("plain")"},
          {R"("a\"b")", R"("a\"b")"},
          {R"("a\\b")", R"("a\\b")"},
          {R"("a\/b")", R"("a/b")"},
          {R"("\b\f\n\r\t")", R"("\b\f\n\r\t")"},
          {R"("\u0041\u0062")", R"("Ab")"},
          {R"("\u0022\u005c\u002f")", R"("\"\\/")"},
          {R"("\u000A\u000D\u0009")", R"("\n\r\t")"},
          {R"("\u00e9\u20ac\u4e2d\u6587")", "\"\xc3\xa9\xe2\x82\xac"
                                            "\xe4\xb8\xad\xe6\x96\x87\""},
          {R"("\u00E9\u20AC")", "\"\xc3\xa9\xe2\x82\xac\""},
          {R"("\ud83d\ude00")", "\"\xf0\x9f\x98\x80\""},
          {R"("\uD83D\uDE00")", "\"\xf0\x9f\x98\x80\""},
          {R"("\u007f")", "\"\x7f\""},
          {R"("\u00a0")", "\"\xc2\xa0\""},
          {R"("\u0000\u0007\u001f")", R"("\u0000\u0007\u001f")"},
          {R"("\u0020\u0023\u005b")", "\" #[\""},
          {"\"caf\xC3\xA9 \\u20ac \\\"q\\\" \\n \"",
           "\"caf\xC3\xA9 \xe2\x82\xac \\\"q\\\" \\n \""},
          {"\"\xe2\x82\xac\\u00e9\xf0\x9f\x98\x80\"",
           "\"\xe2\x82\xac\xc3\xa9\xf0\x9f\x98\x80\""},
          {R"("\ud834\udd1e")", "\"\xf0\x9d\x84\x9e\""},
          {R"("line1\nline2\tend")", R"("line1\nline2\tend")"},
      };
      for (const auto& [document, expected] : cases) {
        const std::string input{document};
        const std::string body{
            input.substr(1, input.size() - 2)};
        check_eq(clean_ok(canonical(input), "canonical escaped"),
                 std::string{expected});
        check_eq(clean_ok(canonical(input), "canonical repeated"),
                 std::string{expected});
        check_eq(reference_canonical_string(body, false),
                 std::string{expected});
      }
    }};

// @test clean.canonical.perf_ascii_only
[[maybe_unused]] static const registrar test_canonical_perf_ascii_only{
    "clean.canonical.perf_ascii_only", [] {
      const std::pair<std::string_view, std::string_view> cases[] = {
          {R"("plain ascii")", R"("plain ascii")"},
          {"\"\xc3\xa9\"", R"("\u00e9")"},
          {"\"\xe2\x82\xac\"", R"("\u20ac")"},
          {"\"\xf0\x9f\x98\x80\"", R"("\ud83d\ude00")"},
          {R"("\u00e9")", R"("\u00e9")"},
          {R"("\u20AC")", R"("\u20ac")"},
          {R"("\ud83d\ude00")", R"("\ud83d\ude00")"},
          {R"("\u000a")", R"("\n")"},
          {R"("\u007f")", "\"\x7f\""},
          {R"("\u0080")", R"("\u0080")"},
          {R"("a\"b\\c\/d")", R"("a\"b\\c/d")"},
          {"\"A\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80\"",
           R"("A\u00e9\u20ac\ud83d\ude00")"},
          {"\"\xc4\x80\xdf\xbf\"", R"("\u0100\u07ff")"},
          {"\"\xe0\xa0\x80\"", R"("\u0800")"},
          {"\"\xef\xbf\xbf\"", R"("\uffff")"},
          {"\"\xf0\x90\x80\x80\"", R"("\ud800\udc00")"},
          {"\"\xf4\x8f\xbf\xbf\"", R"("\udbff\udfff")"},
          {"\"raw \xc3\xa9 and \\u20ac and \\n\"",
           R"("raw \u00e9 and \u20ac and \n")"},
      };
      for (const auto& [document, expected] : cases) {
        canonical_options options;
        options.ascii_only = true;
        const std::string input{document};
        const std::string body{input.substr(1, input.size() - 2)};
        check_eq(clean_ok(canonical(input, options), "ascii_only"),
                 std::string{expected});
        check_eq(clean_ok(canonical(input, options), "ascii_only repeat"),
                 std::string{expected});
        if (input.find('\\') != std::string_view::npos) {
          check_eq(reference_canonical_string(body, true),
                   std::string{expected});
        }
      }
      canonical_options options;
      options.ascii_only = true;
      check_eq(clean_ok(canonical("{\"\xc3\xa9\":1,\"z\":2}", options),
                        "ascii key"),
               std::string{"{\"z\":2,\"\\u00e9\":1}"});
      check_eq(clean_ok(canonical("[\"\xc3\xa9\",\"plain\"]", options),
                        "ascii array"),
               std::string{"[\"\\u00e9\",\"plain\"]"});
    }};

// @test clean.canonical.perf_block_boundaries
[[maybe_unused]] static const registrar test_canonical_perf_boundaries{
    "clean.canonical.perf_block_boundaries", [] {
      const std::string escape_body{
          "\\\"q\\\"-\\\\-\\/-\\n-\\t-\\u20ac-\\ud83d\\ude00-\xc3\xa9"};

      for (std::size_t pad = 0; pad <= 130; ++pad) {
        for (const std::size_t tail :
             {std::size_t{0}, std::size_t{1}, std::size_t{2},
              std::size_t{31}, std::size_t{63}, std::size_t{64},
              std::size_t{65}}) {
          std::string body;
          body.append(pad, 'a');
          body += escape_body;
          body.append(tail, 'b');
          const std::string document = raw_string_document(body);
          const std::string expected_body =
              std::string(pad, 'a') +
              "\\\"q\\\"-\\\\-/-\\n-\\t-\xe2\x82\xac-\xf0\x9f\x98\x80-"
              "\xc3\xa9" +
              std::string(tail, 'b');
          const std::string expected =
              "\"" + expected_body + "\"";
          check_eq(clean_ok(canonical(document), "boundary raw"),
                   expected);
          check_eq(reference_canonical_string(body, false), expected);

          canonical_options ascii_options;
          ascii_options.ascii_only = true;
          const std::string expected_ascii_body =
              std::string(pad, 'a') +
              "\\\"q\\\"-\\\\-/-\\n-\\t-\\u20ac-\\ud83d\\ude00-\\u00e9" +
              std::string(tail, 'b');
          const std::string expected_ascii =
              "\"" + expected_ascii_body + "\"";
          check_eq(
              clean_ok(canonical(document, ascii_options), "boundary ascii"),
              expected_ascii);
          check_eq(reference_canonical_string(body, true), expected_ascii);
        }
      }

      const std::string raw_utf8{"\xc3\xa9\xe2\x82\xac\xf0\x9f\x98\x80"};
      for (std::size_t pad = 0; pad <= 130; ++pad) {
        std::string body;
        body.append(pad, 'x');
        body += raw_utf8;
        body.append(pad % 5, 'y');
        const std::string document = raw_string_document(body);
        check_eq(clean_ok(canonical(document), "raw utf8 kept"),
                 document);
        canonical_options ascii_options;
        ascii_options.ascii_only = true;
        const std::string expected =
            "\"" + std::string(pad, 'x') +
            "\\u00e9\\u20ac\\ud83d\\ude00" +
            std::string(pad % 5, 'y') + "\"";
        check_eq(
            clean_ok(canonical(document, ascii_options), "raw utf8 ascii"),
            expected);
      }
    }};

// @test clean.canonical.perf_long_plain_runs
[[maybe_unused]] static const registrar test_canonical_perf_long_runs{
    "clean.canonical.perf_long_plain_runs", [] {
      const std::size_t lengths[] = {
          0,    1,    2,    7,    8,    15,   16,   31,
          32,   47,   48,   63,   64,   65,   127,  128,
          129,  191,  192,  193,  255,  256,  257,  511,
          512,  513,  1023, 2048,
      };
      for (const std::size_t length : lengths) {
        std::string body(length, 'z');
        const std::string document = raw_string_document(body);
        check_eq(clean_ok(canonical(document), "plain long"), document);
        canonical_options ascii_options;
        ascii_options.ascii_only = true;
        check_eq(clean_ok(canonical(document, ascii_options), "plain ascii"),
                 document);

        std::string escaped = body;
        escaped.push_back('\\');
        escaped.push_back('n');
        escaped.append(length % 3, 'q');
        const std::string escaped_doc = raw_string_document(escaped);
        const std::string expected =
            "\"" + std::string(length, 'z') + "\\n" +
            std::string(length % 3, 'q') + "\"";
        check_eq(clean_ok(canonical(escaped_doc), "plain plus escape"),
                 expected);
        check_eq(clean_ok(canonical(escaped_doc, ascii_options),
                          "plain plus escape ascii"),
                 expected);
      }

      std::string large;
      for (int i = 0; i < 256; ++i) {
        large += "plain-run-";
        if (i % 7 == 0) {
          large += "\\\"esc\\\"";
        }
        if (i % 11 == 0) {
          large += "\\u20ac";
        }
        if (i % 13 == 0) {
          large += "\xc3\xa9";
        }
        large += "\\n";
      }
      const std::string document = raw_string_document(large);
      const std::string first = clean_ok(canonical(document), "large");
      const std::string second =
          clean_ok(canonical(first), "large idempotent");
      check_eq(second, first);
      check_eq(reference_canonical_string(large, false), first);
      canonical_options ascii_options;
      ascii_options.ascii_only = true;
      const std::string ascii =
          clean_ok(canonical(document, ascii_options), "large ascii");
      check_eq(reference_canonical_string(large, true), ascii);
      check_eq(clean_ok(canonical(ascii, ascii_options), "ascii idempotent"),
               ascii);
      auto parsed = reflect::json::parse(first);
      check(parsed.has_value(), "large output parses");
      if (parsed) {
        check_eq(parsed->root().as_string(), reference_decode(large));
      }
    }};

// @test clean.canonical.perf_control_characters
[[maybe_unused]] static const registrar test_canonical_perf_controls{
    "clean.canonical.perf_control_characters", [] {
      for (std::uint32_t value = 0; value < 0x20U; ++value) {
        static constexpr char digits[] = "0123456789abcdef";
        std::string document{"\"\\u00"};
        document.push_back(digits[(value >> 4U) & 0x0FU]);
        document.push_back(digits[value & 0x0FU]);
        document.push_back('"');

        std::string expected{"\""};
        switch (value) {
          case 0x08U:
            expected += "\\b";
            break;
          case 0x0AU:
            expected += "\\n";
            break;
          case 0x0CU:
            expected += "\\f";
            break;
          case 0x0DU:
            expected += "\\r";
            break;
          case 0x09U:
            expected += "\\t";
            break;
          default:
            expected += "\\u00";
            expected.push_back(digits[(value >> 4U) & 0x0FU]);
            expected.push_back(digits[value & 0x0FU]);
            break;
        }
        expected.push_back('"');
        check_eq(clean_ok(canonical(document), "control"), expected);
        canonical_options ascii_options;
        ascii_options.ascii_only = true;
        check_eq(clean_ok(canonical(document, ascii_options),
                          "control ascii"),
                 expected);
        check_eq(reference_canonical_string(document.substr(1, document.size() - 2), false),
                 expected);
      }
    }};

// @test clean.canonical.perf_error_diagnostics
[[maybe_unused]] static const registrar test_canonical_perf_errors{
    "clean.canonical.perf_error_diagnostics", [] {
      expect_error(canonical("\"\\u12zz\""), 5, error_code::invalid_escape,
                   "invalid hex digit in \\u escape", "bad hex digit");
      expect_error(canonical("\"\\q\""), 1, error_code::invalid_escape,
                   "invalid escape sequence", "bad escape");
      expect_error(canonical("\"\\u12\""), 3, error_code::invalid_escape,
                   "incomplete \\u escape", "short unicode escape");
      expect_error(canonical("\"\\ud800\""), 1, error_code::invalid_escape,
                   "missing low surrogate in \\u escape", "lone high");
      expect_error(canonical("\"\\udc00\""), 1, error_code::invalid_escape,
                   "unexpected low surrogate in \\u escape", "lone low");
      expect_error(canonical("\"\\ud800\\u0041\""), 1,
                   error_code::invalid_escape,
                   "invalid low surrogate in \\u escape", "bad low");
      expect_error(canonical("\"a\x01\""), 2, error_code::invalid_string,
                   "invalid control character in string", "raw control");
      expect_error(canonical("\"a\\n\x01\""), 4, error_code::invalid_string,
                   "invalid control character in string", "escaped control");
      expect_error(canonical("\"\xff\""), 1, error_code::invalid_utf8,
                   "invalid UTF-8 sequence", "bad utf8 lead");
      expect_error(canonical("\"\xc3\x28\""), 1, error_code::invalid_utf8,
                   "invalid UTF-8 sequence", "bad utf8 continuation");
      expect_error(canonical("\"a\\n\xc3\x28\""), 4,
                   error_code::invalid_utf8, "invalid UTF-8 sequence",
                   "bad utf8 after escape");
      expect_error(canonical("\"\\u0000\xed\xa0\x80\""), 7,
                   error_code::invalid_utf8, "invalid UTF-8 sequence",
                   "utf8 surrogate bytes");
      const std::string large_bad =
          "\"prefix-" + std::string(200, 'a') + "\\u12zz\"";
      expect_error(canonical(large_bad), 212, error_code::invalid_escape,
                   "invalid hex digit in \\u escape",
                   "bad hex in long string");
    }};

// @test clean.canonical.perf_duplicate_keys
[[maybe_unused]] static const registrar test_canonical_perf_duplicates{
    "clean.canonical.perf_duplicate_keys", [] {
      check_eq(clean_ok(canonical(R"({"\u0062":1,"a":2})"), "escaped key"),
               std::string{R"({"a":2,"b":1})"});
      check_eq(clean_ok(canonical(R"({"a\/b":1,"a~b":2})"), "slash key"),
               std::string{R"({"a/b":1,"a~b":2})"});
      check_eq(clean_ok(canonical(R"({"\u00e9":1,"e":2})"), "unicode key"),
               std::string{"{\"e\":2,\"\xc3\xa9\":1}"});
      check_eq(clean_ok(canonical(R"({"a":1,"\u0061":2})"), "escaped dup"),
               std::string{R"({"a":2})"});
      check_eq(clean_ok(canonical(R"({"a":1,"a":2,"\u0061":3})"),
                        "escaped dup last"),
               std::string{R"({"a":3})"});
      check_eq(clean_ok(canonical(R"({"\u0061":1,"a":2})"), "key duplicate"),
               std::string{R"({"a":2})"});

      canonical_options ascii_options;
      ascii_options.ascii_only = true;
      check_eq(clean_ok(canonical(R"({"\u00e9":1,"e":2})", ascii_options),
                        "unicode key ascii"),
               std::string{R"({"e":2,"\u00e9":1})"});
      check_eq(clean_ok(canonical("{\"\xc3\xa9\":1,\"e\":2}", ascii_options),
                        "raw unicode key ascii"),
               std::string{R"({"e":2,"\u00e9":1})"});

      canonical_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      check_eq(clean_ok(canonical(R"({"a":1,"\u0061":2})", first_options),
                        "first wins escaped"),
               std::string{R"({"a":1})"});

      canonical_options reject_options;
      reject_options.duplicates = duplicate_keys::reject;
      const std::string duplicate_input{R"({"\u0061":1,"a":2})"};
      const std::size_t second_key = duplicate_input.find("\"a\"");
      expect_error(canonical(duplicate_input, reject_options), second_key,
                   error_code::duplicate_key, "duplicate object key",
                   "reject escaped duplicate");
      check_eq(clean_ok(canonical(R"({"\u0061":1,"b":2})", reject_options),
                        "reject unique escaped"),
               std::string{R"({"a":1,"b":2})"});

      check_eq(clean_ok(canonical(R"({"b":{"\u0064":1,"c":2},"a":null})"),
                        "nested escaped order"),
               std::string{R"({"a":null,"b":{"c":2,"d":1}})"});
    }};

// @test clean.canonical.perf_reused_calls
[[maybe_unused]] static const registrar test_canonical_perf_reused{
    "clean.canonical.perf_reused_calls", [] {
      const std::string inputs[] = {
          R"({"b":[1.0,{"d":true,"c":null}],"a":"\u0041"})",
          R"([1e2,-0.0,"\u00e9","\/"])",
          R"({"x":{"y":{"z":[3,2,1]}}})",
          R"("a\"b\\c\n\u20ac\ud83d\ude00")",
          "{\"\xc3\xa9\":[true,false,null],\"z\":\"\xe2\x82\xac\"}",
      };
      for (const std::string& input : inputs) {
        const std::string first = clean_ok(canonical(input), "first call");
        for (int repeat = 0; repeat < 32; ++repeat) {
          check_eq(clean_ok(canonical(input), "repeat call"), first);
        }
        const std::string second =
            clean_ok(canonical(first), "idempotent call");
        check_eq(second, first);
        auto parsed_input = reflect::json::parse(input);
        auto parsed_output = reflect::json::parse(first);
        check(parsed_input.has_value() && parsed_output.has_value(),
              "inputs and outputs parse");
        if (parsed_input && parsed_output) {
          check_eq(parsed_output->root().type(),
                   parsed_input->root().type());
        }
      }

      std::string body;
      for (int i = 0; i < 64; ++i) {
        body += "segment-";
        body += std::to_string(i);
        body += "-\\\"quoted\\\"-\\\\-\\n-\\u00e9-\xc3\xa9-";
      }
      const std::string document = raw_string_document(body);
      const std::string expected = reference_canonical_string(body, false);
      for (int repeat = 0; repeat < 8; ++repeat) {
        check_eq(clean_ok(canonical(document), "mixed repeated"), expected);
      }
      canonical_options ascii_options;
      ascii_options.ascii_only = true;
      const std::string expected_ascii =
          reference_canonical_string(body, true);
      for (int repeat = 0; repeat < 8; ++repeat) {
        check_eq(clean_ok(canonical(document, ascii_options),
                          "mixed ascii repeated"),
                 expected_ascii);
      }
    }};

// @test clean.canonical.perf_large_output
[[maybe_unused]] static const registrar test_canonical_perf_large_output{
    "clean.canonical.perf_large_output", [] {
      std::string mixed;
      for (int i = 0; i < 2000; ++i) {
        mixed += "chunk-";
        mixed += std::to_string(i);
        mixed += "-\\\"q\\\"-\\\\-\\/-\\n-\\t-\\u20ac-\xc3\xa9-";
      }
      const std::string document = raw_string_document(mixed);
      const std::string expected = reference_canonical_string(mixed, false);
      check(expected.size() > 32768, "expected output spans buffer chunks");
      const std::string output = clean_ok(canonical(document), "mixed");
      check_eq(output, expected);
      check_eq(clean_ok(canonical(output), "mixed idempotent"), expected);
      auto parsed = reflect::json::parse(output);
      check(parsed.has_value(), "large output parses");
      if (parsed) {
        check_eq(parsed->root().as_string(), reference_decode(mixed));
      }
      canonical_options ascii_options;
      ascii_options.ascii_only = true;
      const std::string expected_ascii =
          reference_canonical_string(mixed, true);
      check(expected_ascii.size() > 65536,
            "ascii expected output spans buffer chunks");
      const std::string ascii =
          clean_ok(canonical(document, ascii_options), "mixed ascii");
      check_eq(ascii, expected_ascii);
      check_eq(clean_ok(canonical(ascii, ascii_options), "ascii idempotent"),
               expected_ascii);

      const std::string plain(40000, 'p');
      const std::string plain_document = raw_string_document(plain);
      check_eq(clean_ok(canonical(plain_document), "plain large"),
               plain_document);
      check_eq(clean_ok(canonical(plain_document, ascii_options),
                        "plain large ascii"),
               plain_document);
    }};

// @test clean.canonical.perf_buffer_rollback
[[maybe_unused]] static const registrar test_canonical_perf_buffer_rollback{
    "clean.canonical.perf_buffer_rollback", [] {
      using reflect::json::clean::detail::canonical_buffer;
      {
        canonical_buffer buffer;
        buffer.append("abc", 3);
        buffer.push_back('d');
        check_eq(buffer.size(), std::size_t{4});
        std::string large(20000, 'L');
        buffer.append(large.data(), large.size());
        buffer.push_back('x');
        check_eq(buffer.size(), std::size_t{20005});
        buffer.resize(20004);
        const std::string finished = buffer.finish();
        check_eq(finished, std::string{"abcd"} + large);
      }
      {
        canonical_buffer buffer;
        std::string first(10000, 'a');
        std::string second(8000, 'b');
        buffer.append(first.data(), first.size());
        buffer.append(second.data(), second.size());
        check_eq(buffer.size(), std::size_t{18000});
        buffer.resize(12000);
        check_eq(buffer.size(), std::size_t{12000});
        const std::string finished = buffer.finish();
        check_eq(finished, first + std::string(2000, 'b'));
      }
      {
        canonical_buffer buffer;
        std::string first(10000, 'a');
        std::string second(8000, 'b');
        buffer.append(first.data(), first.size());
        buffer.append(second.data(), second.size());
        buffer.resize(5000);
        check_eq(buffer.size(), std::size_t{5000});
        const std::string finished = buffer.finish();
        check_eq(finished, std::string(5000, 'a'));
      }
      {
        canonical_buffer buffer;
        buffer.append("", 0);
        buffer.push_back('z');
        check_eq(buffer.size(), std::size_t{1});
        check_eq(buffer.finish(), std::string{"z"});
      }
    }};

}  // namespace
