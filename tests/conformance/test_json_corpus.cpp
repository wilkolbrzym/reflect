#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

import reflect;
import reflect.test.harness;

using reflect::engine::error_code;
using reflect::engine::error_code_name;
using reflect::engine::format::duplicate_keys;
using reflect::engine::format::parse_options;
using reflect::json::builder;
using reflect::json::builder_options;
using reflect::json::canonical_options;
using reflect::json::stream_options;
using reflect::test::check;
using reflect::test::check_eq;
using reflect::test::fail;
using reflect::test::quote;
using reflect::test::registrar;

namespace {

namespace fs = std::filesystem;

const fs::path source_root{REFLECT_SOURCE_DIR};
const fs::path corpus_root =
    source_root / "tests" / "conformance" / "json_corpus";

struct corpus_record {
  std::int64_t id = 0;
  std::string name;
  std::vector<int> scores;
  bool enabled = false;
};

auto reflect_fields(const corpus_record&) {
  return std::tuple{
      reflect::engine::field{"id", &corpus_record::id},
      reflect::engine::field{"name", &corpus_record::name},
      reflect::engine::field{"scores", &corpus_record::scores},
      reflect::engine::field{"enabled", &corpus_record::enabled},
  };
}

struct expectation {
  bool skipped = false;
  bool accepted = false;
  bool count_provided = false;
  std::size_t count = 0;
  error_code code = error_code::syntax;
  std::size_t offset = 0;
};

struct typed_expectation {
  std::string target;
  expectation value;
};

struct manifest_row {
  std::string id;
  std::string category;
  std::string file;
  expectation dom;
  expectation ondemand;
  expectation scanner;
  expectation validate;
  expectation minify;
  expectation canonical;
  expectation prune;
  expectation stream;
  typed_expectation typed;
  expectation builder;
  std::string description;
};

struct policy_row {
  std::string id;
  std::string file;
  std::string profile;
  expectation dom;
  expectation ondemand;
  expectation scanner;
  expectation validate;
  expectation canonical;
  expectation stream;
  typed_expectation typed;
  std::string description;
};

struct option_profile {
  parse_options parse{};
  canonical_options canonical{};
};

std::string read_file(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return {};
  }
  std::string text;
  char character = '\0';
  while (input.get(character)) {
    text.push_back(character);
  }
  return text;
}

bool contains(std::string_view haystack, std::string_view needle) {
  return haystack.find(needle) != std::string_view::npos;
}

std::string trim_ascii(std::string_view text) {
  std::size_t begin = 0;
  while (begin < text.size() &&
         (text[begin] == ' ' || text[begin] == '\t')) {
    ++begin;
  }
  std::size_t end = text.size();
  while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t')) {
    --end;
  }
  return std::string{text.substr(begin, end - begin)};
}

std::vector<std::string_view> split_tabs(std::string_view line) {
  std::vector<std::string_view> fields;
  std::size_t start = 0;
  while (start <= line.size()) {
    const std::size_t end = line.find('\t', start);
    fields.push_back(line.substr(
        start, (end == std::string_view::npos ? line.size() : end) - start));
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  return fields;
}

bool parse_size(std::string_view text, std::size_t& out) {
  if (text.empty()) {
    return false;
  }
  std::size_t value = 0;
  const char* begin = text.data();
  const char* end = text.data() + text.size();
  const auto parsed = std::from_chars(begin, end, value);
  if (parsed.ec != std::errc{} || parsed.ptr != end) {
    return false;
  }
  out = value;
  return true;
}

bool parse_error_code(std::string_view name, error_code& out) {
  constexpr error_code codes[] = {
      error_code::syntax,
      error_code::unexpected_eof,
      error_code::invalid_literal,
      error_code::invalid_string,
      error_code::invalid_escape,
      error_code::invalid_utf8,
      error_code::invalid_number,
      error_code::number_out_of_range,
      error_code::max_depth,
      error_code::trailing_data,
      error_code::type_mismatch,
      error_code::missing_key,
      error_code::missing_field,
      error_code::unknown_field,
      error_code::duplicate_key,
      error_code::out_of_range,
      error_code::invalid_pointer,
      error_code::conflict,
      error_code::custom,
  };
  for (const error_code code : codes) {
    if (error_code_name(code) == name) {
      out = code;
      return true;
    }
  }
  return false;
}

expectation parse_expectation(std::string_view cell,
                              std::string_view what) {
  expectation value;
  if (cell == "-") {
    value.skipped = true;
    return value;
  }
  if (cell.starts_with("ok")) {
    const std::string_view rest = cell.substr(2);
    value.accepted = true;
    if (rest.empty()) {
      return value;
    }
    if (rest.front() != ':') {
      fail(std::string{what} + ": malformed ok cell " + quote(cell));
    }
    std::size_t count = 0;
    if (!parse_size(rest.substr(1), count)) {
      fail(std::string{what} + ": malformed ok count in " + quote(cell));
    }
    value.count_provided = true;
    value.count = count;
    return value;
  }
  const std::size_t at = cell.find('@');
  if (at == std::string_view::npos || at == 0 || at + 1 >= cell.size()) {
    fail(std::string{what} + ": malformed expected error " + quote(cell));
  }
  if (!parse_error_code(cell.substr(0, at), value.code)) {
    fail(std::string{what} + ": unknown error code in " + quote(cell));
  }
  if (!parse_size(cell.substr(at + 1), value.offset)) {
    fail(std::string{what} + ": malformed offset in " + quote(cell));
  }
  return value;
}

typed_expectation parse_typed_expectation(std::string_view cell,
                                          std::string_view what) {
  typed_expectation value;
  if (cell == "-") {
    value.value.skipped = true;
    return value;
  }
  const std::size_t colon = cell.find(':');
  if (colon == std::string_view::npos || colon == 0 ||
      colon + 1 >= cell.size()) {
    fail(std::string{what} + ": malformed typed cell " + quote(cell));
  }
  value.target = std::string{cell.substr(0, colon)};
  if (value.target != "int64" && value.target != "double" &&
      value.target != "string" && value.target != "record") {
    fail(std::string{what} + ": unknown typed target " + quote(value.target));
  }
  value.value = parse_expectation(cell.substr(colon + 1), what);
  return value;
}

void expect_header(const std::vector<std::string_view>& fields,
                   std::initializer_list<std::string_view> expected,
                   std::string_view path) {
  check_eq(fields.size(), expected.size());
  std::size_t index = 0;
  for (const std::string_view name : expected) {
    check_eq(fields[index], name);
    ++index;
  }
  check(true, std::string{path} + ": header validated");
}

std::vector<manifest_row> load_manifest() {
  const fs::path path = corpus_root / "manifest.tsv";
  const std::string text = read_file(path);
  check(!text.empty(), "manifest.tsv is readable");
  std::vector<manifest_row> rows;
  std::size_t start = 0;
  bool header_seen = false;
  while (start < text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::string_view line{text.data() + start,
                                (end == std::string::npos ? text.size() : end) -
                                    start};
    if (!line.empty()) {
      std::vector<std::string_view> fields = split_tabs(line);
      if (!header_seen) {
        expect_header(fields,
                      {"id", "category", "file", "dom", "ondemand",
                       "scanner", "validate", "minify", "canonical",
                       "prune", "stream", "typed", "builder", "description"},
                      "manifest.tsv");
        header_seen = true;
      } else {
        check_eq(fields.size(), std::size_t{14});
        manifest_row row;
        row.id = std::string{fields[0]};
        row.category = std::string{fields[1]};
        row.file = std::string{fields[2]};
        const std::string label = "manifest " + row.id;
        row.dom = parse_expectation(fields[3], label + " dom");
        row.ondemand = parse_expectation(fields[4], label + " ondemand");
        row.scanner = parse_expectation(fields[5], label + " scanner");
        row.validate = parse_expectation(fields[6], label + " validate");
        row.minify = parse_expectation(fields[7], label + " minify");
        row.canonical = parse_expectation(fields[8], label + " canonical");
        row.prune = parse_expectation(fields[9], label + " prune");
        row.stream = parse_expectation(fields[10], label + " stream");
        row.typed = parse_typed_expectation(fields[11], label + " typed");
        row.builder = parse_expectation(fields[12], label + " builder");
        row.description = std::string{fields[13]};
        rows.push_back(std::move(row));
      }
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  check(header_seen, "manifest.tsv has header");
  return rows;
}

std::vector<policy_row> load_policies() {
  const fs::path path = corpus_root / "policies.tsv";
  const std::string text = read_file(path);
  check(!text.empty(), "policies.tsv is readable");
  std::vector<policy_row> rows;
  std::size_t start = 0;
  bool header_seen = false;
  while (start < text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::string_view line{text.data() + start,
                                (end == std::string::npos ? text.size() : end) -
                                    start};
    if (!line.empty()) {
      std::vector<std::string_view> fields = split_tabs(line);
      if (!header_seen) {
        expect_header(fields,
                      {"id", "file", "profile", "dom", "ondemand",
                       "scanner", "validate", "canonical", "stream",
                       "typed", "description"},
                      "policies.tsv");
        header_seen = true;
      } else {
        check_eq(fields.size(), std::size_t{11});
        policy_row row;
        row.id = std::string{fields[0]};
        row.file = std::string{fields[1]};
        row.profile = std::string{fields[2]};
        const std::string label = "policy " + row.id;
        row.dom = parse_expectation(fields[3], label + " dom");
        row.ondemand = parse_expectation(fields[4], label + " ondemand");
        row.scanner = parse_expectation(fields[5], label + " scanner");
        row.validate = parse_expectation(fields[6], label + " validate");
        row.canonical = parse_expectation(fields[7], label + " canonical");
        row.stream = parse_expectation(fields[8], label + " stream");
        row.typed = parse_typed_expectation(fields[9], label + " typed");
        row.description = std::string{fields[10]};
        rows.push_back(std::move(row));
      }
    }
    if (end == std::string::npos) {
      break;
    }
    start = end + 1;
  }
  check(header_seen, "policies.tsv has header");
  return rows;
}

option_profile make_profile(std::string_view text) {
  option_profile profile;
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find(',', start);
    const std::string token = trim_ascii(text.substr(
        start, (end == std::string_view::npos ? text.size() : end) - start));
    if (!token.empty()) {
      const std::size_t equals = token.find('=');
      if (equals == std::string::npos || equals == 0 ||
          equals + 1 >= token.size()) {
        fail("malformed option profile token: " + quote(token));
      }
      const std::string key = trim_ascii(
          std::string_view{token}.substr(0, equals));
      const std::string value = trim_ascii(
          std::string_view{token}.substr(equals + 1));
      if (key == "duplicates") {
        if (value == "last_wins") {
          profile.parse.duplicates = duplicate_keys::last_wins;
          profile.canonical.duplicates = duplicate_keys::last_wins;
        } else if (value == "first_wins") {
          profile.parse.duplicates = duplicate_keys::first_wins;
          profile.canonical.duplicates = duplicate_keys::first_wins;
        } else if (value == "reject") {
          profile.parse.duplicates = duplicate_keys::reject;
          profile.canonical.duplicates = duplicate_keys::reject;
        } else {
          fail("unknown duplicates profile value: " + quote(value));
        }
      } else if (key == "max_depth") {
        if (!parse_size(value, profile.parse.max_depth)) {
          fail("malformed max_depth profile value: " + quote(value));
        }
      } else if (key == "allow_trailing") {
        if (value == "true") {
          profile.parse.allow_trailing = true;
        } else if (value == "false") {
          profile.parse.allow_trailing = false;
        } else {
          fail("malformed allow_trailing profile value: " + quote(value));
        }
      } else if (key == "validate_utf8") {
        if (value == "true") {
          profile.parse.validate_utf8 = true;
        } else if (value == "false") {
          profile.parse.validate_utf8 = false;
        } else {
          fail("malformed validate_utf8 profile value: " + quote(value));
        }
      } else {
        fail("unknown option profile key: " + quote(key));
      }
    }
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  return profile;
}

void check_outcome(const expectation& expected, bool accepted,
                   const reflect::engine::error* problem,
                   std::string_view what) {
  if (expected.skipped) {
    return;
  }
  if (expected.accepted) {
    if (!accepted) {
      fail(std::string{what} + " expected ok but failed with " +
           quote(problem != nullptr ? error_code_name(problem->code) : "") +
           "@" +
           std::to_string(problem != nullptr ? problem->offset : 0));
    }
    return;
  }
  if (accepted) {
    fail(std::string{what} + " expected " +
         std::string{error_code_name(expected.code)} + "@" +
         std::to_string(expected.offset) + " but unexpectedly succeeded");
  }
  if (problem == nullptr) {
    fail(std::string{what} + " expected error but no diagnostic available");
  }
  if (problem->code != expected.code || problem->offset != expected.offset) {
    fail(std::string{what} + " expected " +
         std::string{error_code_name(expected.code)} + "@" +
         std::to_string(expected.offset) + " but got " +
         std::string{error_code_name(problem->code)} + "@" +
         std::to_string(problem->offset));
  }
}

template <class T>
void check_typed_result(const expectation& expected,
                        const reflect::engine::result<T>& result,
                        std::string_view what) {
  if (result) {
    check_outcome(expected, true, nullptr, what);
  } else {
    check_outcome(expected, false, &result.error(), what);
  }
}

void check_typed(const typed_expectation& expected, std::string_view input,
                 const parse_options& options, std::string_view what) {
  if (expected.value.skipped) {
    return;
  }
  if (expected.target == "int64") {
    check_typed_result(expected.value,
                       reflect::json::parse<std::int64_t>(input, options),
                       what);
  } else if (expected.target == "double") {
    check_typed_result(expected.value,
                       reflect::json::parse<double>(input, options), what);
  } else if (expected.target == "string") {
    check_typed_result(expected.value,
                       reflect::json::parse<std::string>(input, options),
                       what);
  } else if (expected.target == "record") {
    check_typed_result(expected.value,
                       reflect::json::parse<corpus_record>(input, options),
                       what);
  } else {
    fail(std::string{what} + ": unsupported typed target");
  }
}

void check_stream(const expectation& expected, std::string_view input,
                  const parse_options& options, std::string_view what) {
  if (expected.skipped) {
    return;
  }
  stream_options stream_options_value;
  stream_options_value.value_options = options;
  auto stream =
      reflect::json::stream::parse_many(input, stream_options_value);
  std::size_t count = 0;
  while (true) {
    auto next = stream.next();
    if (!next) {
      check_outcome(expected, false, &next.error(), what);
      return;
    }
    if (!next->has_value()) {
      break;
    }
    ++count;
  }
  if (expected.accepted) {
    check_outcome(expected, true, nullptr, what);
    check(expected.count_provided,
          std::string{what} + " stream ok cell must include document count");
    if (count != expected.count) {
      fail(std::string{what} + " expected " + std::to_string(expected.count) +
           " stream documents but got " + std::to_string(count));
    }
  } else {
    check_outcome(expected, false, nullptr, what);
  }
}

void check_dom_row(const manifest_row& row, std::string_view input) {
  const std::string label = "manifest " + row.id + " dom";
  auto parsed = reflect::json::parse(input);
  if (parsed) {
    check_outcome(row.dom, true, nullptr, label);
  } else {
    check_outcome(row.dom, false, &parsed.error(), label);
  }
  reflect::json::dom::parser facade;
  auto facade_parsed = facade.parse(input);
  if (facade_parsed) {
    check_outcome(row.dom, true, nullptr, label + " facade");
  } else {
    check_outcome(row.dom, false, &facade_parsed.error(),
                  label + " facade");
  }
  auto facade_validated = facade.validate_dom(input);
  if (facade_validated) {
    check_outcome(row.dom, true, nullptr, label + " validate_dom");
  } else {
    check_outcome(row.dom, false, &facade_validated.error(),
                  label + " validate_dom");
  }
}

void check_dom_policy(const policy_row& row, std::string_view input,
                      option_profile& profile) {
  const std::string label = "policy " + row.id + " dom";
  auto parsed = reflect::json::parse(input, profile.parse);
  if (parsed) {
    check_outcome(row.dom, true, nullptr, label);
  } else {
    check_outcome(row.dom, false, &parsed.error(), label);
  }
  reflect::json::dom::parser facade;
  auto facade_parsed = facade.parse(input, profile.parse);
  if (facade_parsed) {
    check_outcome(row.dom, true, nullptr, label + " facade");
  } else {
    check_outcome(row.dom, false, &facade_parsed.error(),
                  label + " facade");
  }
  auto facade_validated = facade.validate_dom(input, profile.parse);
  if (facade_validated) {
    check_outcome(row.dom, true, nullptr, label + " validate_dom");
  } else {
    check_outcome(row.dom, false, &facade_validated.error(),
                  label + " validate_dom");
  }
}

void check_ondemand_row(const manifest_row& row, std::string_view input) {
  const std::string label = "manifest " + row.id + " ondemand";
  auto parsed = reflect::json::ondemand::parse(input);
  if (parsed) {
    check_outcome(row.ondemand, true, nullptr, label);
  } else {
    check_outcome(row.ondemand, false, &parsed.error(), label);
  }
}

void check_ondemand_policy(const policy_row& row, std::string_view input,
                           option_profile& profile) {
  const std::string label = "policy " + row.id + " ondemand";
  auto parsed = reflect::json::ondemand::parse(input, profile.parse);
  if (parsed) {
    check_outcome(row.ondemand, true, nullptr, label);
  } else {
    check_outcome(row.ondemand, false, &parsed.error(), label);
  }
}

void check_scanner_row(const manifest_row& row, std::string_view input) {
  const std::string label = "manifest " + row.id + " scanner";
  auto built = reflect::json::scanner::build(input);
  if (built) {
    check_outcome(row.scanner, true, nullptr, label);
  } else {
    check_outcome(row.scanner, false, &built.error(), label);
  }
}

void check_scanner_policy(const policy_row& row, std::string_view input,
                          option_profile& profile) {
  const std::string label = "policy " + row.id + " scanner";
  auto built = reflect::json::scanner::build(input, profile.parse);
  if (built) {
    check_outcome(row.scanner, true, nullptr, label);
  } else {
    check_outcome(row.scanner, false, &built.error(), label);
  }
}

void check_validate_row(const manifest_row& row, std::string_view input) {
  const std::string label = "manifest " + row.id + " validate";
  auto validated = reflect::json::validate(input);
  if (validated) {
    check_outcome(row.validate, true, nullptr, label);
  } else {
    check_outcome(row.validate, false, &validated.error(), label);
  }
  if (!row.validate.skipped) {
    check(reflect::json::is_valid(input) == row.validate.accepted, label);
  }
}

void check_validate_policy(const policy_row& row, std::string_view input,
                           option_profile& profile) {
  const std::string label = "policy " + row.id + " validate";
  auto validated = reflect::json::validate(input, profile.parse);
  if (validated) {
    check_outcome(row.validate, true, nullptr, label);
  } else {
    check_outcome(row.validate, false, &validated.error(), label);
  }
  if (!row.validate.skipped) {
    check(reflect::json::is_valid(input, profile.parse) ==
              row.validate.accepted,
          label);
  }
}

void check_clean_row(const manifest_row& row, std::string_view input) {
  const auto check_string_result =
      [&](const expectation& expected, const reflect::engine::result<std::string>&
                                            result,
          std::string_view label) {
        if (expected.skipped) {
          return;
        }
        if (result) {
          check_outcome(expected, true, nullptr, label);
        } else {
          check_outcome(expected, false, &result.error(), label);
        }
      };
  check_string_result(row.minify, reflect::json::clean::minify(input),
                      "manifest " + row.id + " minify");
  check_string_result(row.canonical, reflect::json::clean::canonical(input),
                      "manifest " + row.id + " canonical");
  check_string_result(row.prune, reflect::json::clean::prune(input),
                      "manifest " + row.id + " prune");
}

void check_clean_policy(const policy_row& row, std::string_view input,
                        option_profile& profile) {
  if (row.canonical.skipped) {
    return;
  }
  auto canonical =
      reflect::json::clean::canonical(input, profile.canonical);
  if (canonical) {
    check_outcome(row.canonical, true, nullptr,
                  "policy " + row.id + " canonical");
  } else {
    check_outcome(row.canonical, false, &canonical.error(),
                  "policy " + row.id + " canonical");
  }
}

void expect_builder_error(builder& staged, error_code code,
                          std::string_view what) {
  check(staged.failed(), std::string{what} + " builder must fail");
  if (staged.failed()) {
    check_eq(staged.error().code, code);
    check_eq(staged.error().offset, std::size_t{0});
  }
  auto built = staged.build();
  check(!built.has_value(), std::string{what} + " build must fail");
  if (!built) {
    check_eq(built.error().code, code);
    check_eq(built.error().offset, std::size_t{0});
  }
}

}  // namespace

// @test conformance.json_corpus.manifest
[[maybe_unused]] static const registrar test_conformance_json_corpus_manifest{
    "conformance.json_corpus.manifest", [] {
      const std::vector<manifest_row> rows = load_manifest();
      const std::vector<policy_row> policies = load_policies();
      check(rows.size() >= 90, "manifest covers at least 90 input cases");
      check(policies.size() >= 25, "policies cover at least 25 option checks");

      std::vector<fs::path> case_files;
      std::error_code error;
      for (fs::directory_iterator it(corpus_root / "cases", error), end;
           !error && it != end; it.increment(error)) {
        if (it->is_regular_file(error) && it->path().extension() == ".input") {
          case_files.push_back(it->path());
        }
        error.clear();
      }
      std::sort(case_files.begin(), case_files.end());
      check_eq(case_files.size(), rows.size());
      std::vector<std::string> categories;
      std::string previous_id;
      std::size_t row_index = 0;
      for (const manifest_row& row : rows) {
        check(!row.id.empty(), "manifest id nonempty");
        check(previous_id.empty() || previous_id < row.id,
              "manifest ids strictly sorted and unique");
        previous_id = row.id;
        check(!row.category.empty(), "manifest category nonempty for " + row.id);
        check(!row.description.empty(),
              "manifest description nonempty for " + row.id);
        check_eq(row.file, "cases/" + row.id + ".input");
        check(fs::is_regular_file(corpus_root / row.file),
              "manifest input exists: " + row.file);
        check(row_index < case_files.size(), "manifest case count");
        if (row_index < case_files.size()) {
          check_eq(case_files[row_index].filename().string(),
                   row.id + ".input");
        }
        ++row_index;
        categories.push_back(row.category);
        check(!row.dom.skipped || !row.ondemand.skipped ||
                  !row.scanner.skipped || !row.validate.skipped ||
                  !row.minify.skipped || !row.canonical.skipped ||
                  !row.prune.skipped || !row.stream.skipped,
              "manifest row has at least one expectation: " + row.id);
        if (!row.stream.skipped && row.stream.accepted) {
          check(row.stream.count_provided,
                "stream acceptance includes document count: " + row.id);
        }
        if (!row.builder.skipped) {
          check(row.builder.accepted,
                "builder replay expectation is ok: " + row.id);
        }
      }
      for (const std::string_view required :
           {"valid", "invalid_syntax", "depth_limit", "number_edge",
            "escapes_and_strings", "control_characters", "duplicate_keys",
            "trailing_data", "invalid_utf8"}) {
        check(std::find(categories.begin(), categories.end(), required) !=
                  categories.end(),
              "manifest covers category: " + std::string{required});
      }

      std::vector<std::string> policy_ids;
      for (const policy_row& row : policies) {
        check(!row.id.empty(), "policy id nonempty");
        check(std::find(policy_ids.begin(), policy_ids.end(), row.id) ==
                  policy_ids.end(),
              "policy id unique: " + row.id);
        policy_ids.push_back(row.id);
        check(!row.description.empty(),
              "policy description nonempty for " + row.id);
        check(fs::is_regular_file(corpus_root / row.file),
              "policy input exists: " + row.file);
        static_cast<void>(make_profile(row.profile));
        check(!row.dom.skipped || !row.ondemand.skipped ||
                  !row.scanner.skipped || !row.validate.skipped ||
                  !row.canonical.skipped || !row.stream.skipped,
              "policy row has at least one expectation: " + row.id);
      }

      const std::string readme =
          read_file(corpus_root / "README.md");
      check(contains(readme, "Provenance and license"),
            "corpus README documents provenance and license");
      check(contains(readme, "Apache-2.0"),
            "corpus README records Apache-2.0 license");
      check(contains(readme, "No third-party"),
            "corpus README states no third-party corpus content");
      check(contains(readme, "manifest.tsv") &&
                contains(readme, "policies.tsv"),
            "corpus README documents expectation files");
    }};

// @test conformance.json_corpus.dom
[[maybe_unused]] static const registrar test_conformance_json_corpus_dom{
    "conformance.json_corpus.dom", [] {
      const std::vector<manifest_row> rows = load_manifest();
      for (const manifest_row& row : rows) {
        if (row.dom.skipped) {
          continue;
        }
        const std::string input = read_file(corpus_root / row.file);
        check_dom_row(row, input);
      }
      const std::vector<policy_row> policies = load_policies();
      for (const policy_row& row : policies) {
        if (row.dom.skipped) {
          continue;
        }
        option_profile profile = make_profile(row.profile);
        const std::string input = read_file(corpus_root / row.file);
        check_dom_policy(row, input, profile);
      }
    }};

// @test conformance.json_corpus.ondemand
[[maybe_unused]] static const registrar test_conformance_json_corpus_ondemand{
    "conformance.json_corpus.ondemand", [] {
      const std::vector<manifest_row> rows = load_manifest();
      for (const manifest_row& row : rows) {
        if (row.ondemand.skipped) {
          continue;
        }
        const std::string input = read_file(corpus_root / row.file);
        check_ondemand_row(row, input);
      }
      const std::vector<policy_row> policies = load_policies();
      for (const policy_row& row : policies) {
        if (row.ondemand.skipped) {
          continue;
        }
        option_profile profile = make_profile(row.profile);
        const std::string input = read_file(corpus_root / row.file);
        check_ondemand_policy(row, input, profile);
      }
    }};

// @test conformance.json_corpus.scanner_validate
[[maybe_unused]] static const registrar
    test_conformance_json_corpus_scanner_validate{
        "conformance.json_corpus.scanner_validate", [] {
          const std::vector<manifest_row> rows = load_manifest();
          for (const manifest_row& row : rows) {
            const std::string input = read_file(corpus_root / row.file);
            if (!row.scanner.skipped) {
              check_scanner_row(row, input);
            }
            if (!row.validate.skipped) {
              check_validate_row(row, input);
            }
          }
          const std::vector<policy_row> policies = load_policies();
          for (const policy_row& row : policies) {
            const std::string input = read_file(corpus_root / row.file);
            option_profile profile = make_profile(row.profile);
            if (!row.scanner.skipped) {
              check_scanner_policy(row, input, profile);
            }
            if (!row.validate.skipped) {
              check_validate_policy(row, input, profile);
            }
          }
        }};

// @test conformance.json_corpus.clean_stream
[[maybe_unused]] static const registrar test_conformance_json_corpus_clean_stream{
    "conformance.json_corpus.clean_stream", [] {
      const std::vector<manifest_row> rows = load_manifest();
      for (const manifest_row& row : rows) {
        const std::string input = read_file(corpus_root / row.file);
        if (!row.minify.skipped || !row.canonical.skipped ||
            !row.prune.skipped) {
          check_clean_row(row, input);
        }
        if (!row.stream.skipped) {
          check_stream(row.stream, input, parse_options{},
                       "manifest " + row.id + " stream");
        }
      }
      const std::vector<policy_row> policies = load_policies();
      for (const policy_row& row : policies) {
        const std::string input = read_file(corpus_root / row.file);
        option_profile profile = make_profile(row.profile);
        check_clean_policy(row, input, profile);
        if (!row.stream.skipped) {
          check_stream(row.stream, input, profile.parse,
                       "policy " + row.id + " stream");
        }
      }
    }};

// @test conformance.json_corpus.typed_builder
[[maybe_unused]] static const registrar test_conformance_json_corpus_typed_builder{
    "conformance.json_corpus.typed_builder", [] {
      const std::vector<manifest_row> rows = load_manifest();
      for (const manifest_row& row : rows) {
        const std::string input = read_file(corpus_root / row.file);
        if (!row.typed.value.skipped) {
          check_typed(row.typed, input, parse_options{},
                      "manifest " + row.id + " typed");
        }
        if (!row.builder.skipped) {
          auto parsed = reflect::json::parse(input);
          check(parsed.has_value(),
                "builder replay DOM parse succeeds: " + row.id);
          if (parsed) {
            builder staged;
            staged.value(*parsed);
            auto rebuilt = staged.build();
            check(rebuilt.has_value(),
                  "builder replay accepts DOM document: " + row.id);
            if (rebuilt) {
              check_eq(reflect::json::stringify(*rebuilt),
                       reflect::json::stringify(*parsed));
            }
          }
        }
      }
      const std::vector<policy_row> policies = load_policies();
      for (const policy_row& row : policies) {
        if (row.typed.value.skipped) {
          continue;
        }
        option_profile profile = make_profile(row.profile);
        const std::string input = read_file(corpus_root / row.file);
        check_typed(row.typed, input, profile.parse,
                    "policy " + row.id + " typed");
      }

      builder duplicate_reject;
      duplicate_reject.begin_object().key("a").integer(1).key("a").integer(2);
      expect_builder_error(duplicate_reject, error_code::duplicate_key,
                           "builder duplicate reject");

      builder_options first_options;
      first_options.duplicates = duplicate_keys::first_wins;
      builder duplicate_first(first_options);
      duplicate_first.begin_object().key("a").integer(1).key("a").integer(2).end_object();
      auto first_built = duplicate_first.build();
      check(first_built.has_value(), "builder first-wins duplicate accepted");
      if (first_built) {
        check_eq(reflect::json::stringify(*first_built),
                 std::string{"{\"a\":1}"});
      }

      builder_options last_options;
      last_options.duplicates = duplicate_keys::last_wins;
      builder duplicate_last(last_options);
      duplicate_last.begin_object().key("a").integer(1).key("a").integer(2).end_object();
      auto last_built = duplicate_last.build();
      check(last_built.has_value(), "builder last-wins duplicate accepted");
      if (last_built) {
        check_eq(reflect::json::stringify(*last_built),
                 std::string{"{\"a\":2}"});
      }

      builder_options depth_options;
      depth_options.max_depth = 1;
      builder too_deep(depth_options);
      too_deep.begin_array().begin_array();
      expect_builder_error(too_deep, error_code::max_depth,
                           "builder depth limit");

      builder_options scalar_options;
      scalar_options.max_depth = 0;
      builder scalar_only(scalar_options);
      scalar_only.integer(7);
      auto scalar_built = scalar_only.build();
      check(scalar_built.has_value(), "builder scalar accepted at depth zero");

      builder trailing;
      trailing.integer(1).integer(2);
      expect_builder_error(trailing, error_code::trailing_data,
                           "builder trailing root");

      builder non_finite;
      non_finite.number(std::numeric_limits<double>::infinity());
      expect_builder_error(non_finite, error_code::number_out_of_range,
                           "builder non-finite number");
    }};
