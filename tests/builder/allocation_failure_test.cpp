#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

import reflect;

namespace {

int fail_remaining_allocations = 0;
int triggered_allocations = 0;

class fail_allocation_guard {
 public:
  explicit fail_allocation_guard(int count = 1) noexcept
      : previous_(fail_remaining_allocations) {
    fail_remaining_allocations = count;
  }
  ~fail_allocation_guard() {
    fail_remaining_allocations = previous_;
  }
  fail_allocation_guard(const fail_allocation_guard&) = delete;
  fail_allocation_guard& operator=(const fail_allocation_guard&) = delete;

 private:
  int previous_;
};

}  // namespace

[[gnu::noinline]] void* operator new(std::size_t size) {
  if (fail_remaining_allocations > 0) {
    --fail_remaining_allocations;
    ++triggered_allocations;
    throw std::bad_alloc{};
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  return pointer;
}

[[gnu::noinline]] void* operator new[](std::size_t size) { return ::operator new(size); }

[[gnu::noinline]] void* operator new(
    std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return ::operator new(size);
  } catch (...) {
    return nullptr;
  }
}

[[gnu::noinline]] void* operator new[](
    std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return ::operator new[](size);
  } catch (...) {
    return nullptr;
  }
}

[[gnu::noinline]] void operator delete(void* pointer) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete(void* pointer,
                                        std::size_t) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer) noexcept {
  std::free(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer,
                                          std::size_t) noexcept {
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
  auto parsed = reflect::json::parse(std::string_view{"[1,2,3,4]"});
  if (!parsed) {
    std::fputs("parse failed\n", stderr);
    return 1;
  }

  reflect::json::builder rejected;
  triggered_allocations = 0;
  bool threw = false;
  {
    fail_allocation_guard guard;
    try {
      rejected.value(parsed->root());
    } catch (...) {
      threw = true;
    }
  }
  if (require(!threw, "builder value threw on allocation failure") != 0 ||
      require(triggered_allocations == 1,
              "allocation failure was not triggered") != 0 ||
      require(rejected.failed() && !rejected.ok(),
              "builder did not latch failed state") != 0 ||
      require(rejected.error().code ==
                  reflect::engine::error_code::custom,
              "builder did not latch custom error") != 0 ||
      require(rejected.error().message.rfind("value conversion failed: ",
                                             0) == 0,
              "builder error message does not describe conversion") != 0 ||
      require(rejected.error().offset == 0U,
              "builder error offset is not zero") != 0) {
    return 1;
  }
  const auto failed_build = rejected.build();
  if (require(!failed_build, "failed builder build succeeded") != 0 ||
      require(failed_build.error().code ==
                  reflect::engine::error_code::custom,
              "failed builder build did not return sticky error") != 0) {
    return 1;
  }

  reflect::json::builder document_rejected;
  triggered_allocations = 0;
  threw = false;
  {
    fail_allocation_guard guard;
    try {
      document_rejected.value(*parsed);
    } catch (...) {
      threw = true;
    }
  }
  if (require(!threw, "document embedding threw on allocation failure") != 0 ||
      require(triggered_allocations == 1,
              "document allocation failure was not triggered") != 0 ||
      require(document_rejected.failed() && !document_rejected.ok(),
              "document embedding did not latch failed state") != 0) {
    return 1;
  }

  reflect::json::builder memory_rejected;
  triggered_allocations = 0;
  threw = false;
  {
    fail_allocation_guard guard(2);
    try {
      memory_rejected.value(parsed->root());
    } catch (...) {
      threw = true;
    }
  }
  if (require(!threw,
              "builder value threw while formatting conversion failure") != 0 ||
      require(triggered_allocations == 2,
              "conversion failure formatting allocation was not triggered") !=
          0 ||
      require(memory_rejected.failed() && !memory_rejected.ok(),
              "memory conversion failure did not latch failed state") != 0 ||
      require(memory_rejected.error().code ==
                  reflect::engine::error_code::custom,
              "memory conversion failure did not latch custom error") != 0 ||
      require(memory_rejected.error().message ==
                  std::string{"out of memory"},
              "memory conversion failure did not latch fallback") != 0) {
    return 1;
  }

  reflect::json::builder nested;
  nested.begin_array();
  triggered_allocations = 0;
  threw = false;
  {
    fail_allocation_guard guard;
    try {
      nested.value(parsed->root());
    } catch (...) {
      threw = true;
    }
  }
  if (require(!threw, "nested value threw on allocation failure") != 0 ||
      require(triggered_allocations == 1,
              "nested allocation failure was not triggered") != 0 ||
      require(nested.failed() && !nested.ok(),
              "nested value did not latch failed state") != 0) {
    return 1;
  }

  rejected.clear();
  if (require(rejected.ok() && !rejected.failed(),
              "clear did not reset builder") != 0) {
    return 1;
  }
  rejected.value(parsed->root());
  const auto recovered = rejected.build();
  if (require(recovered.has_value(), "recovered build failed") != 0 ||
      require(reflect::json::stringify(*recovered) == "[1,2,3,4]",
              "recovered document differs") != 0) {
    return 1;
  }

  reflect::json::builder document_ok;
  document_ok.value(*parsed);
  const auto embedded = document_ok.build();
  if (require(embedded.has_value(), "document embedding build failed") != 0 ||
      require(reflect::json::stringify(*embedded) == "[1,2,3,4]",
              "embedded document differs") != 0) {
    return 1;
  }
  return 0;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
