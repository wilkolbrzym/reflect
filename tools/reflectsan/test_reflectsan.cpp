#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <span>
#include <sstream>
#include <streambuf>
#include <string>
#include <string_view>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <sys/stat.h>
#include <unistd.h>
#endif

import reflect.sanitize.core;
import reflect.sanitize.runtime;
import reflect.tool.reflectsan;

namespace {

using reflect::sanitize::core::code;
using reflect::sanitize::core::diagnostic;
using reflect::sanitize::core::no_value;
using reflect::sanitize::core::owned_provenance;
using reflect::sanitize::core::provenance_entry;
using reflect::sanitize::core::report_entry;
using reflect::sanitize::core::site_location;
using reflect::sanitize::runtime::canonical_replay_options;
using reflect::sanitize::runtime::parse_runtime_options;
using reflect::sanitize::tool::inspect_error_kind;
using reflect::sanitize::tool::inspect_report;
using reflect::sanitize::tool::max_report_file_bytes;
using reflect::sanitize::tool::render_manifest_json;
using reflect::sanitize::tool::run_cli;
using reflect::sanitize::tool::usage_text;
using reflect::sanitize::tool::write_cli_output;

class failing_streambuf : public std::streambuf {
 protected:
  int overflow(int character) override {
    static_cast<void>(character);
    return traits_type::eof();
  }
};

bool check(bool condition, std::string_view message) {
  if (!condition) {
    std::cerr << "FAIL: " << message << "\n";
    return false;
  }
  return true;
}

bool expect_inspect_error(std::string_view input,
                          inspect_error_kind kind,
                          std::string_view message,
                          std::string_view what) {
  const auto result = inspect_report(input);
  if (result.has_value()) {
    return check(false, std::string{what} + " unexpectedly succeeded");
  }
  if (result.error().kind != kind) {
    return check(false, std::string{what} + " error kind mismatch");
  }
  return check(std::string_view{result.error().message} == message,
               std::string{what} + " error message mismatch");
}

report_entry make_entry(std::uint64_t sequence, std::string detail,
                        std::vector<owned_provenance> provenance = {}) {
  report_entry entry;
  entry.sequence = sequence;
  entry.thread_id = 0;
  entry.site_id = 7;
  entry.error.code_id = code::dom_child_index_out_of_range;
  entry.error.index = 3;
  entry.error.offset = no_value;
  entry.error.length = no_value;
  entry.error.limit = 2;
  entry.file = "src/example.cppm";
  entry.line = 12;
  entry.column = 3;
  entry.function = "reflect::test::function";
  entry.path = "/items/3";
  entry.detail = std::move(detail);
  entry.provenance = std::move(provenance);
  return entry;
}

std::string render_entries(const std::vector<report_entry>& entries,
                           std::string_view dropped = "0") {
  std::string out = "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
                    "\"input_size\":32,\"error_count\":" +
                    std::to_string(entries.size()) + ",\"dropped_count\":" +
                    std::string{dropped} + ",\"errors\":[";
  bool first = true;
  for (const report_entry& entry : entries) {
    if (!first) {
      out.push_back(',');
    }
    first = false;
    reflect::sanitize::core::append_report_entry_json(out, entry);
  }
  out += "]}\n";
  return out;
}

std::string canonical_report() {
  reflect::sanitize::core::report_builder builder{16};
  diagnostic error{code::dom_child_index_out_of_range};
  error.index = 3;
  error.limit = 2;
  error.detail = "bad \"node\"\nline";
  error.path = "/items/3";
  const provenance_entry provenance{"dom", 42, "context"};
  error.provenance = std::span<const provenance_entry>{&provenance, 1};
  builder.add(7, error, site_location{"src/example.cppm", 12, 3,
                                      "reflect::test::function"},
              0);
  return reflect::sanitize::core::render_report_json(builder, "full", 32);
}

bool replace_once(std::string& text, std::string_view from,
                  std::string_view to) {
  const std::size_t position = text.find(from);
  if (position == std::string::npos) {
    return false;
  }
  text.replace(position, from.size(), to);
  return true;
}

int run_manifest() {
  bool ok = true;
  const auto manifest = render_manifest_json();
  ok = check(manifest.has_value(), "manifest renders") && ok;
  if (!manifest.has_value()) {
    return 1;
  }
  const std::string first = *manifest;
  const std::string second = *render_manifest_json();
  ok = check(first == second, "manifest output is deterministic") && ok;
  ok = check(first.rfind("{\"schema\":\"reflectsan.manifest.v1\","
                         "\"sites\":[",
                         0) == 0U,
             "manifest schema prefix") &&
       ok;
  ok = check(!first.empty() && first.back() == '\n',
             "manifest ends with newline") &&
       ok;
  ok = check(reflect::sanitize::runtime::site_manifest_valid(),
             "runtime manifest validation") &&
       ok;
  const auto sites = reflect::sanitize::runtime::site_manifest();
  ok = check(sites.size() == 25U, "manifest site count") && ok;
  std::size_t site_id_count = 0;
  std::size_t search = 0;
  while ((search = first.find("\"site_id\":", search)) != std::string::npos) {
    ++site_id_count;
    search += 10U;
  }
  ok = check(site_id_count == sites.size(), "manifest renders every site") && ok;
  for (std::size_t index = 0; index < sites.size(); ++index) {
    const std::string marker =
        "{\"site_id\":" + std::to_string(sites[index].site_id) +
        ",\"site_key\":" + std::to_string(sites[index].site_key);
    ok = check(first.find(marker) != std::string::npos,
               "manifest contains sorted site descriptor") &&
         ok;
    if (index > 0U) {
      ok = check(sites[index - 1U].site_id < sites[index].site_id,
                 "manifest site ids are sorted") &&
           ok;
    }
  }
  ok = check(first.find("\"proof_status\":\"checked\"") != std::string::npos,
             "manifest includes proof status") &&
       ok;
  ok = check(first.find("\"proof_rule\":null") != std::string::npos,
             "manifest renders absent proof rule as null") &&
       ok;
  std::string out;
  std::string err;
  const std::vector<std::string_view> args{"manifest"};
  const int status = run_cli(args, {}, out, err);
  ok = check(status == 0, "manifest command exits zero") && ok;
  ok = check(out == first, "manifest command output matches library") && ok;
  ok = check(err.empty(), "manifest command has no stderr") && ok;
  if (ok) {
    std::cout << "sanitize.tool.manifest: ok\n";
  }
  return ok ? 0 : 1;
}

int run_inspect() {
  bool ok = true;
  const std::string canonical = canonical_report();
  const auto inspected = inspect_report(canonical);
  ok = check(inspected.has_value(), "canonical report inspects") && ok;
  if (inspected.has_value()) {
    ok = check(*inspected == canonical, "canonical report round-trips") && ok;
  }

  std::string whitespace = canonical;
  const std::string compact =
      "{\"schema\":\"reflectsan.report.v1\",\"mode\":\"full\","
      "\"input_size\":32,\"error_count\":1,\"dropped_count\":0,"
      "\"errors\":[";
  ok = check(whitespace.rfind(compact, 0) == 0U,
             "fixture starts with canonical prefix") &&
       ok;
  whitespace.insert(1, "\n  ");
  const auto sparse = inspect_report(whitespace);
  ok = check(sparse.has_value() && *sparse == canonical,
             "whitespace normalizes to canonical bytes") &&
       ok;
  std::string spaced = canonical;
  std::size_t colon = 0;
  while ((colon = spaced.find("\":", colon)) != std::string::npos) {
    spaced.insert(colon + 2U, " ");
    colon += 4U;
  }
  const auto colon_spaced = inspect_report(spaced);
  ok = check(colon_spaced.has_value() && *colon_spaced == canonical,
             "spaces after colons normalize to canonical bytes") &&
       ok;

  report_entry first_entry = make_entry(0, "first");
  report_entry second_entry =
      make_entry(1,
                 "second \"quoted\"\n\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80",
                 {owned_provenance{"dom", 42, "context"}});
  const std::vector<report_entry> ordered{first_entry, second_entry};
  const std::string canonical_two = render_entries(ordered);
  std::string reordered = "{\"errors\":[";
  reflect::sanitize::core::append_report_entry_json(reordered, second_entry);
  reordered.push_back(',');
  reflect::sanitize::core::append_report_entry_json(reordered, first_entry);
  reordered += "],\"dropped_count\":0,\"error_count\":2,\"input_size\":32,"
               "\"mode\":\"full\",\"schema\":\"reflectsan.report.v1\"}\n";
  const auto canonicalized = inspect_report(reordered);
  ok = check(canonicalized.has_value(), "reordered report inspects") && ok;
  if (canonicalized.has_value()) {
    ok = check(*canonicalized == canonical_two,
               "entries reorder by thread and sequence") &&
         ok;
  }
  const auto escaped = inspect_report(canonical_two);
  ok = check(escaped.has_value() && *escaped == canonical_two,
             "escaped strings round-trip") &&
       ok;
  ok = check(canonical_two.find("\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80") !=
                 std::string::npos,
             "canonical report emits valid UTF-8 bytes") &&
       ok;
  ok = check(canonical_two.find("\\u00c3\\u00a9") == std::string::npos,
             "canonical report does not byte-wise escape UTF-8") &&
       ok;
  std::string unicode_escaped = canonical_two;
  ok = check(replace_once(unicode_escaped, "\xc3\xa9", "\\u00e9"),
             "unicode escape replacement") &&
       ok;
  const auto canonical_unicode = inspect_report(unicode_escaped);
  ok = check(canonical_unicode.has_value() &&
                 *canonical_unicode == canonical_two,
             "unicode escapes decode to canonical UTF-8") &&
       ok;

  ok = expect_inspect_error("{\"schema\":", inspect_error_kind::invalid_json,
                            "invalid JSON: unexpected end of input at byte 10",
                            "truncated JSON") &&
       ok;
  std::string bad_schema = canonical;
  ok = check(replace_once(bad_schema, "reflectsan.report.v1",
                          "reflectsan.report.v2"),
             "schema replacement") &&
       ok;
  ok = expect_inspect_error(bad_schema, inspect_error_kind::invalid_schema,
                            "invalid report: unsupported report schema",
                            "unsupported schema") &&
       ok;

  std::string bad_mode = canonical;
  ok = check(replace_once(bad_mode, "\"mode\":\"full\"", "\"mode\":\"slow\""),
             "mode replacement") &&
       ok;
  ok = expect_inspect_error(bad_mode, inspect_error_kind::invalid_schema,
                            "invalid report: report mode is unknown",
                            "unknown mode") &&
       ok;

  std::string bad_count = canonical;
  ok = check(replace_once(bad_count, "\"error_count\":1",
                          "\"error_count\":2"),
             "count replacement") &&
       ok;
  ok = expect_inspect_error(
      bad_count, inspect_error_kind::invalid_schema,
      "invalid report: report error_count does not match errors length",
      "error count mismatch") &&
       ok;

  std::string bad_category = canonical;
  ok = check(replace_once(bad_category, "\"category\":\"reflect\"",
                          "\"category\":\"address\""),
             "category replacement") &&
       ok;
  ok = expect_inspect_error(
      bad_category, inspect_error_kind::invalid_schema,
      "invalid report: error category does not match the diagnostic code",
      "category mismatch") &&
       ok;

  std::string bad_name = canonical;
  ok = check(replace_once(bad_name, "\"name\":\"dom_child_index_out_of_range\"",
                          "\"name\":\"dom_node_kind_invalid\""),
             "name replacement") &&
       ok;
  ok = expect_inspect_error(
      bad_name, inspect_error_kind::invalid_schema,
      "invalid report: error name does not match the diagnostic code",
      "name mismatch") &&
       ok;

  std::string bad_field = canonical;
  ok = check(replace_once(bad_field, "\"dropped_count\":0,",
                          "\"dropped_count\":0,\"extra\":1,"),
             "unknown field replacement") &&
       ok;
  ok = expect_inspect_error(
      bad_field, inspect_error_kind::invalid_schema,
      "invalid report: report has unexpected field set", "unknown field") &&
       ok;

  std::string bad_sequence = canonical;
  ok = check(replace_once(bad_sequence, "\"sequence\":0", "\"sequence\":1"),
             "sequence replacement") &&
       ok;
  ok = expect_inspect_error(
      bad_sequence, inspect_error_kind::invalid_schema,
      "invalid report: per-thread error sequences are not contiguous",
      "non-contiguous sequence") &&
       ok;

  report_entry duplicate_first = make_entry(0, "duplicate");
  report_entry duplicate_second = make_entry(1, "duplicate");
  const std::string duplicate_report =
      render_entries({duplicate_first, duplicate_second});
  ok = expect_inspect_error(
      duplicate_report, inspect_error_kind::invalid_schema,
      "invalid report: report contains duplicate error entries",
      "duplicate entries") &&
       ok;

  const std::vector<std::string_view> args{"inspect", "-"};
  std::string out;
  std::string err;
  int status = run_cli(args, canonical, out, err);
  ok = check(status == 0 && out == canonical && err.empty(),
             "inspect stdin succeeds") &&
       ok;
  const std::string bad_json = "{";
  out.clear();
  err.clear();
  status = run_cli(args, bad_json, out, err);
  ok = check(status == 2 && out.empty() &&
                 err == "reflectsan inspect: invalid JSON: expected object "
                        "key at byte 1\n",
             "inspect invalid stdin exits two") &&
       ok;
  if (ok) {
    std::cout << "sanitize.tool.inspect: ok\n";
  }
  return ok ? 0 : 1;
}

int run_cli_checks() {
  bool ok = true;
  std::string out;
  std::string err;
  {
    failing_streambuf failing_output;
    std::ostream failed_out{&failing_output};
    std::ostringstream captured_err;
    ok = check(write_cli_output(failed_out, captured_err, "payload",
                                "warning\n", 0) == 3,
               "stdout write failure returns three") &&
         check(captured_err.str() == "warning\n",
               "stdout failure still writes stderr") &&
         ok;
    failing_streambuf failing_error;
    std::ostream failed_err{&failing_error};
    std::ostringstream captured_out;
    ok = check(write_cli_output(captured_out, failed_err, "payload",
                                "warning\n", 0) == 0,
               "stderr failure keeps status") &&
         check(captured_out.str() == "payload",
               "stderr failure still writes stdout") &&
         ok;
  }

  int status = run_cli({}, {}, out, err);
  ok = check(status == 3 && out.empty() && err == usage_text,
             "empty command is a usage error") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> unknown{"bogus"};
  status = run_cli(unknown, {}, out, err);
  ok = check(status == 3 && out.empty() && err == usage_text,
             "unknown command is a usage error") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> manifest_extra{"manifest", "extra"};
  status = run_cli(manifest_extra, {}, out, err);
  ok = check(status == 3 && out.empty() && err == usage_text,
             "manifest rejects extra arguments") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> inspect_missing{"inspect"};
  status = run_cli(inspect_missing, {}, out, err);
  ok = check(status == 3 && out.empty() && err == usage_text,
             "inspect requires a path") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> inspect_absent{"inspect", "/nonexistent"};
  status = run_cli(inspect_absent, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan inspect: cannot read report file\n",
             "inspect unreadable file exits three") &&
       ok;

  out.clear();
  err.clear();
  std::error_code cleanup_error;
  const std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      "reflectsan_tool_test_report_dir";
  std::filesystem::remove_all(directory, cleanup_error);
  std::filesystem::create_directories(directory, cleanup_error);
  const std::string directory_text = directory.string();
  const std::vector<std::string_view> inspect_directory{
      "inspect", directory_text};
  status = run_cli(inspect_directory, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan inspect: cannot read report file\n",
             "inspect directory reports unreadable input") &&
       ok;
  std::filesystem::remove_all(directory, cleanup_error);

  out.clear();
  err.clear();
  const std::filesystem::path oversized =
      std::filesystem::temp_directory_path() /
      "reflectsan_tool_test_oversized_report.json";
  std::filesystem::remove(oversized, cleanup_error);
  {
    std::ofstream stream{oversized, std::ios::binary};
    stream.close();
  }
  std::filesystem::resize_file(oversized, max_report_file_bytes + 1U,
                               cleanup_error);
  const std::string oversized_text = oversized.string();
  const std::vector<std::string_view> inspect_oversized{
      "inspect", oversized_text};
  status = run_cli(inspect_oversized, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan inspect: cannot read report file\n",
             "inspect oversized report reports unreadable input") &&
       ok;
  std::filesystem::remove(oversized, cleanup_error);

#if defined(__unix__) || defined(__APPLE__)
  out.clear();
  err.clear();
  const std::filesystem::path fifo =
      std::filesystem::temp_directory_path() /
      "reflectsan_tool_test_report_fifo";
  std::filesystem::remove(fifo, cleanup_error);
  const std::string fifo_text = fifo.string();
  if (::mkfifo(fifo_text.c_str(), 0600) == 0) {
    const std::vector<std::string_view> inspect_fifo{"inspect", fifo_text};
    status = run_cli(inspect_fifo, {}, out, err);
    ok = check(status == 3 && out.empty() &&
                   err == "reflectsan inspect: cannot read report file\n",
               "inspect fifo reports unreadable input") &&
         ok;
    std::filesystem::remove(fifo, cleanup_error);
  }
#endif

  const std::string canonical = canonical_report();
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() /
      "reflectsan_tool_test_report.json";
  {
    std::ofstream stream{path, std::ios::binary};
    stream.write(canonical.data(),
                 static_cast<std::streamsize>(canonical.size()));
  }
  out.clear();
  err.clear();
  const std::string path_text = path.string();
  std::string nul_path = path_text;
  nul_path.push_back('\0');
  nul_path += "junk";
  const std::vector<std::string_view> inspect_nul{
      "inspect", std::string_view{nul_path}};
  status = run_cli(inspect_nul, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan inspect: cannot read report file\n",
             "inspect rejects path with embedded NUL") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> inspect_file{
      "inspect", path_text};
  status = run_cli(inspect_file, {}, out, err);
  ok = check(status == 0 && out == canonical && err.empty(),
             "inspect file succeeds") &&
       ok;

  const std::filesystem::path replay_input_path =
      std::filesystem::temp_directory_path() /
      "reflectsan_tool_test_input.bin";
  const std::string replay_payload = "payload";
  {
    std::ofstream stream{replay_input_path, std::ios::binary};
    stream.write(replay_payload.data(),
                 static_cast<std::streamsize>(replay_payload.size()));
  }
  const std::string replay_input_text = replay_input_path.string();
  const auto full_options = parse_runtime_options("mode=full");
  ok = check(full_options.has_value(), "replay full options parsed") && ok;
  const std::string canonical_options =
      full_options.has_value() ? canonical_replay_options(*full_options)
                               : std::string{};
  out.clear();
  err.clear();
  const std::vector<std::string_view> replay_args{
      "replay", "--mode", "full", "--options", canonical_options,
      "--input", replay_input_text, "--report", path_text};
  status = run_cli(replay_args, {}, out, err);
  ok = check(status == 0 && out == canonical && err.empty(),
             "replay succeeds and prints canonical report") &&
       ok;

  const auto fuzz_options =
      parse_runtime_options("mode=fuzz artifact_dir=/tmp/reflectsan");
  ok = check(fuzz_options.has_value(), "replay fuzz options parsed") && ok;
  const std::string fuzz_canonical =
      fuzz_options.has_value() ? canonical_replay_options(*fuzz_options)
                               : std::string{};
  out.clear();
  err.clear();
  const std::vector<std::string_view> replay_fuzz{
      "replay", "--mode", "fuzz", "--options", fuzz_canonical,
      "--input", replay_input_text, "--report", path_text};
  status = run_cli(replay_fuzz, {}, out, err);
  ok = check(status == 0 && out == canonical && err.empty(),
             "replay accepts canonical fuzz options") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> replay_mismatched_mode{
      "replay", "--mode", "fast", "--options", canonical_options,
      "--input", replay_input_text, "--report", path_text};
  status = run_cli(replay_mismatched_mode, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan replay: mode does not match "
                        "--options\n",
             "replay rejects mismatched mode") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> replay_missing_report{
      "replay", "--mode", "full", "--options", canonical_options,
      "--input", replay_input_text};
  status = run_cli(replay_missing_report, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan replay: missing --report\n",
             "replay requires report path") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> replay_missing_input{
      "replay", "--mode", "full", "--options", canonical_options,
      "--input", "/nonexistent/reflectsan-input.bin", "--report",
      path_text};
  status = run_cli(replay_missing_input, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan replay: cannot read input file\n",
             "replay rejects unreadable input") &&
       ok;

  std::error_code ignored;
  std::filesystem::remove(replay_input_path, ignored);
  std::filesystem::remove(path, ignored);
  if (ok) {
    std::cout << "sanitize.tool.cli: ok\n";
  }
  return ok ? 0 : 1;
}

int run_compile_run_checks() {
  bool ok = true;
  std::string out;
  std::string err;
  int status = run_cli(std::vector<std::string_view>{"help"}, {}, out, err);
  ok = check(status == 0 && out == usage_text && err.empty(),
             "help prints usage") &&
       ok;

  out.clear();
  err.clear();
  status = run_cli(std::vector<std::string_view>{"compile"}, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan compile: missing command after --\n",
             "compile requires a command") &&
       ok;

  out.clear();
  err.clear();
  std::string nul_command = "g++";
  nul_command.push_back('\0');
  const std::vector<std::string_view> compile_nul{
      "compile", "--", "g++", std::string_view{nul_command}};
  status = run_cli(compile_nul, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan compile: argument contains NUL byte\n",
             "compile rejects command argument with embedded NUL") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> compile_bad_flag{
      "compile", "--bogus", "--", "g++"};
  status = run_cli(compile_bad_flag, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan compile: unknown argument: --bogus\n",
             "compile rejects unknown argument") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> compile_bad_mode{
      "compile", "--mode", "slow", "--dry-run", "--", "g++"};
  status = run_cli(compile_bad_mode, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err ==
                     "reflectsan compile: mode must be fast, full, fuzz, "
                     "or ci\n",
             "compile rejects invalid mode") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> compile_dry_run{
      "compile", "--mode", "fast", "--dry-run", "--", "g++", "-c", "a.cpp"};
  status = run_cli(compile_dry_run, {}, out, err);
  ok = check(
           status == 0 && err.empty() &&
               out ==
                   "g++ -DREFLECTSAN_ENABLED=1 -DREFLECTSAN_WITNESS=1 "
                   "'-DREFLECTSAN_DEFAULT_MODE=\"fast\"' -c a.cpp\n",
           "compile dry run renders command") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_dry_run{
      "run", "--mode", "full", "--options",
      "report_limit=4,continue_mode=true", "--dry-run", "--", "/bin/echo",
      "hi"};
  status = run_cli(run_dry_run, {}, out, err);
  ok = check(status == 0 && err.empty() &&
                 out ==
                     "REFLECTSAN_OPTIONS=mode=full,report_limit=4,"
                     "continue_mode=true /bin/echo hi\n",
             "run dry run renders environment and command") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_quoted{
      "run", "--dry-run", "--", "tool", "a b", "it's"};
  status = run_cli(run_quoted, {}, out, err);
  ok = check(status == 0 && err.empty() &&
                 out == "tool 'a b' 'it'\\''s'\n",
             "run dry run quotes arguments") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_duplicate_options{
      "run", "--options=", "--options=mode=full", "--dry-run", "--",
      "/bin/true"};
  status = run_cli(run_duplicate_options, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err ==
                     "reflectsan run: options specified more than once\n",
             "run rejects duplicate options") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_bad_options{
      "run", "--options", "bogus=1", "--dry-run", "--", "/bin/true"};
  status = run_cli(run_bad_options, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err ==
                     "reflectsan run: unknown_key: bogus: unknown option "
                     "key\n",
             "run rejects invalid options") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_missing{
      "run", "--mode", "full"};
  status = run_cli(run_missing, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err == "reflectsan run: missing command after --\n",
             "run requires a command") &&
       ok;

#if defined(__unix__) || defined(__APPLE__)
  out.clear();
  err.clear();
  const std::vector<std::string_view> run_execute{
      "run", "--mode", "full", "--options", "report_limit=4", "--", "/bin/sh",
      "-c",
      "test \"$REFLECTSAN_OPTIONS\" = \"mode=full,report_limit=4\" && exit 7"};
  status = run_cli(run_execute, {}, out, err);
  ok = check(status == 7 && out.empty() && err.empty(),
             "run sets options and returns child exit code") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> compile_execute{
      "compile", "--mode", "full", "--", "/bin/true"};
  status = run_cli(compile_execute, {}, out, err);
  ok = check(status == 0 && out.empty() && err.empty(),
             "compile wrapper executes command") &&
       ok;

  out.clear();
  err.clear();
  const std::vector<std::string_view> run_absent{
      "run", "--dry-run", "--", "/nonexistent/reflectsan-command"};
  status = run_cli(run_absent, {}, out, err);
  ok = check(status == 0 && err.empty(),
             "run dry run does not execute command") &&
       ok;
  out.clear();
  err.clear();
  const std::vector<std::string_view> run_absent_execute{
      "run", "--", "/nonexistent/reflectsan-command"};
  status = run_cli(run_absent_execute, {}, out, err);
  ok = check(status == 3 && out.empty() &&
                 err.find("reflectsan run: cannot execute "
                          "/nonexistent/reflectsan-command: ") == 0U,
             "run reports spawn failure") &&
       ok;
#endif

  if (ok) {
    std::cout << "sanitize.tool.compile_run: ok\n";
  }
  return ok ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc != 2) {
    std::cerr << "usage: reflectsan_tool_tests "
                 "<manifest|inspect|cli|compile_run>\n";
    return 1;
  }
  const std::string_view selected{argv[1]};
  if (selected == "manifest") {
    return run_manifest();
  }
  if (selected == "inspect") {
    return run_inspect();
  }
  if (selected == "cli") {
    return run_cli_checks();
  }
  if (selected == "compile_run") {
    return run_compile_run_checks();
  }
  std::cerr << "unknown tool test\n";
  return 1;
}
