#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>

#if defined(__GNUC__) || defined(__clang__)
#define REFLECT_NOINLINE [[gnu::noinline]]
#elif defined(_MSC_VER)
#define REFLECT_NOINLINE __declspec(noinline)
#else
#define REFLECT_NOINLINE
#endif

import reflect.sanitize.runtime;

namespace {

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_count = 0;
std::size_t fail_index = fail_none;
bool armed = false;
bool count_only = false;

void reset_window() {
  allocation_count = 0;
  fail_index = fail_none;
  armed = false;
  count_only = false;
}

}  // namespace

void* operator new(std::size_t size) {
  if (armed) {
    const std::size_t index = allocation_count++;
    if (!count_only && index == fail_index) {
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

using reflect::sanitize::runtime::option_layer;
using reflect::sanitize::runtime::parse_option_layer;
using reflect::sanitize::runtime::parse_runtime_options;
using reflect::sanitize::runtime::resolve_from_environment;
using reflect::sanitize::runtime::resolve_option_layers;

int failures = 0;

void fail(const char* what) {
  std::fprintf(stderr, "FAIL: %s\n", what);
  ++failures;
}

template <class Operation>
void check_allocation_failures(const char* name, Operation&& operation) {
  reset_window();
  armed = true;
  count_only = true;
  bool baseline_ok = false;
  try {
    baseline_ok = operation();
  } catch (...) {
    baseline_ok = false;
  }
  armed = false;
  count_only = false;
  const std::size_t count = allocation_count;
  if (!baseline_ok) {
    std::fprintf(stderr, "FAIL: %s baseline failed count=%zu\n", name, count);
    ++failures;
    return;
  }
  // Values within the string small-buffer capacity do not allocate and have
  // no failure indices to sweep.
  for (std::size_t index = 0; index < count; ++index) {
    reset_window();
    armed = true;
    fail_index = index;
    bool threw_bad_alloc = false;
    bool threw_other = false;
    bool succeeded = false;
    try {
      succeeded = operation();
    } catch (const std::bad_alloc&) {
      threw_bad_alloc = true;
    } catch (...) {
      threw_other = true;
    }
    armed = false;
    if (!threw_bad_alloc || threw_other || succeeded) {
      std::fprintf(stderr,
                   "FAIL: %s allocation index %zu bad_alloc=%d other=%d "
                   "succeeded=%d\n",
                   name, index, threw_bad_alloc ? 1 : 0,
                   threw_other ? 1 : 0, succeeded ? 1 : 0);
      ++failures;
    }
  }
}

}  // namespace

int main() {
  const std::string dir15 = "/tmp/1234567890";
  const std::string dir16 = "/tmp/12345678901";
  const std::string long_dir =
      "/tmp/reflectsan-artifacts-long-directory-name";

  const std::string text15 = "mode=full artifact_dir=" + dir15;
  const std::string text16 = "mode=full artifact_dir=" + dir16;
  const std::string text_long = "mode=full artifact_dir=" + long_dir;
  check_allocation_failures("parse_runtime_options dir15", [&] {
    const auto result = parse_runtime_options(text15);
    return result.has_value() && result->artifact_dir == dir15;
  });
  check_allocation_failures("parse_runtime_options dir16", [&] {
    const auto result = parse_runtime_options(text16);
    return result.has_value() && result->artifact_dir == dir16;
  });
  check_allocation_failures("parse_runtime_options long_dir", [&] {
    const auto result = parse_runtime_options(text_long);
    return result.has_value() && result->artifact_dir == long_dir;
  });

  const auto cli_layer = parse_option_layer("artifact_dir=" + long_dir);
  const auto env_layer = parse_option_layer("artifact_dir=" + dir16);
  const auto config_layer = parse_option_layer("artifact_dir=" + dir15);
  if (!cli_layer || !env_layer || !config_layer) {
    fail("layer setup");
    return 1;
  }

  check_allocation_failures("resolve_option_layers cli", [&] {
    const auto result = resolve_option_layers(
        *cli_layer, option_layer{}, option_layer{});
    return result.has_value() && result->artifact_dir == long_dir;
  });
  check_allocation_failures("resolve_option_layers env", [&] {
    const auto result = resolve_option_layers(
        option_layer{}, *env_layer, option_layer{});
    return result.has_value() && result->artifact_dir == dir16;
  });
  check_allocation_failures("resolve_option_layers config", [&] {
    const auto result = resolve_option_layers(
        option_layer{}, option_layer{}, *config_layer);
    return result.has_value() && result->artifact_dir == dir15;
  });
  check_allocation_failures("resolve_option_layers precedence", [&] {
    const auto result = resolve_option_layers(
        *cli_layer, *env_layer, *config_layer);
    return result.has_value() && result->artifact_dir == long_dir;
  });

  for (const std::string& dir : {dir15, dir16, long_dir}) {
    const std::string env_text = "mode=full artifact_dir=" + dir;
    static_cast<void>(
        ::setenv("REFLECTSAN_TEST_ALLOCATION_OPTIONS", env_text.c_str(), 1));
    check_allocation_failures("resolve_from_environment", [&] {
      const auto result = resolve_from_environment(
          "", option_layer{}, "REFLECTSAN_TEST_ALLOCATION_OPTIONS");
      return result.has_value() && result->artifact_dir == dir;
    });
    static_cast<void>(
        ::unsetenv("REFLECTSAN_TEST_ALLOCATION_OPTIONS"));
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d runtime allocation check(s) failed\n", failures);
    return 1;
  }
  std::printf("runtime allocation checks passed\n");
  return 0;
}
