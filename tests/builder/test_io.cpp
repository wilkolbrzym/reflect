#include <atomic>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include <source_location>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

import reflect;
import reflect.test.harness;

namespace engine = reflect::engine;

using reflect::engine::document;
using reflect::engine::error_code;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::write_options;
using reflect::json::io::parse_file;
using reflect::json::io::read_text_file;
using reflect::json::io::write_file;
using reflect::json::io::write_text_file;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

void check(bool condition,
           std::source_location location = std::source_location::current()) {
  reflect::test::check(condition, "condition", location);
}

namespace fs = std::filesystem;

long process_identifier() noexcept {
#if defined(_WIN32)
  return static_cast<long>(::_getpid());
#else
  return static_cast<long>(::getpid());
#endif
}

std::string next_temp_stem(std::string_view prefix) {
  static std::atomic<std::uint64_t> counter{0};
  const std::uint64_t sequence =
      counter.fetch_add(1, std::memory_order_relaxed);
  return std::string{prefix} + "_" +
         std::to_string(process_identifier()) + "_" +
         std::to_string(sequence);
}

fs::path create_unique_directory(const fs::path& base,
                                 std::string_view stem) {
  const std::string name{stem};
  for (std::size_t attempt = 0; attempt < 1024; ++attempt) {
    const fs::path candidate =
        attempt == 0 ? base / name
                     : base / (name + "_" + std::to_string(attempt));
    std::error_code error;
    if (fs::create_directory(candidate, error)) {
      return candidate;
    }
    if (error) {
      fail("cannot create temporary directory '" + candidate.string() +
           "': " + error.message());
    }
  }
  fail("cannot create unique temporary directory '" + name + "' under '" +
       base.string() + "'");
}

struct temp_dir {
  fs::path path;

  temp_dir()
      : path(create_unique_directory(fs::temp_directory_path(),
                                     next_temp_stem("reflect_io"))) {}

  ~temp_dir() {
    std::error_code error;
    static_cast<void>(fs::remove_all(path, error));
  }

  temp_dir(const temp_dir&) = delete;
  temp_dir& operator=(const temp_dir&) = delete;

  fs::path file(std::string_view name) const {
    return path / std::string{name};
  }
};

template <class T>
void expect_io_failure(const engine::result<T>& value,
                       std::string_view fragment) {
  if (value) {
    fail("expected I/O failure containing " + quote(fragment));
  }
  check_eq(value.error().code, error_code::custom);
  check(value.error().message.find(fragment) != std::string::npos);
}

document parse_ok(std::string_view input) {
  auto parsed = reflect::json::parse(input);
  if (!parsed) {
    fail("expected parse success for " + quote(input) + " but got " +
         reflect::test::describe(parsed.error()));
  }
  return std::move(*parsed);
}

void expect_same_parse_error(std::string_view input,
                             const parse_options& options,
                             const engine::error& actual) {
  auto direct = reflect::json::parser::parse(input, options);
  if (direct) {
    fail("expected direct parser failure for " + quote(input));
  }
  const engine::error& expected = direct.error();
  check_eq(actual.code, expected.code);
  check_eq(actual.offset, expected.offset);
  check_eq(actual.message, expected.message);
  check_eq(actual.line, expected.line);
  check_eq(actual.column, expected.column);
}

// @test io.text_file.binary_roundtrip
[[maybe_unused]] static const registrar test_io_text_file_binary_roundtrip{
    "io.text_file.binary_roundtrip", [] {
      const temp_dir dir;
      const fs::path path = dir.file("bytes.bin");
      std::string content;
      for (int index = 0; index < 1024; ++index) {
        content.push_back(static_cast<char>(index % 256));
      }
      content += "\n\xFF\xFE\x00" "trailing";
      auto written = write_text_file(path, content);
      if (!written) {
        fail("write_text_file failed: " +
             reflect::test::describe(written.error()));
      }
      auto read = read_text_file(path);
      if (!read) {
        fail("read_text_file failed: " +
             reflect::test::describe(read.error()));
      }
      check_eq(*read, content);
      check_eq(read->size(), content.size());
    }};

// @test io.text_file.buffer_boundaries
[[maybe_unused]] static const registrar test_io_text_file_buffer_boundaries{
    "io.text_file.buffer_boundaries", [] {
      const temp_dir dir;
      const fs::path path = dir.file("sizes.bin");
      const std::size_t sizes[] = {
          0U, 1U, 2U, 4095U, 8191U, 8192U, 8193U, 16384U, 20000U};
      for (const std::size_t size : sizes) {
        std::string content;
        content.reserve(size);
        for (std::size_t index = 0; index < size; ++index) {
          content.push_back(static_cast<char>((index * 37U) % 251U));
        }
        auto written = write_text_file(path, content);
        check(written.has_value());
        auto read = read_text_file(path);
        check(read.has_value());
        check_eq(read->size(), size);
        check_eq(*read, content);
      }
    }};

// @test io.write_text_file.truncates_existing
[[maybe_unused]] static const registrar test_io_write_text_file_truncates_existing{
    "io.write_text_file.truncates_existing", [] {
      const temp_dir dir;
      const fs::path path = dir.file("truncate.txt");
      check(write_text_file(path, "first longer payload").has_value());
      check(write_text_file(path, "short").has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, std::string{"short"});
      check(write_text_file(path, std::string_view{}).has_value());
      auto empty = read_text_file(path);
      check(empty.has_value());
      check(empty->empty());
    }};

// @test io.read_text_file.missing_and_directory
[[maybe_unused]] static const registrar test_io_read_text_file_missing_and_directory{
    "io.read_text_file.missing_and_directory", [] {
      const temp_dir dir;
      const fs::path missing = dir.file("no_such_file.json");
      auto read_missing = read_text_file(missing);
      expect_io_failure(read_missing, "file does not exist");
      check(read_missing.error().message.find(missing.string()) !=
            std::string::npos);

      auto read_directory = read_text_file(dir.path);
      expect_io_failure(read_directory, "path is a directory");
      check(read_directory.error().message.find(dir.path.string()) !=
            std::string::npos);
    }};

// @test io.write_text_file.errors
[[maybe_unused]] static const registrar test_io_write_text_file_errors{
    "io.write_text_file.errors", [] {
      const temp_dir dir;
      auto to_directory = write_text_file(dir.path, "payload");
      expect_io_failure(to_directory, "cannot open file");
      check(to_directory.error().message.find(dir.path.string()) !=
            std::string::npos);

      const fs::path orphan = dir.file("missing_parent/file.txt");
      auto missing_parent = write_text_file(orphan, "payload");
      expect_io_failure(missing_parent, "cannot open file");
      check(missing_parent.error().message.find(orphan.string()) !=
            std::string::npos);
    }};

// @test io.parse_file.basic_roundtrip
[[maybe_unused]] static const registrar test_io_parse_file_basic_roundtrip{
    "io.parse_file.basic_roundtrip", [] {
      const temp_dir dir;
      const fs::path path = dir.file("data.json");
      const std::string source =
          "{\n  \"name\": \"Alice\",\n  \"score\": 9.5,\n"
          "  \"tags\": [true, null, 3],\n  \"note\": \"line\\n\"\n}\n";
      check(write_text_file(path, source).has_value());
      auto parsed = parse_file(path);
      if (!parsed) {
        fail("parse_file failed: " +
             reflect::test::describe(parsed.error()));
      }
      const document& doc = *parsed;
      check(doc.root().is_object());
      check_eq(doc.root()["name"].as_string(), std::string_view{"Alice"});
      check_eq(doc.root()["score"].as_double(), 9.5);
      check_eq(doc.root()["tags"].size(), std::size_t{3});
      check(doc.root()["tags"][0].as_bool());
      check(doc.root()["tags"][1].is_null());
      check_eq(doc.root()["tags"][2].as_int64(), std::int64_t{3});
      check_eq(doc.root()["note"].as_string(), std::string_view{"line\n"});
      check_eq(
          reflect::json::stringify(doc),
          std::string{
              R"json({"name":"Alice","score":9.5,"tags":[true,null,3],"note":"line\n"})json"});
    }};

// @test io.parse_file.empty_file
[[maybe_unused]] static const registrar test_io_parse_file_empty_file{
    "io.parse_file.empty_file", [] {
      const temp_dir dir;
      const fs::path path = dir.file("empty.json");
      check(write_text_file(path, std::string_view{}).has_value());
      auto parsed = parse_file(path);
      if (parsed) {
        fail("expected empty file parse failure");
      }
      check_eq(parsed.error().code, error_code::unexpected_eof);
      check_eq(std::string_view{parsed.error().message},
               std::string_view{"unexpected end of input"});
      check_eq(parsed.error().offset, std::size_t{0});
      expect_same_parse_error("", parse_options{}, parsed.error());
    }};

// @test io.parse_file.missing_and_directory
[[maybe_unused]] static const registrar test_io_parse_file_missing_and_directory{
    "io.parse_file.missing_and_directory", [] {
      const temp_dir dir;
      const fs::path missing = dir.file("absent.json");
      auto parsed_missing = parse_file(missing);
      expect_io_failure(parsed_missing, "file does not exist");
      check(parsed_missing.error().message.find(missing.string()) !=
            std::string::npos);

      auto parsed_directory = parse_file(dir.path);
      expect_io_failure(parsed_directory, "path is a directory");
      check(parsed_directory.error().message.find(dir.path.string()) !=
            std::string::npos);
    }};

// @test io.parse_file.malformed_matches_parser
[[maybe_unused]] static const registrar test_io_parse_file_malformed_matches_parser{
    "io.parse_file.malformed_matches_parser", [] {
      const temp_dir dir;
      const fs::path path = dir.file("broken.json");
      const std::string truncated = "{\"a\": [1,";
      check(write_text_file(path, truncated).has_value());
      auto first = parse_file(path);
      if (first) {
        fail("expected truncated parse failure");
      }
      check_eq(first.error().code, error_code::unexpected_eof);
      check_eq(first.error().line, std::uint32_t{1});
      expect_same_parse_error(truncated, parse_options{}, first.error());

      auto second = parse_file(path);
      check(!second.has_value());
      check_eq(second.error().code, first.error().code);
      check_eq(second.error().message, first.error().message);
      check_eq(second.error().offset, first.error().offset);

      const std::string syntax = "{\"a\" 1}";
      check(write_text_file(path, syntax).has_value());
      auto bad = parse_file(path);
      if (bad) {
        fail("expected syntax parse failure");
      }
      check_eq(bad.error().code, error_code::syntax);
      check_eq(bad.error().offset, std::size_t{5});
      expect_same_parse_error(syntax, parse_options{}, bad.error());
    }};

// @test io.parse_file.options_forwarded
[[maybe_unused]] static const registrar test_io_parse_file_options_forwarded{
    "io.parse_file.options_forwarded", [] {
      const temp_dir dir;
      const fs::path duplicates_path = dir.file("duplicates.json");
      const std::string duplicates = R"json({"a":1,"a":2})json";
      check(write_text_file(duplicates_path, duplicates).has_value());

      auto defaulted = parse_file(duplicates_path);
      check(defaulted.has_value());
      check_eq(defaulted->root()["a"].as_int64(), std::int64_t{2});
      check_eq(defaulted->root().size(), std::size_t{1});

      parse_options reject;
      reject.duplicates = duplicate_keys::reject;
      auto rejected = parse_file(duplicates_path, reject);
      if (rejected) {
        fail("expected duplicate rejection");
      }
      check_eq(rejected.error().code, error_code::duplicate_key);
      expect_same_parse_error(duplicates, reject, rejected.error());

      parse_options first;
      first.duplicates = duplicate_keys::first_wins;
      auto kept = parse_file(duplicates_path, first);
      check(kept.has_value());
      check_eq(kept->root()["a"].as_int64(), std::int64_t{1});

      const fs::path depth_path = dir.file("depth.json");
      const std::string nested = R"json({"a":{"b":1}})json";
      check(write_text_file(depth_path, nested).has_value());
      parse_options shallow;
      shallow.max_depth = 1;
      auto too_deep = parse_file(depth_path, shallow);
      if (too_deep) {
        fail("expected max_depth failure");
      }
      check_eq(too_deep.error().code, error_code::max_depth);
      expect_same_parse_error(nested, shallow, too_deep.error());

      const fs::path trailing_path = dir.file("trailing.json");
      const std::string trailing = "1 2";
      check(write_text_file(trailing_path, trailing).has_value());
      auto trailing_default = parse_file(trailing_path);
      check(!trailing_default.has_value());
      check_eq(trailing_default.error().code, error_code::trailing_data);
      parse_options allow;
      allow.allow_trailing = true;
      auto allowed = parse_file(trailing_path, allow);
      check(allowed.has_value());
      check_eq(allowed->root().as_int64(), std::int64_t{1});

      const fs::path utf_path = dir.file("utf.json");
      const std::string invalid = "{\"s\":\"\xFF\"}";
      check(write_text_file(utf_path, invalid).has_value());
      auto strict_utf = parse_file(utf_path);
      check(!strict_utf.has_value());
      check_eq(strict_utf.error().code, error_code::invalid_utf8);
      parse_options lax;
      lax.validate_utf8 = false;
      auto lax_utf = parse_file(utf_path, lax);
      check(lax_utf.has_value());
      check_eq(lax_utf->root()["s"].as_string(), std::string_view{"\xFF"});
    }};

// @test io.write_file.document_roundtrip
[[maybe_unused]] static const registrar test_io_write_file_document_roundtrip{
    "io.write_file.document_roundtrip", [] {
      const temp_dir dir;
      const fs::path path = dir.file("document.json");
      const document doc = parse_ok(
          R"json({"b":2,"a":[1,true,null],"text":"line\nquote\"","u":"\u00e9"})json");
      check(write_file(path, doc).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, reflect::json::stringify(doc));
      check(read->find('\n') == std::string::npos);

      auto parsed = parse_file(path);
      check(parsed.has_value());
      check_eq(reflect::json::stringify(*parsed),
               reflect::json::stringify(doc));
      check_eq(parsed->root().key_at(0), std::string_view{"b"});
      check_eq(parsed->root()["a"].size(), std::size_t{3});
      check(parsed->root()["a"][1].as_bool());
      check(parsed->root()["a"][2].is_null());
      check_eq(parsed->root()["text"].as_string(),
               std::string_view{"line\nquote\""});
      check_eq(parsed->root()["u"].as_string(), std::string_view{"\xC3\xA9"});

      // Writing twice is deterministic and overwrite truncates.
      check(write_file(path, doc).has_value());
      auto again = read_text_file(path);
      check(again.has_value());
      check_eq(*again, *read);

      const document shorter = parse_ok(R"json([1])json");
      check(write_file(path, shorter).has_value());
      auto truncated = read_text_file(path);
      check(truncated.has_value());
      check_eq(*truncated, std::string{"[1]"});
    }};

// @test io.write_file.value_with_options
[[maybe_unused]] static const registrar test_io_write_file_value_with_options{
    "io.write_file.value_with_options", [] {
      const temp_dir dir;
      const fs::path path = dir.file("pretty.json");
      const document doc = parse_ok(
          R"json({"b":"\u00e9","a":1,"list":[2,3]})json");
      write_options options;
      options.pretty = true;
      options.indent = 4;
      options.sort_keys = true;
      options.escape_non_ascii = true;
      options.trailing_newline = true;
      check(write_file(path, doc.root(), options).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      const std::string expected =
          "{\n"
          "    \"a\": 1,\n"
          "    \"b\": \"\\u00e9\",\n"
          "    \"list\": [\n"
          "        2,\n"
          "        3\n"
          "    ]\n"
          "}\n";
      check_eq(*read, expected);
      check_eq(reflect::json::stringify(doc.root(), options), expected);
      auto parsed = parse_file(path);
      check(parsed.has_value());
      check_eq(reflect::json::stringify(*parsed),
               std::string{"{\"a\":1,\"b\":\"\xC3\xA9\",\"list\":[2,3]}"});
    }};

// @test io.write_file.errors
[[maybe_unused]] static const registrar test_io_write_file_errors{
    "io.write_file.errors", [] {
      const temp_dir dir;
      const document doc = parse_ok("[1]");
      auto to_directory = write_file(dir.path, doc);
      expect_io_failure(to_directory, "cannot open file");
      check(to_directory.error().message.find(dir.path.string()) !=
            std::string::npos);

      const fs::path orphan = dir.file("no_such_dir/doc.json");
      auto missing_parent = write_file(orphan, doc.root());
      expect_io_failure(missing_parent, "cannot open file");
      check(missing_parent.error().message.find(orphan.string()) !=
            std::string::npos);
    }};

// @test io.write_file.value_and_document_match
[[maybe_unused]] static const registrar test_io_write_file_value_and_document_match{
    "io.write_file.value_and_document_match", [] {
      const temp_dir dir;
      const fs::path doc_path = dir.file("doc.json");
      const fs::path value_path = dir.file("value.json");
      const document doc =
          parse_ok(R"json({"z":1,"a":{"b":[true,false,null,"x"]}})json");
      write_options options;
      options.pretty = true;
      options.sort_keys = true;
      check(write_file(doc_path, doc, options).has_value());
      check(write_file(value_path, doc.root(), options).has_value());
      auto doc_text = read_text_file(doc_path);
      auto value_text = read_text_file(value_path);
      check(doc_text.has_value());
      check(value_text.has_value());
      check_eq(*doc_text, *value_text);
      check_eq(reflect::json::stringify(doc, options), *doc_text);
    }};

// @test io.roundtrip.builder_document
[[maybe_unused]] static const registrar test_io_roundtrip_builder_document{
    "io.roundtrip.builder_document", [] {
      const temp_dir dir;
      const fs::path path = dir.file("built.json");
      reflect::json::builder built;
      built.begin_object()
          .key("title")
          .string("report \"2026\"\n")
          .key("values")
          .begin_array()
          .integer(-1)
          .number(2.5)
          .boolean(false)
          .null()
          .end_array()
          .key("nested")
          .begin_object()
          .key("unicode")
          .string("\xF0\x9F\x98\x80")
          .key("empty")
          .begin_array()
          .end_array()
          .end_object()
          .end_object();
      auto text = built.str();
      if (!text) {
        fail("builder str failed: " +
             reflect::test::describe(text.error()));
      }
      check(write_text_file(path, *text).has_value());
      auto parsed = parse_file(path);
      if (!parsed) {
        fail("parse_file failed: " +
             reflect::test::describe(parsed.error()));
      }
      check_eq(reflect::json::stringify(*parsed), *text);
      check_eq(parsed->root()["title"].as_string(),
               std::string_view{"report \"2026\"\n"});
      check_eq(parsed->root()["values"].size(), std::size_t{4});
      check_eq(parsed->root()["values"][0].as_int64(), std::int64_t{-1});
      check_eq(parsed->root()["values"][1].as_double(), 2.5);
      check(!parsed->root()["values"][2].as_bool());
      check(parsed->root()["values"][3].is_null());
      check_eq(parsed->root()["nested"]["unicode"].as_string(),
               std::string_view{"\xF0\x9F\x98\x80"});
      check_eq(parsed->root()["nested"]["empty"].size(), std::size_t{0});

      const fs::path copy_path = dir.file("copy.json");
      check(write_file(copy_path, *parsed).has_value());
      auto copied = read_text_file(copy_path);
      check(copied.has_value());
      check_eq(*copied, *text);
    }};

// @test io.utf8_file.preserves_content
[[maybe_unused]] static const registrar test_io_utf8_file_preserves_content{
    "io.utf8_file.preserves_content", [] {
      const temp_dir dir;
      const fs::path path = dir.file("utf8.json");
      const std::string content =
          "{\"text\":\"za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87\","
          "\"emoji\":\"\xF0\x9F\x98\x80\"}";
      check(write_text_file(path, content).has_value());
      auto parsed = parse_file(path);
      check(parsed.has_value());
      check_eq(parsed->root()["text"].as_string(),
               std::string_view{"za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87"});
      check_eq(parsed->root()["emoji"].as_string(),
               std::string_view{"\xF0\x9F\x98\x80"});
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, content);
    }};

// @test io.error.messages_are_stable
[[maybe_unused]] static const registrar test_io_error_messages_are_stable{
    "io.error.messages_are_stable", [] {
      const temp_dir dir;
      const fs::path missing = dir.file("missing.json");
      auto first = read_text_file(missing);
      auto second = read_text_file(missing);
      if (first || second) {
        fail("expected missing file failures");
      }
      check_eq(first.error().code, error_code::custom);
      check_eq(second.error().code, first.error().code);
      check_eq(second.error().message, first.error().message);
      check_eq(first.error().offset, std::size_t{0});
      check(first.error().line == 0U);
      check(first.error().column == 0U);

      const fs::path path = dir.file("bad.json");
      check(write_text_file(path, "{").has_value());
      auto parsed_first = parse_file(path);
      auto parsed_second = parse_file(path);
      if (parsed_first || parsed_second) {
        fail("expected malformed file failures");
      }
      check_eq(parsed_first.error().code, parsed_second.error().code);
      check_eq(parsed_first.error().message, parsed_second.error().message);
      check_eq(parsed_first.error().offset, parsed_second.error().offset);
    }};

// @test io.text_file.crlf_and_trailing_whitespace
[[maybe_unused]] static const registrar test_io_text_file_crlf_and_trailing_whitespace{
    "io.text_file.crlf_and_trailing_whitespace", [] {
      const temp_dir dir;
      const fs::path path = dir.file("crlf.json");
      const std::string content = "  {\r\n  \"a\": 1\r\n}\r\n";
      check(write_text_file(path, content).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, content);
      auto parsed = parse_file(path);
      if (!parsed) {
        fail("parse_file failed for CRLF content: " +
             reflect::test::describe(parsed.error()));
      }
      check_eq(parsed->root()["a"].as_int64(), std::int64_t{1});
    }};

// @test io.write_file.null_document
[[maybe_unused]] static const registrar test_io_write_file_null_document{
    "io.write_file.null_document", [] {
      const temp_dir dir;
      const fs::path path = dir.file("null.json");
      const document doc = parse_ok("null");
      check(write_file(path, doc).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, std::string{"null"});
      auto parsed = parse_file(path);
      check(parsed.has_value());
      check(parsed->root().is_null());

      write_options options;
      options.trailing_newline = true;
      check(write_file(path, doc.root(), options).has_value());
      auto newline = read_text_file(path);
      check(newline.has_value());
      check_eq(*newline, std::string{"null\n"});
    }};

// @test io.parse_file.large_document
[[maybe_unused]] static const registrar test_io_parse_file_large_document{
    "io.parse_file.large_document", [] {
      const temp_dir dir;
      const fs::path path = dir.file("large.json");
      reflect::json::builder built;
      built.begin_object().key("values").begin_array();
      for (int index = 0; index < 2048; ++index) {
        built.integer(index);
      }
      built.end_array().key("tail").string(std::string(10000, 'z')).end_object();
      auto text = built.str();
      if (!text) {
        fail("builder failed: " + reflect::test::describe(text.error()));
      }
      check(write_text_file(path, *text).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, *text);
      auto parsed = parse_file(path);
      if (!parsed) {
        fail("parse_file failed: " +
             reflect::test::describe(parsed.error()));
      }
      check_eq(parsed->root()["values"].size(), std::size_t{2048});
      check_eq(parsed->root()["values"][2047].as_int64(),
               std::int64_t{2047});
      check_eq(parsed->root()["tail"].as_string().size(), std::size_t{10000});
      check_eq(reflect::json::stringify(*parsed), *text);
    }};

// @test io.text_file.path_with_spaces
[[maybe_unused]] static const registrar test_io_text_file_path_with_spaces{
    "io.text_file.path_with_spaces", [] {
      const temp_dir dir;
      const fs::path path = dir.file("file with spaces.json");
      const std::string text = R"json({"ok":true})json";
      check(write_text_file(path, text).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, text);
      auto parsed = parse_file(path);
      check(parsed.has_value());
      check(parsed->root()["ok"].as_bool());
      auto implicit = parse_file(path.string());
      check(implicit.has_value());
      check_eq(reflect::json::stringify(*implicit), text);

      const fs::path missing = dir.file("missing file.json");
      auto failed = parse_file(missing);
      expect_io_failure(failed, "file does not exist");
      check(failed.error().message.find(missing.string()) != std::string::npos);
    }};

// @test io.parse_file.syntax_error_variants
[[maybe_unused]] static const registrar test_io_parse_file_syntax_error_variants{
    "io.parse_file.syntax_error_variants", [] {
      const temp_dir dir;
      const fs::path path = dir.file("syntax.json");
      struct case_type {
        std::string text;
        error_code code;
      };
      const case_type cases[] = {
          {"[1,]", error_code::syntax},
          {"{\"a\":}", error_code::syntax},
          {"tru", error_code::invalid_literal},
          {"\"bad\\x\"", error_code::invalid_escape},
          {"01", error_code::invalid_number},
          {"1e", error_code::invalid_number},
      };
      for (const case_type& item : cases) {
        check(write_text_file(path, item.text).has_value());
        auto parsed = parse_file(path);
        if (parsed) {
          fail("expected parse failure for " + quote(item.text));
        }
        check_eq(parsed.error().code, item.code);
        expect_same_parse_error(item.text, parse_options{}, parsed.error());
      }
    }};

// @test io.parse_file.nested_error_location
[[maybe_unused]] static const registrar test_io_parse_file_nested_error_location{
    "io.parse_file.nested_error_location", [] {
      const temp_dir dir;
      const fs::path path = dir.file("nested-error.json");
      const std::string content =
          "{\n  \"ok\": 1,\n  \"nested\": [\n    true,\n    {\"x\": }\n  ]\n}\n";
      check(write_text_file(path, content).has_value());
      auto parsed = parse_file(path);
      if (parsed) {
        fail("expected nested syntax error");
      }
      check_eq(parsed.error().code, error_code::syntax);
      check_eq(parsed.error().line, std::uint32_t{5});
      check_eq(parsed.error().column, std::uint32_t{11});
      expect_same_parse_error(content, parse_options{}, parsed.error());
    }};

// @test io.write_file.complex_pretty_roundtrip
[[maybe_unused]] static const registrar test_io_write_file_complex_pretty_roundtrip{
    "io.write_file.complex_pretty_roundtrip", [] {
      const temp_dir dir;
      const fs::path path = dir.file("complex.json");
      const document doc = parse_ok(
          R"json({"z":[1,{"nested":"line\nquote\""},null,true],"a":{"b":[]},"m":2.5})json");
      write_options options;
      options.pretty = true;
      options.indent = 2;
      options.sort_keys = true;
      options.trailing_newline = true;
      check(write_file(path, doc, options).has_value());
      auto read = read_text_file(path);
      check(read.has_value());
      check_eq(*read, reflect::json::stringify(doc, options));
      check(read->back() == '\n');
      check(read->find("\n  \"a\":") != std::string::npos);
      auto parsed = parse_file(path);
      check(parsed.has_value());
      check_eq(reflect::json::stringify(*parsed),
               std::string{
                   R"json({"a":{"b":[]},"m":2.5,"z":[1,{"nested":"line\nquote\""},null,true]})json"});
    }};

// @test io.text_file.empty_path_errors
[[maybe_unused]] static const registrar test_io_text_file_empty_path_errors{
    "io.text_file.empty_path_errors", [] {
      const fs::path empty;
      auto read = read_text_file(empty);
      expect_io_failure(read, "file does not exist");
      check_eq(std::string_view{read.error().message},
               std::string_view{"file does not exist: ''"});
      auto parsed = parse_file(empty);
      expect_io_failure(parsed, "file does not exist");
      check_eq(std::string_view{parsed.error().message},
               std::string_view{"file does not exist: ''"});
      auto written = write_text_file(empty, "payload");
      expect_io_failure(written, "cannot open file");
      check_eq(std::string_view{written.error().message},
               std::string_view{"cannot open file '' for writing"});

      const document doc = parse_ok("{}");
      auto write_document = write_file(empty, doc);
      expect_io_failure(write_document, "cannot open file");
      check_eq(std::string_view{write_document.error().message},
               std::string_view{"cannot open file '' for writing"});
      auto write_value = write_file(empty, doc.root());
      expect_io_failure(write_value, "cannot open file");
      check_eq(write_value.error().message, write_document.error().message);
    }};

// @test io.text_file.nul_and_large_binary
[[maybe_unused]] static const registrar test_io_text_file_nul_and_large_binary{
    "io.text_file.nul_and_large_binary", [] {
      const temp_dir dir;
      const fs::path path = dir.file("nul-large.bin");

      const std::string zeros(20000, '\0');
      check(write_text_file(path, zeros).has_value());
      auto read_zeros = read_text_file(path);
      if (!read_zeros) {
        fail("read_text_file failed for NUL-only content: " +
             reflect::test::describe(read_zeros.error()));
      }
      check_eq(read_zeros->size(), zeros.size());
      check_eq(*read_zeros, zeros);

      std::string large;
      const std::size_t large_size = 1048576U + 17U;
      large.reserve(large_size);
      for (std::size_t index = 0; index < large_size; ++index) {
        large.push_back(
            static_cast<char>((index * 131U + 7U) % 256U));
      }
      check(write_text_file(path, large).has_value());
      auto read_large = read_text_file(path);
      if (!read_large) {
        fail("read_text_file failed for large binary content: " +
             reflect::test::describe(read_large.error()));
      }
      check_eq(read_large->size(), large.size());
      check_eq(*read_large, large);
      check_eq(static_cast<unsigned char>((*read_large)[8191]),
               static_cast<unsigned char>(large[8191]));
      check_eq(static_cast<unsigned char>((*read_large)[8192]),
               static_cast<unsigned char>(large[8192]));
      check_eq(static_cast<unsigned char>(read_large->back()),
               static_cast<unsigned char>(large.back()));

      const fs::path json_path = dir.file("nul.json");
      const std::string content{"null\0payload", 12};
      check(write_text_file(json_path, content).has_value());
      auto read_json = read_text_file(json_path);
      check(read_json.has_value());
      check_eq(*read_json, content);
      auto direct = reflect::json::parser::parse(content);
      auto parsed = parse_file(json_path);
      if (parsed) {
        fail("expected NUL byte payload parse failure");
      }
      if (direct) {
        fail("expected direct parser failure for NUL byte payload");
      }
      check_eq(parsed.error().code, direct.error().code);
      check_eq(parsed.error().message, direct.error().message);
      check_eq(parsed.error().offset, direct.error().offset);
      check_eq(parsed.error().line, direct.error().line);
      check_eq(parsed.error().column, direct.error().column);
    }};

// @test io.text_file.symlink_and_unicode_path
[[maybe_unused]] static const registrar test_io_text_file_symlink_and_unicode_path{
    "io.text_file.symlink_and_unicode_path", [] {
      const temp_dir dir;
      const fs::path target = dir.file("target.json");
      const std::string content = R"json({"value":"ok"})json";
      check(write_text_file(target, content).has_value());

      const fs::path link = dir.file("link.json");
      std::error_code link_error;
      fs::create_symlink(target, link, link_error);
      if (link_error) {
        fail("cannot create file symlink: " + link_error.message());
      }
      auto read_link = read_text_file(link);
      check(read_link.has_value());
      check_eq(*read_link, content);
      auto parsed_link = parse_file(link);
      check(parsed_link.has_value());
      check_eq(parsed_link->root()["value"].as_string(),
               std::string_view{"ok"});

      const std::string replacement = R"json([1,2,3])json";
      check(write_text_file(link, replacement).has_value());
      auto read_target = read_text_file(target);
      check(read_target.has_value());
      check_eq(*read_target, replacement);
      auto parsed_target = parse_file(target);
      check(parsed_target.has_value());
      check_eq(parsed_target->root().size(), std::size_t{3});

      const fs::path broken_link = dir.file("broken-link.json");
      std::error_code broken_error;
      fs::create_symlink(dir.file("missing-target.json"), broken_link,
                          broken_error);
      if (broken_error) {
        fail("cannot create broken symlink: " + broken_error.message());
      }
      auto read_broken = read_text_file(broken_link);
      expect_io_failure(read_broken, "file does not exist");
      auto parsed_broken = parse_file(broken_link);
      expect_io_failure(parsed_broken, "file does not exist");

      const fs::path directory_link = dir.file("dir-link");
      std::error_code directory_error;
      fs::create_directory_symlink(dir.path, directory_link, directory_error);
      if (directory_error) {
        fail("cannot create directory symlink: " +
             directory_error.message());
      }
      auto read_directory_link = read_text_file(directory_link);
      expect_io_failure(read_directory_link, "path is a directory");
      auto parsed_directory_link = parse_file(directory_link);
      expect_io_failure(parsed_directory_link, "path is a directory");

      const fs::path unicode_path =
          dir.file("za\xC5\xBC\xC3\xB3\xC5\x82\xC4\x87.json");
      check(write_text_file(unicode_path, content).has_value());
      auto unicode_read = read_text_file(unicode_path);
      check(unicode_read.has_value());
      check_eq(*unicode_read, content);
      auto unicode_parsed = parse_file(unicode_path);
      check(unicode_parsed.has_value());
      check_eq(unicode_parsed->root()["value"].as_string(),
               std::string_view{"ok"});
      auto unicode_missing =
          read_text_file(dir.file("missing-\xC3\xA9.json"));
      expect_io_failure(unicode_missing, "file does not exist");
      check(unicode_missing.error().message.find("\xC3\xA9") !=
            std::string::npos);
    }};

// @test io.text_file.path_with_nul_byte
[[maybe_unused]] static const registrar test_io_text_file_path_with_nul_byte{
    "io.text_file.path_with_nul_byte", [] {
      const temp_dir dir;
      const fs::path target = dir.file("prefix-target");
      check(write_text_file(target, "keep").has_value());
      std::string raw = target.string();
      raw.push_back('\0');
      raw += ".json";
      const fs::path nul_path{raw};
      check(nul_path.string().find('\0') != std::string::npos);

      auto read = read_text_file(nul_path);
      expect_io_failure(read, "path contains a NUL byte");
      check(read.error().message.find("cannot access file") !=
            std::string::npos);
      auto parsed = parse_file(nul_path);
      expect_io_failure(parsed, "path contains a NUL byte");

      auto written = write_text_file(nul_path, "overwritten");
      expect_io_failure(written, "path contains a NUL byte");
      check(written.error().message.find("cannot open file") !=
            std::string::npos);
      const document doc = parse_ok(R"json({"a":1})json");
      auto document_written = write_file(nul_path, doc);
      expect_io_failure(document_written, "path contains a NUL byte");

      auto after = read_text_file(target);
      if (!after) {
        fail("reading untouched prefix target failed: " +
             reflect::test::describe(after.error()));
      }
      check_eq(*after, std::string{"keep"});
    }};

// @test io.read_text_file.max_bytes_boundary
[[maybe_unused]] static const registrar test_io_read_text_file_max_bytes_boundary{
    "io.read_text_file.max_bytes_boundary", [] {
      check_eq(reflect::json::io::max_text_file_bytes,
               static_cast<std::size_t>(
                   std::numeric_limits<std::uint32_t>::max()));
      const temp_dir dir;
      const fs::path path = dir.file("bounded.json");
      const std::string content = R"json({"a":1})json";
      check(write_text_file(path, content).has_value());

      auto exact = read_text_file(path, content.size());
      if (!exact) {
        fail("read_text_file failed at exact byte limit: " +
             reflect::test::describe(exact.error()));
      }
      check_eq(*exact, content);
      auto parsed_exact = parse_file(path, parse_options{}, content.size());
      check(parsed_exact.has_value());
      if (!parsed_exact) {
        fail("parse_file failed at exact byte limit: " +
             reflect::test::describe(parsed_exact.error()));
      } else {
        check_eq(parsed_exact->root()["a"].as_int64(), std::int64_t{1});
      }

      auto one_short = read_text_file(path, content.size() - 1);
      expect_io_failure(one_short, "content too large for file");
      check(one_short.error().message.find(path.string()) !=
            std::string::npos);
      auto parsed_short = parse_file(path, parse_options{}, content.size() - 1);
      expect_io_failure(parsed_short, "content too large for file");

      auto zero_limit = read_text_file(path, 0);
      expect_io_failure(zero_limit, "content too large for file");

      const fs::path empty_path = dir.file("empty.txt");
      check(write_text_file(empty_path, std::string_view{}).has_value());
      auto empty = read_text_file(empty_path, 0);
      if (!empty) {
        fail("read_text_file failed for empty file at zero limit: " +
             reflect::test::describe(empty.error()));
      }
      check(empty->empty());
    }};

// @test io.read_text_file.non_regular_paths
[[maybe_unused]] static const registrar test_io_read_text_file_non_regular{
    "io.read_text_file.non_regular_paths", [] {
      for (const char* device : {"/dev/zero", "/dev/null"}) {
        if (!fs::exists(device)) {
          continue;
        }
        auto read = read_text_file(device);
        expect_io_failure(read, "not a regular file");
        check(read.error().message.find(device) != std::string::npos);
        auto parsed = parse_file(device);
        expect_io_failure(parsed, "not a regular file");
        auto limited = read_text_file(device, 16);
        expect_io_failure(limited, "not a regular file");
      }
    }};

// @test io.text_file.direct_read_large_roundtrip
[[maybe_unused]] static const registrar test_io_text_file_direct_read_large{
    "io.text_file.direct_read_large_roundtrip", [] {
      const temp_dir dir;
      const fs::path path = dir.file("large-direct.bin");
      std::string content;
      const std::size_t size = 2097163U;
      content.reserve(size);
      for (std::size_t index = 0; index < size; ++index) {
        content.push_back(static_cast<char>((index * 29U + 11U) % 256U));
      }
      check(write_text_file(path, content).has_value());
      auto exact = read_text_file(path, size);
      if (!exact) {
        fail("read_text_file failed for large direct content: " +
             reflect::test::describe(exact.error()));
      }
      check_eq(exact->size(), size);
      check_eq(*exact, content);
      auto too_small = read_text_file(path, size - 1);
      expect_io_failure(too_small, "content too large for file");
      check(too_small.error().message.find(path.string()) != std::string::npos);
      auto empty_limit = read_text_file(path, 0);
      expect_io_failure(empty_limit, "content too large for file");

      const fs::path broken = dir.file("broken-large.json");
      const std::string prefix = "{\"a\": [1, 2, ";
      check(write_text_file(broken, prefix + std::string(65536, ' ')).has_value());
      auto parsed = parse_file(broken);
      if (parsed) {
        fail("expected parse failure for truncated large file");
      }
      check_eq(parsed.error().code, error_code::unexpected_eof);
    }};

// @test io.temp_dir.unique_names_and_cleanup
[[maybe_unused]] static const registrar test_io_temp_dir_unique_names{
    "io.temp_dir.unique_names_and_cleanup", [] {
      const temp_dir outer;
      const std::string fragment =
          "reflect_io_" + std::to_string(process_identifier()) + "_";
      check(outer.path.filename().string().find(fragment) !=
            std::string::npos);
      check(fs::is_directory(outer.path));
      check(write_text_file(outer.file("outer.txt"), "outer").has_value());

      fs::path inner_path;
      {
        const temp_dir inner;
        inner_path = inner.path;
        check(inner_path != outer.path);
        check(inner_path.filename().string().find(fragment) !=
              std::string::npos);
        check(fs::is_directory(inner.path));
        check(write_text_file(inner.file("inner.txt"), "inner").has_value());
      }
      check(!fs::exists(inner_path));
      check(fs::is_directory(outer.path));
      auto read = read_text_file(outer.file("outer.txt"));
      check(read.has_value());
      check_eq(*read, std::string{"outer"});
    }};

// @test io.temp_dir.collision_retry
[[maybe_unused]] static const registrar test_io_temp_dir_collision_retry{
    "io.temp_dir.collision_retry", [] {
      const temp_dir outer;
      const std::string stem =
          "collision_" + std::to_string(process_identifier());
      const fs::path existing = outer.path / stem;
      std::error_code create_error;
      check(fs::create_directory(existing, create_error));
      check(!create_error);

      const fs::path created = create_unique_directory(outer.path, stem);
      check(created != existing);
      check_eq(created.filename().string(), stem + "_1");
      check(fs::is_directory(existing));
      check(fs::is_directory(created));
      check(write_text_file(existing / "keep.txt", "keep").has_value());
      check(write_text_file(created / "new.txt", "new").has_value());

      std::error_code remove_error;
      fs::remove_all(created, remove_error);
      check(!remove_error);
      check(fs::is_directory(existing));
      check(fs::exists(existing / "keep.txt"));
    }};

}  // namespace
