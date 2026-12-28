#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

import reflect;

namespace {

enum class hook_kind { none, bad_alloc, invalid_argument, unknown };

int fail_remaining_allocations = 0;
hook_kind hook_exception = hook_kind::none;
int triggered_allocations = 0;

class fail_allocation_guard {
 public:
  explicit fail_allocation_guard(
      int count = 1, hook_kind kind = hook_kind::bad_alloc) noexcept
      : previous_count_(fail_remaining_allocations),
        previous_kind_(hook_exception) {
    fail_remaining_allocations = count;
    hook_exception = kind;
  }
  ~fail_allocation_guard() {
    fail_remaining_allocations = previous_count_;
    hook_exception = previous_kind_;
  }
  fail_allocation_guard(const fail_allocation_guard&) = delete;
  fail_allocation_guard& operator=(const fail_allocation_guard&) = delete;

 private:
  int previous_count_;
  hook_kind previous_kind_;
};

struct invalid_argument_error : std::invalid_argument {
  invalid_argument_error() : std::invalid_argument("") {}
  const char* what() const noexcept override {
    return "invalid argument hook";
  }
};

struct unknown_hook_error {
  int code = 7;
};

int failures = 0;

void check(bool condition, const char* label, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s: %s\n", label, what);
    ++failures;
  }
}

const char* mode_name(int mode) {
  switch (mode) {
    case 0:
      return "root";
    case 1:
      return "document";
    default:
      return "nested";
  }
}

void check_embedding_failure(const reflect::engine::document& doc, int mode,
                             hook_kind kind,
                             reflect::engine::error_code expected_code,
                             std::string_view expected_message,
                             int failure_count, const char* label) {
  reflect::json::builder b;
  if (mode == 2) {
    b.begin_array();
  }
  triggered_allocations = 0;
  bool threw = false;
  {
    fail_allocation_guard guard{failure_count, kind};
    try {
      if (mode == 0) {
        b.value(doc.root());
      } else if (mode == 1) {
        b.value(doc);
      } else {
        b.value(doc.root());
      }
    } catch (const std::exception&) {
      threw = true;
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "conversion failure escaped builder");
  check(triggered_allocations == failure_count, label,
        "expected allocation failure count");
  check(b.failed() && !b.ok(), label, "builder did not latch failure");
  check(!b.complete(), label, "failed builder reports complete");
  check(b.error().code == expected_code, label, "wrong error code");
  check(std::string_view{b.error().message} == expected_message, label,
        "wrong error message");
  check(b.error().offset == std::size_t{0}, label, "nonzero error offset");

  auto built = b.build();
  check(!built.has_value(), label, "failed builder build succeeded");
  if (!built) {
    check(built.error().code == expected_code, label,
          "sticky build code mismatch");
    check(std::string_view{built.error().message} == expected_message, label,
          "sticky build message mismatch");
  }
  auto text = b.str();
  check(!text.has_value(), label, "failed builder str succeeded");
  if (!text) {
    check(text.error().code == expected_code, label,
          "sticky str code mismatch");
    check(std::string_view{text.error().message} == expected_message, label,
          "sticky str message mismatch");
  }

  b.clear();
  check(b.ok() && !b.failed(), label, "clear did not recover builder");
  check(b.empty(), label, "clear did not empty builder");
  check(b.depth() == std::size_t{0}, label, "clear did not reset depth");
  check(b.error().message.empty(), label,
        "clear did not reset error message");
  b.value(doc);
  auto recovered = b.build();
  check(recovered.has_value(), label, "recovered build failed");
  if (recovered) {
    check(reflect::json::stringify(*recovered) == "[1,2,3,4]", label,
          "recovered document differs");
  }
}

}  // namespace

[[gnu::noinline]] void* operator new(std::size_t size) {
  if (fail_remaining_allocations > 0) {
    --fail_remaining_allocations;
    ++triggered_allocations;
    switch (hook_exception) {
      case hook_kind::bad_alloc:
        throw std::bad_alloc{};
      case hook_kind::invalid_argument:
        throw invalid_argument_error{};
      case hook_kind::unknown:
        throw unknown_hook_error{};
      case hook_kind::none:
        break;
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
  auto parsed = reflect::json::parse(std::string_view{"[1,2,3,4]"});
  if (!parsed) {
    std::fputs("setup parse failed\n", stderr);
    return 1;
  }

  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " bad_alloc";
    check_embedding_failure(
        *parsed, mode, hook_kind::bad_alloc,
        reflect::engine::error_code::custom,
        std::string_view{"value conversion failed: std::bad_alloc"}, 1,
        label.c_str());
  }
  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " invalid_argument";
    check_embedding_failure(
        *parsed, mode, hook_kind::invalid_argument,
        reflect::engine::error_code::type_mismatch,
        std::string_view{"value conversion failed: invalid argument hook"},
        1, label.c_str());
  }
  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " unknown";
    check_embedding_failure(
        *parsed, mode, hook_kind::unknown,
        reflect::engine::error_code::custom,
        std::string_view{
            "value conversion failed with an unknown exception"},
        1, label.c_str());
  }

  check_embedding_failure(
      *parsed, 0, hook_kind::bad_alloc,
      reflect::engine::error_code::custom, std::string_view{"out of memory"},
      2, "root bad_alloc fallback");

  if (failures != 0) {
    std::fprintf(stderr, "%d builder allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("builder allocation checks passed\n");
  return 0;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
