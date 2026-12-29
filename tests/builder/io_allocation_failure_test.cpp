#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <new>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>

import reflect;

namespace {

enum class failure_kind { none, bad_alloc, length_error };

bool armed = false;
bool count_only = false;
bool persistent = false;
failure_kind injected_kind = failure_kind::none;
std::size_t allocation_count = 0;
std::size_t fail_index = 0;
int triggered_allocations = 0;

class injection_guard {
 public:
  injection_guard(failure_kind kind, std::size_t index, bool persistent_fail,
                  bool count = false) noexcept {
    allocation_count = 0;
    fail_index = index;
    injected_kind = kind;
    persistent = persistent_fail;
    count_only = count;
    armed = true;
  }
  ~injection_guard() {
    armed = false;
    count_only = false;
    persistent = false;
    injected_kind = failure_kind::none;
  }
  injection_guard(const injection_guard&) = delete;
  injection_guard& operator=(const injection_guard&) = delete;
};

struct injected_length_error : std::length_error {
  injected_length_error() : std::length_error("") {}
  const char* what() const noexcept override {
    return "injected length error";
  }
};

int failures = 0;

void check(bool condition, const char* label, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s: %s\n", label, what);
    ++failures;
  }
}

template <class Call>
std::size_t count_allocations(const char* label, Call&& call) {
  bool succeeded = false;
  {
    injection_guard guard{failure_kind::bad_alloc, 0, false, true};
    auto result = call();
    succeeded = result.has_value();
  }
  check(succeeded, label, "baseline call succeeded");
  return allocation_count;
}

template <class Result, class Call>
void check_one_shot_failure(const char* label, Call&& call,
                            std::size_t index, failure_kind kind,
                            const std::string& expected_message) {
  std::optional<Result> result_storage;
  bool threw = false;
  triggered_allocations = 0;
  {
    injection_guard guard{kind, index, false};
    try {
      result_storage.emplace(call());
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "allocator failure escaped");
  check(triggered_allocations == 1, label,
        "one-shot failure was not triggered");
  if (!result_storage) {
    return;
  }
  const Result& result = *result_storage;
  check(!result.has_value(), label, "failed call returned a value");
  if (!result.has_value()) {
    check(result.error().code == reflect::engine::error_code::custom, label,
          "wrong error code");
    if (std::string_view{result.error().message} != expected_message) {
      check(false, label, "wrong error message");
      std::fprintf(stderr, "  actual message: %s\n",
                   result.error().message.c_str());
    }
  }
}

template <class Result, class Call>
void check_persistent_failure(const char* label, Call&& call,
                              std::size_t index, failure_kind kind) {
  std::optional<Result> result_storage;
  bool threw = false;
  triggered_allocations = 0;
  {
    injection_guard guard{kind, index, true};
    try {
      result_storage.emplace(call());
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "persistent failure escaped");
  check(triggered_allocations > 0, label,
        "persistent failure was not triggered");
  if (!result_storage) {
    return;
  }
  const Result& result = *result_storage;
  check(!result.has_value(), label,
        "persistent failure returned a value");
  if (!result.has_value()) {
    check(result.error().code == reflect::engine::error_code::custom, label,
          "wrong persistent error code");
    check(std::string_view{result.error().message} == "out of memory", label,
          "wrong persistent fallback message");
  }
}

}  // namespace

[[gnu::noinline]] void* operator new(std::size_t size) {
  if (armed) {
    const std::size_t index = allocation_count++;
    if (!count_only &&
        (persistent ? index >= fail_index : index == fail_index)) {
      ++triggered_allocations;
      if (injected_kind == failure_kind::length_error) {
        throw injected_length_error{};
      }
      throw std::bad_alloc{};
    }
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  return pointer;
}

[[gnu::noinline]] void* operator new[](std::size_t size) {
  return ::operator new(size);
}

[[gnu::noinline]] void* operator new(std::size_t size,
                                     const std::nothrow_t&) noexcept {
  try {
    return ::operator new(size);
  } catch (...) {
    return nullptr;
  }
}

[[gnu::noinline]] void* operator new[](std::size_t size,
                                       const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](size);
  } catch (...) {
    return nullptr;
  }
}

[[gnu::noinline]] void operator delete(void* pointer) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete(void* pointer,
                                        std::size_t) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer,
                                          std::size_t) noexcept {
  std::free(pointer);
}

int main() {
  const auto stamp =
      std::chrono::steady_clock::now().time_since_epoch().count();
  static int instance = 0;
  const std::filesystem::path directory =
      std::filesystem::temp_directory_path() /
      ("reflect_io_allocation_failure_" + std::to_string(stamp) + "_" +
       std::to_string(instance++));
  std::error_code filesystem_error;
  std::filesystem::create_directories(directory, filesystem_error);
  if (filesystem_error) {
    std::fputs("cannot create temporary directory\n", stderr);
    return 1;
  }
  const std::filesystem::path path =
      directory / "reflect_io_allocation_failure_payload.json";
  const std::string payload =
      "{\"payload\":\"" + std::string(4096, 'x') + "\"}";
  auto written = reflect::json::io::write_text_file(path, payload);
  if (!written) {
    std::fputs("cannot write temporary payload\n", stderr);
    return 1;
  }

  const std::string path_text = path.string();
  const std::string expected_bad_alloc =
      "failed to allocate memory while reading file '" + path_text + "'";
  const std::string expected_too_large =
      "content too large for file '" + path_text + "'";
  const reflect::json::io::parse_options options{};

  const std::size_t read_count = count_allocations(
      "read_text_file baseline",
      [&] { return reflect::json::io::read_text_file(path); });
  check(read_count > 1U, "read_text_file baseline",
        "expected setup and content allocations");
  check(count_allocations("parse_file baseline",
                          [&] {
                            return reflect::json::io::parse_file(path,
                                                                 options);
                          }) > 0U,
        "parse_file baseline", "expected parse allocations");

  for (std::size_t index = 0; index < read_count; ++index) {
    const std::string index_text = std::to_string(index);
    const std::string read_bad_label =
        "read_text_file bad_alloc one-shot [" + index_text + "]";
    const std::string read_length_label =
        "read_text_file length_error one-shot [" + index_text + "]";
    const std::string parse_bad_label =
        "parse_file bad_alloc one-shot [" + index_text + "]";
    const std::string parse_length_label =
        "parse_file length_error one-shot [" + index_text + "]";
    check_one_shot_failure<
        reflect::engine::result<std::string>>(
        read_bad_label.c_str(),
        [&] { return reflect::json::io::read_text_file(path); }, index,
        failure_kind::bad_alloc, expected_bad_alloc);
    check_one_shot_failure<
        reflect::engine::result<std::string>>(
        read_length_label.c_str(),
        [&] { return reflect::json::io::read_text_file(path); }, index,
        failure_kind::length_error, expected_too_large);
    check_one_shot_failure<
        reflect::engine::result<reflect::engine::document>>(
        parse_bad_label.c_str(),
        [&] { return reflect::json::io::parse_file(path, options); }, index,
        failure_kind::bad_alloc, expected_bad_alloc);
    check_one_shot_failure<
        reflect::engine::result<reflect::engine::document>>(
        parse_length_label.c_str(),
        [&] { return reflect::json::io::parse_file(path, options); }, index,
        failure_kind::length_error, expected_too_large);
  }

  for (std::size_t index = 0; index < read_count; ++index) {
    check_persistent_failure<
        reflect::engine::result<std::string>>(
        "read_text_file persistent bad_alloc",
        [&] { return reflect::json::io::read_text_file(path); }, index,
        failure_kind::bad_alloc);
    check_persistent_failure<
        reflect::engine::result<std::string>>(
        "read_text_file persistent length_error",
        [&] { return reflect::json::io::read_text_file(path); }, index,
        failure_kind::length_error);
  }
  check_persistent_failure<
      reflect::engine::result<reflect::engine::document>>(
      "parse_file persistent bad_alloc",
      [&] { return reflect::json::io::parse_file(path, options); }, 0U,
      failure_kind::bad_alloc);
  check_persistent_failure<
      reflect::engine::result<reflect::engine::document>>(
      "parse_file persistent length_error",
      [&] { return reflect::json::io::parse_file(path, options); }, 0U,
      failure_kind::length_error);

  std::error_code cleanup_error;
  std::filesystem::remove_all(directory, cleanup_error);
  if (failures != 0) {
    std::fprintf(stderr, "%d IO allocation check(s) failed\n", failures);
    return 1;
  }
  std::printf("IO allocation checks passed\n");
  return 0;
}
