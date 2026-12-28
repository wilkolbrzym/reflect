#include <cstddef>
#include <cstdlib>
#include <new>

namespace {
thread_local bool fail_pool_state_allocation = false;
}  // namespace

void reflect_pooled_probe_arm_failure() noexcept {
  fail_pool_state_allocation = true;
}

bool reflect_pooled_probe_failpoint_consumed() noexcept {
  return !fail_pool_state_allocation;
}

void* operator new(std::size_t size) {
  if (void* pointer = std::malloc(size == 0U ? 1U : size)) {
    return pointer;
  }
  throw std::bad_alloc{};
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void* operator new(std::size_t size, const std::nothrow_t&) noexcept {
  if (fail_pool_state_allocation) {
    fail_pool_state_allocation = false;
    return nullptr;
  }
  try {
    return ::operator new(size);
  } catch (...) {
    return nullptr;
  }
}

void* operator new[](std::size_t size, const std::nothrow_t&) noexcept {
  if (fail_pool_state_allocation) {
    fail_pool_state_allocation = false;
    return nullptr;
  }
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
