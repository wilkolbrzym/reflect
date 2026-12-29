#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <string>
#include <tuple>
#include <vector>

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#else
#define REFLECT_NOINLINE
#endif

import reflect;

namespace {

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_count = 0;
std::size_t fail_index = fail_none;
bool armed = false;
bool count_only = false;
bool fail_from_index = false;
bool exception_escaped = false;

void reset_window() {
  allocation_count = 0;
  fail_index = fail_none;
  armed = false;
  count_only = false;
  fail_from_index = false;
}

}  // namespace

void* operator new(std::size_t size) {
  if (armed) {
    const std::size_t index = allocation_count++;
    if (!count_only &&
        (fail_from_index ? index >= fail_index : index == fail_index)) {
      throw std::bad_alloc{};
    }
  }
  if (void* pointer = std::malloc(size == 0 ? 1 : size)) {
    return pointer;
  }
  throw std::bad_alloc{};
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return ::operator new(size);
  } catch (...) {
    return nullptr;
  }
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](size);
  } catch (...) {
    return nullptr;
  }
}

REFLECT_NOINLINE void operator delete(void* pointer) noexcept {
  std::free(pointer);
}
REFLECT_NOINLINE void operator delete[](void* pointer) noexcept {
  std::free(pointer);
}
REFLECT_NOINLINE void operator delete(void* pointer,
                                        std::size_t) noexcept {
  std::free(pointer);
}
REFLECT_NOINLINE void operator delete[](void* pointer,
                                          std::size_t) noexcept {
  std::free(pointer);
}

namespace {

using reflect::engine::error_code;
using reflect::json::builder;

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

struct invalid_argument_error : std::invalid_argument {
  invalid_argument_error() : std::invalid_argument("") {}
  const char* what() const noexcept override {
    return "invalid argument hook";
  }
};

struct throwing_invalid_argument {
  int value = 0;
};

auto reflect_fields(const throwing_invalid_argument& input) {
  if (input.value < 0) {
    throw invalid_argument_error{};
  }
  return std::tuple{
      reflect::engine::field{"value",
                             &throwing_invalid_argument::value},
  };
}

struct throwing_unknown {
  int value = 0;
};

auto reflect_fields(const throwing_unknown& input) {
  if (input.value < 0) {
    throw 7;
  }
  return std::tuple{
      reflect::engine::field{"value", &throwing_unknown::value},
  };
}

std::size_t count_value_allocations(const std::vector<std::string>& values) {
  builder b;
  reset_window();
  armed = true;
  count_only = true;
  exception_escaped = false;
  try {
    b.value(values);
  } catch (...) {
    exception_escaped = true;
  }
  armed = false;
  count_only = false;
  check(!exception_escaped, "baseline value conversion did not throw");
  check(b.complete(), "baseline value conversion completed");
  return allocation_count;
}

void check_persistent_failures(const std::vector<std::string>& values,
                               std::size_t count) {
  for (std::size_t index = 0; index < count; ++index) {
    builder b;
    exception_escaped = false;
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_index = index;
    try {
      b.value(values);
    } catch (...) {
      exception_escaped = true;
    }
    armed = false;
    check(!exception_escaped, "persistent failpoint does not escape value");
    check(b.failed(), "persistent failpoint latches failed()");
    check(b.error().code == error_code::custom,
          "persistent failpoint maps std::exception to custom");
    check(b.error().message == std::string{"out of memory"},
          "persistent failpoint uses stable fallback message");
    check(!b.complete(), "failed builder is not complete");
    check(b.empty(), "failed builder has no root value");
    check(b.depth() == std::size_t{0}, "failed builder depth is zero");
    auto built = b.build();
    check(!built.has_value(), "failed builder build reports error");
    if (!built) {
      check(built.error().code == error_code::custom,
            "failed builder build keeps error code");
      check(built.error().message == std::string{"out of memory"},
            "failed builder build keeps fallback message");
    }
    b.clear();
    check(b.ok(), "clear recovers failed builder");
    check(b.empty(), "clear empties failed builder");
    check(b.depth() == std::size_t{0}, "clear resets depth");
    check(b.error().message.empty(), "clear resets error message");
    b.value(values);
    check(b.complete(), "cleared builder accepts value again");
  }
}

void check_one_shot_failures(const std::vector<std::string>& values,
                             std::size_t count) {
  for (std::size_t index = 0; index < count; ++index) {
    builder b;
    exception_escaped = false;
    reset_window();
    armed = true;
    fail_index = index;
    try {
      b.value(values);
    } catch (...) {
      exception_escaped = true;
    }
    armed = false;
    check(!exception_escaped, "one-shot failpoint does not escape value");
    check(b.failed(), "one-shot failpoint latches failed()");
    check(b.error().code == error_code::custom,
          "one-shot failpoint maps std::exception to custom");
    check(b.error().message ==
              std::string{"value conversion failed: std::bad_alloc"},
          "one-shot failpoint preserves formatted message");
    check(b.empty(), "one-shot failure stages no root value");
    b.clear();
    check(b.ok(), "one-shot clear recovers builder");
  }
}

void check_hook_fallback() {
  {
    builder b;
    exception_escaped = false;
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_index = 0;
    try {
      b.value(throwing_invalid_argument{-1});
    } catch (...) {
      exception_escaped = true;
    }
    armed = false;
    check(!exception_escaped,
          "persistent failpoint does not escape invalid_argument mapping");
    check(b.failed(), "invalid_argument mapping latches failed()");
    check(b.error().code == error_code::type_mismatch,
          "invalid_argument mapping keeps type_mismatch");
    check(b.error().message == std::string{"out of memory"},
          "invalid_argument mapping uses stable fallback message");
    b.clear();
    check(b.ok(), "invalid_argument fallback clears");
  }
  {
    builder b;
    exception_escaped = false;
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_index = 0;
    try {
      b.value(throwing_unknown{-1});
    } catch (...) {
      exception_escaped = true;
    }
    armed = false;
    check(!exception_escaped,
          "persistent failpoint does not escape unknown exception mapping");
    check(b.failed(), "unknown exception mapping latches failed()");
    check(b.error().code == error_code::custom,
          "unknown exception mapping keeps custom");
    check(b.error().message == std::string{"out of memory"},
          "unknown exception mapping uses stable fallback message");
    b.clear();
    check(b.ok(), "unknown exception fallback clears");
  }
}

}  // namespace

int main() {
  const std::vector<std::string> values{
      "aaaaaaaaaaaaaaaaaaaa",
      "bbbbbbbbbbbbbbbbbbbb",
      "cccccccccccccccccccc",
  };
  {
    builder warmup;
    reset_window();
    warmup.value(values);
    if (!warmup.complete()) {
      std::fprintf(stderr, "FAIL: warmup value conversion failed\n");
      return 1;
    }
  }
  const std::size_t count = count_value_allocations(values);
  if (count == 0) {
    std::fprintf(stderr, "FAIL: baseline conversion allocated nothing\n");
    return 1;
  }
  check_persistent_failures(values, count);
  check_one_shot_failures(values, count);
  check_hook_fallback();

  if (failures != 0) {
    std::fprintf(stderr, "%d conversion allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("conversion allocation checks passed\n");
  return 0;
}
