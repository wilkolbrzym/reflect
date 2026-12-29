#include <cerrno>
#include <csignal>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <new>
#include <string>
#include <string_view>
#include <system_error>
#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

import reflect;
import reflect.sanitize.runtime;

#if defined(REFLECTSAN_TEST_WRAP_NEW)

namespace {

namespace runtime = reflect::sanitize::runtime;

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

thread_local std::size_t allocation_count = 0U;
thread_local std::size_t fail_allocation = fail_none;
thread_local int failure_marker_fd = -1;

void arm_allocation_failure(std::size_t index, int marker_fd) noexcept {
  allocation_count = 0U;
  fail_allocation = index;
  failure_marker_fd = marker_fd;
}

void disarm_allocation_failure() noexcept {
  fail_allocation = fail_none;
  failure_marker_fd = -1;
}

int failures = 0;

void check(bool condition, const std::string& what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what.c_str());
    ++failures;
  }
}

struct child_result {
  bool launched = false;
  bool exited = false;
  int exit_code = -1;
  bool signaled = false;
  int signal = 0;
  bool marker = false;
  std::string stderr_text;
};

std::string read_pipe(int descriptor) {
  std::string output;
  char buffer[4096];
  for (;;) {
    const ssize_t count = ::read(descriptor, buffer, sizeof(buffer));
    if (count > 0) {
      output.append(buffer, static_cast<std::size_t>(count));
      continue;
    }
    if (count < 0 && errno == EINTR) {
      continue;
    }
    break;
  }
  return output;
}

template <class Body>
child_result run_child(Body&& body) {
  child_result result;
  int stderr_pipe[2] = {-1, -1};
  int marker_pipe[2] = {-1, -1};
  if (::pipe(stderr_pipe) != 0 || ::pipe(marker_pipe) != 0) {
    if (stderr_pipe[0] >= 0) {
      ::close(stderr_pipe[0]);
      ::close(stderr_pipe[1]);
    }
    if (marker_pipe[0] >= 0) {
      ::close(marker_pipe[0]);
      ::close(marker_pipe[1]);
    }
    return result;
  }
  std::fflush(nullptr);
  const pid_t pid = ::fork();
  if (pid < 0) {
    ::close(stderr_pipe[0]);
    ::close(stderr_pipe[1]);
    ::close(marker_pipe[0]);
    ::close(marker_pipe[1]);
    return result;
  }
  if (pid == 0) {
    ::close(stderr_pipe[0]);
    ::close(marker_pipe[0]);
    if (::dup2(stderr_pipe[1], STDERR_FILENO) < 0) {
      ::_exit(95);
    }
    if (stderr_pipe[1] != STDERR_FILENO) {
      ::close(stderr_pipe[1]);
    }
    const rlimit no_core{0U, 0U};
    static_cast<void>(::setrlimit(RLIMIT_CORE, &no_core));
    body(marker_pipe[1]);
    ::close(marker_pipe[1]);
    ::_exit(96);
  }
  result.launched = true;
  ::close(stderr_pipe[1]);
  ::close(marker_pipe[1]);
  result.stderr_text = read_pipe(stderr_pipe[0]);
  const std::string marker_text = read_pipe(marker_pipe[0]);
  result.marker = marker_text.find('F') != std::string::npos;
  ::close(stderr_pipe[0]);
  ::close(marker_pipe[0]);
  int status = 0;
  for (;;) {
    const pid_t waited = ::waitpid(pid, &status, 0);
    if (waited >= 0) {
      break;
    }
    if (errno != EINTR) {
      return result;
    }
  }
  result.exited = WIFEXITED(status) != 0;
  if (result.exited) {
    result.exit_code = WEXITSTATUS(status);
  }
  result.signaled = WIFSIGNALED(status) != 0;
  if (result.signaled) {
    result.signal = WTERMSIG(status);
  }
  return result;
}

std::filesystem::path make_temp_directory(std::string_view prefix) {
  const std::filesystem::path base =
      std::filesystem::temp_directory_path();
  const std::string stem =
      std::string{prefix} + "-" + std::to_string(::getpid());
  for (std::size_t attempt = 0U;; ++attempt) {
    const std::filesystem::path candidate =
        base / (stem + "-" + std::to_string(attempt));
    std::error_code error;
    if (std::filesystem::create_directory(candidate, error)) {
      return candidate;
    }
    if (error) {
      check(false, "cannot create temporary directory '" +
                       candidate.string() + "': " + error.message());
      return {};
    }
  }
}

void validate_report(const std::string& text, std::string_view expected_mode,
                     std::int64_t expected_input_size,
                     std::int64_t expected_error_count,
                     std::int64_t expected_dropped_count,
                     std::uint32_t expected_site_id, const char* label) {
  const auto parsed = reflect::json::parse(text);
  check(parsed.has_value(), std::string{label} + ": report parses as JSON");
  if (!parsed.has_value()) {
    std::fprintf(stderr, "report output: %s\n", text.c_str());
    return;
  }
  const auto& document = *parsed;
  check(!text.empty() && text.back() == '\n',
        std::string{label} + ": report ends with newline");
  check(std::string_view{document["schema"].as_string()} ==
            "reflectsan.report.v1",
        std::string{label} + ": report schema");
  check(std::string_view{document["mode"].as_string()} == expected_mode,
        std::string{label} + ": report mode");
  check(document["input_size"].as_int64() == expected_input_size,
        std::string{label} + ": report input size");
  check(document["error_count"].as_int64() == expected_error_count,
        std::string{label} + ": report error count");
  check(document["dropped_count"].as_int64() == expected_dropped_count,
        std::string{label} + ": report dropped count");
  check(document["errors"].size() ==
            static_cast<std::size_t>(expected_error_count),
        std::string{label} + ": report entry count");
  if (expected_error_count > 0) {
    const auto first = document["errors"][std::size_t{0}];
    check(first["site_id"].as_int64() ==
              static_cast<std::int64_t>(expected_site_id),
          std::string{label} + ": retained report site id");
  }
}

void run_fatal_exit_two_child(int marker_fd) {
  runtime::runtime_options options = runtime::build_default_options();
  options.selected_mode = runtime::mode::ci;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 4U;
  runtime::reset_runtime(options);
  runtime::check_builder_mark_witness(
      5U, 2U, runtime::site_engine_builder_push);

  runtime::runtime_state& state = runtime::active_runtime();
  state.options.continue_mode = false;
  state.options.exit_on_error = true;
  arm_allocation_failure(0U, marker_fd);
  runtime::check_text_range_witness(
      16U, 17U, 0U, runtime::site_engine_builder_finish);
  disarm_allocation_failure();
  std::exit(90);
}

void run_fuzz_replay_child(const std::string& artifact_dir,
                           int marker_fd) {
  runtime::runtime_options options = runtime::build_default_options();
  options.selected_mode = runtime::mode::fuzz;
  options.continue_mode = true;
  options.exit_on_error = false;
  options.report_limit = 1U;
  options.artifact_dir = artifact_dir;
  runtime::reset_runtime(options);

  constexpr std::string_view initial{"\xC0\xAF", 2U};
  runtime::check_utf8_witness(initial, runtime::site_ondemand_decode_token);

  runtime::runtime_state& state = runtime::active_runtime();
  state.options.continue_mode = false;
  state.options.exit_on_error = true;
  arm_allocation_failure(0U, marker_fd);
  constexpr std::string_view fatal_input{"\xED\xA0\x80", 3U};
  runtime::check_utf8_witness(fatal_input,
                              runtime::site_ondemand_decode_token);
  disarm_allocation_failure();
  std::exit(90);
}

void test_fatal_exit_two_allocation_failure() {
  const child_result result =
      run_child([](int marker_fd) { run_fatal_exit_two_child(marker_fd); });
  check(result.launched, "fatal witness child launched");
  if (!result.launched) {
    return;
  }
  check(result.marker, "fatal witness report allocation failure injected");
  check(result.exited && !result.signaled,
        "fatal witness child exited instead of terminating");
  check(result.exit_code == 2,
        "fatal witness exits with configured status 2");
  validate_report(result.stderr_text, "ci", 16, 1, 0,
                  runtime::site_engine_builder_push,
                  "fatal witness streaming report");
}

void test_fuzz_replay_allocation_failure() {
  const std::filesystem::path root =
      make_temp_directory("reflectsan-fuzz-allocation-test");
  if (root.empty()) {
    return;
  }
  const std::string root_text = root.string();
  const child_result result =
      run_child([&root_text](int marker_fd) {
        run_fuzz_replay_child(root_text, marker_fd);
      });
  check(result.launched, "fuzz replay child launched");
  if (result.launched) {
    check(result.marker, "fuzz replay allocation failure injected");
    check(result.signaled && !result.exited,
          "fuzz replay violation aborts after allocation failure");
    check(result.signal == SIGABRT,
          "fuzz replay violation uses configured abort action");
    validate_report(result.stderr_text, "fuzz", 3, 1, 1,
                    runtime::site_ondemand_decode_token,
                    "fuzz replay streaming report");
    std::error_code status_error;
    const bool is_directory = std::filesystem::is_directory(root, status_error);
    check(is_directory && !status_error,
          "fuzz replay artifact root remains a directory");
    status_error.clear();
    const bool empty = std::filesystem::is_empty(root, status_error);
    check(empty && !status_error,
          "fuzz replay allocation failure publishes no partial artifact");
  }
  std::error_code cleanup_error;
  std::filesystem::remove_all(root, cleanup_error);
  check(!cleanup_error, "fuzz replay temporary directory removed");
}

}  // namespace

extern "C" {

void* __real__Znwm(std::size_t size);

void* __wrap__Znwm(std::size_t size) {
  const std::size_t index = allocation_count++;
  if (index == fail_allocation) {
    fail_allocation = fail_none;
    if (failure_marker_fd >= 0) {
      const char marker = 'F';
      const ssize_t written = ::write(failure_marker_fd, &marker, 1);
      static_cast<void>(written);
    }
    throw std::bad_alloc{};
  }
  return __real__Znwm(size);
}

}  // extern "C"

int main(int argc, char** argv) {
  if (argc != 2) {
    std::fprintf(stderr,
                 "usage: %s <fatal-exit-two|fuzz-replay>\n", argv[0]);
    return 2;
  }
  const std::string_view selected{argv[1]};
  if (selected == "fatal-exit-two") {
    test_fatal_exit_two_allocation_failure();
  } else if (selected == "fuzz-replay") {
    test_fuzz_replay_allocation_failure();
  } else {
    std::fprintf(stderr, "unknown test mode: %s\n", argv[1]);
    return 2;
  }
  if (failures != 0) {
    std::fprintf(stderr, "%d witness allocation check(s) failed\n", failures);
    return 1;
  }
  return 0;
}

#endif  // REFLECTSAN_TEST_WRAP_NEW
