#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <iostream>
#include <string>
#include <string_view>
#include <system_error>

import reflect.sanitize.core;
import reflect.sanitize.runtime;

using reflect::sanitize::runtime::active_runtime;
using reflect::sanitize::runtime::build_default_options;
using reflect::sanitize::runtime::check_text_range_witness;
using reflect::sanitize::runtime::parse_mode;
using reflect::sanitize::runtime::reset_runtime;
using reflect::sanitize::runtime::runtime_options;
using reflect::sanitize::runtime::site_engine_builder_finish;
using reflect::sanitize::runtime::write_active_report_json;
using reflect::sanitize::runtime::write_replay_artifact;

namespace {

int fail(const std::string& message) {
  std::cerr << "reflectsan_artifact_probe: " << message << "\n";
  return 1;
}

bool file_ready(const std::filesystem::path& path) {
  std::error_code error;
  return std::filesystem::is_regular_file(path, error) &&
         std::filesystem::file_size(path, error) > 0U && !error;
}

}  // namespace

int main(int argc, char** argv) {
  if (argc < 2 || argc > 3) {
    std::cerr << "usage: reflectsan_artifact_probe <output-dir> [full|fuzz]\n";
    return 2;
  }
  const std::filesystem::path output_dir{argv[1]};
  const std::string mode_text = argc == 3 ? std::string{argv[2]} : "full";
  const auto selected_mode = parse_mode(mode_text);
  if (!selected_mode.has_value()) {
    return fail("unknown mode: " + mode_text);
  }
  std::error_code error;
  std::filesystem::create_directories(output_dir, error);
  if (error) {
    return fail("cannot create output directory");
  }

  const std::string_view input{"{\"reflectsan\":true}"};
  runtime_options options = build_default_options();
  options.selected_mode = *selected_mode;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 32;
  options.artifact_dir = (output_dir / "replay").string();

  reset_runtime(options);
  check_text_range_witness(16, 17, 0, site_engine_builder_finish);
  const auto& state = active_runtime();
  if (state.report.entries().size() != std::size_t{1}) {
    return fail("expected one deterministic witness report entry");
  }

  const std::filesystem::path report_path = output_dir / "report.json";
  std::FILE* report_file = std::fopen(report_path.string().c_str(), "wb");
  if (report_file == nullptr) {
    return fail("cannot open report.json");
  }
  const bool report_written = write_active_report_json(report_file, input.size());
  const bool report_closed = std::fclose(report_file) == 0;
  if (!report_written || !report_closed) {
    return fail("cannot write report.json");
  }

  const auto artifact = write_replay_artifact(options, state.report, input,
                                              input.size());
  if (!artifact.ok()) {
    return fail("cannot write replay artifact");
  }
  const std::filesystem::path replay_dir{artifact.directory};
  for (const char* name : {"input.bin", "report.json", "meta.json",
                           "command.txt"}) {
    if (!file_ready(replay_dir / name)) {
      return fail(std::string{"missing replay artifact: "} + name);
    }
  }
  if (!file_ready(report_path)) {
    return fail("missing report.json");
  }

  reset_runtime(build_default_options());
  std::cout << "report=" << report_path.string() << "\n"
            << "replay=" << replay_dir.string() << "\n";
  return 0;
}
