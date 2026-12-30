#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string_view>

import reflect.engine;

namespace {

bool fail_next_allocation = false;
int failed_allocations = 0;
[[maybe_unused]] int operator_new_calls = 0;
int live_allocations = 0;

}  // namespace

void* operator new(std::size_t size) {
  ++operator_new_calls;
  if (fail_next_allocation) {
    fail_next_allocation = false;
    ++failed_allocations;
    throw std::bad_alloc{};
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  ++live_allocations;
  return pointer;
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  try {
    return ::operator new(size);
  } catch (const std::bad_alloc&) {
    return nullptr;
  }
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  return ::operator new(size, std::nothrow);
}

[[gnu::noinline]] void operator delete(void* pointer) noexcept {
  if (pointer != nullptr) {
    --live_allocations;
  }
  std::free(pointer);
}

[[gnu::noinline]] void operator delete(void* pointer,
                                        std::size_t) noexcept {
  if (pointer != nullptr) {
    --live_allocations;
  }
  std::free(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer) noexcept {
  ::operator delete(pointer);
}

[[gnu::noinline]] void operator delete[](void* pointer,
                                          std::size_t) noexcept {
  ::operator delete(pointer);
}

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

}  // namespace

int main() {
  using reflect::engine::builder;
  using reflect::engine::document;

  {
    document released;
    {
      builder first;
      const auto text = first.make_string("released");
      fail_next_allocation = true;
      bool threw = false;
      try {
        document failed = first.release_document();
        static_cast<void>(failed);
      } catch (const std::bad_alloc&) {
        threw = true;
      }
      check(threw,
            "first release_document publication allocation failure throws");
      check(failed_allocations == 1,
            "release_document failure consumed one allocation");
      released = first.release_document();
      check(released.root().valid(),
            "release_document retry publishes a valid root");
      check(released.node_count() == std::size_t{2},
            "release_document retry keeps in-progress nodes");
      (void)text;
    }
    check(released.root().valid(), "released document stays valid");

    document finished;
    {
      builder second;
      const auto text = second.make_string("finished");
      fail_next_allocation = true;
      bool threw = false;
      try {
        document failed = second.finish(text);
        static_cast<void>(failed);
      } catch (const std::bad_alloc&) {
        threw = true;
      }
      check(threw, "first finish publication allocation failure throws");
      check(failed_allocations == 2,
            "finish failure consumed one allocation");
      finished = second.finish(text);
      check(finished.root().valid(), "finish retry publishes a valid root");
      check(finished.root().is_string(), "finish retry keeps string root");
      check(finished.root().as_string() == std::string_view{"finished"},
            "finish retry keeps string value");
    }

#if !defined(REFLECTSAN_WITNESS) || !REFLECTSAN_WITNESS
    [[maybe_unused]] const int allocations_before_reuse = operator_new_calls;
#endif
    [[maybe_unused]] const int live_before_reuse = live_allocations;
    released = document{};
    finished = document{};
    builder third;
    const auto text = third.make_string("pooled");
    document pooled = third.finish(text);
    check(pooled.root().as_string() == std::string_view{"pooled"},
          "pooled document contains constructed value");
#if defined(REFLECTSAN_WITNESS) && REFLECTSAN_WITNESS
    check(live_allocations == live_before_reuse,
          "released controls are reused without new live allocation");
#else
    check(operator_new_calls == allocations_before_reuse,
          "released controls are reused without operator new");
#endif
  }

  {
    const int live_before = live_allocations;
    for (int iteration = 0; iteration < 512; ++iteration) {
      builder b;
      const auto node = b.make_int64(iteration);
      document doc = b.finish(node);
      check(doc.root().as_int64() == iteration,
            "sequential document build value");
    }
    check(live_allocations - live_before <= 128,
          "metadata pool retention is bounded across document churn");
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d engine allocation failure check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("engine allocation failure checks passed\n");
  return 0;
}
