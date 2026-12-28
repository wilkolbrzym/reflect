#include "reflectsan_rt.h"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <new>
#include <string>

namespace {

bool fail_next_allocation = false;
int triggered_allocations = 0;

class fail_allocation_guard {
 public:
  fail_allocation_guard() noexcept { fail_next_allocation = true; }
  ~fail_allocation_guard() { fail_next_allocation = false; }
  fail_allocation_guard(const fail_allocation_guard&) = delete;
  fail_allocation_guard& operator=(const fail_allocation_guard&) = delete;
};

}  // namespace

void* operator new(std::size_t size) {
  if (fail_next_allocation) {
    fail_next_allocation = false;
    ++triggered_allocations;
    throw std::bad_alloc{};
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  return pointer;
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void operator delete(void* pointer) noexcept { std::free(pointer); }

void operator delete(void* pointer, std::size_t) noexcept {
  std::free(pointer);
}

void operator delete[](void* pointer) noexcept { std::free(pointer); }

void operator delete[](void* pointer, std::size_t) noexcept {
  std::free(pointer);
}

namespace {

int require(bool condition, const char* message) {
  if (!condition) {
    std::fputs(message, stderr);
    std::fputc('\n', stderr);
    return 1;
  }
  return 0;
}

}  // namespace

int main() {
  reflectsan_rt_options options;
  reflectsan_rt_option_error option_error;
  if (reflectsan_rt_parse_options("mode=full", &options, &option_error) != 1) {
    std::fputs("parse options failed\n", stderr);
    return 1;
  }
  const std::filesystem::path root =
      std::filesystem::temp_directory_path() /
      "reflectsan_rt_replay_allocation_test";
  std::error_code cleanup_error;
  std::filesystem::remove_all(root, cleanup_error);
  const std::string root_text = root.string();
  if (root_text.size() + 1U > sizeof(options.artifact_dir)) {
    std::fputs("temp path too long\n", stderr);
    return 1;
  }
  std::memcpy(options.artifact_dir, root_text.c_str(), root_text.size() + 1U);

  reflectsan_rt_report_state report;
  if (reflectsan_rt_report_init(&report, 4U) != 1) {
    std::fputs("report init failed\n", stderr);
    return 1;
  }
  reflectsan_rt_replay_artifact artifact;
  std::memset(&artifact, 0xA5, sizeof(artifact));
  reflectsan_rt_replay_error error;
  std::memset(&error, 0x5A, sizeof(error));
  triggered_allocations = 0;
  bool threw = false;
  int status = -1;
  {
    fail_allocation_guard guard;
    try {
      status = reflectsan_rt_replay_write_artifact(
          &options, &report, "payload", 7U, REFLECTSAN_RT_NO_VALUE, &artifact,
          &error);
    } catch (...) {
      threw = true;
    }
  }
  if (require(!threw, "exception escaped replay writer") != 0 ||
      require(triggered_allocations == 1,
              "allocation failure was not triggered") != 0 ||
      require(status == 0, "replay writer did not fail") != 0 ||
      require(error.code == REFLECTSAN_RT_REPLAY_ALLOCATION_FAILURE,
              "replay writer error code differs") != 0 ||
      require(std::strcmp(error.detail,
                          "failed to allocate replay artifact memory") == 0,
              "replay writer error detail differs") != 0) {
    return 1;
  }
  for (std::size_t index = 0; index < sizeof(artifact); ++index) {
    if (reinterpret_cast<const unsigned char*>(&artifact)[index] != 0U) {
      std::fputs("artifact output was not cleared\n", stderr);
      return 1;
    }
  }

  status = reflectsan_rt_replay_write_artifact(
      &options, &report, "payload", 7U, REFLECTSAN_RT_NO_VALUE, &artifact,
      &error);
  if (require(status == 1, "replay writer success failed") != 0 ||
      require(error.code == REFLECTSAN_RT_REPLAY_OK,
              "replay writer success error code") != 0 ||
      require(artifact.sha256[0] != '\0',
              "replay writer success hash is empty") != 0) {
    return 1;
  }
  std::filesystem::remove_all(root, cleanup_error);
  return 0;
}
