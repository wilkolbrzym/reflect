#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <span>
#include <string>
#include <string_view>
#include <vector>

import reflect.engine;
import reflect.sanitize;
import reflect.sanitize.core;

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

std::vector<reflect::sanitize::core::tape_token> nested_tokens(
    std::size_t depth) {
  std::vector<reflect::sanitize::core::tape_token> tokens;
  tokens.reserve(depth);
  for (std::size_t index = 0; index < depth; ++index) {
    tokens.push_back(reflect::sanitize::core::tape_token{
        static_cast<std::uint32_t>(index),
        static_cast<std::uint32_t>(depth * 2U - index),
        static_cast<std::uint32_t>(depth),
        index + 1U == depth ? 0U : 1U,
        reflect::sanitize::core::tape_kind::array});
  }
  return tokens;
}

std::string nested_input(std::size_t depth) {
  std::string input;
  input.reserve(depth * 2U);
  input.append(depth, '[');
  input.append(depth, ']');
  return input;
}

}  // namespace

int main() {
  const reflect::sanitize::core::tape_token simple_tokens[] = {
      reflect::sanitize::core::tape_token{
          0, 2, 1, 0, reflect::sanitize::core::tape_kind::array}};
  triggered_allocations = 0;
  {
    fail_allocation_guard guard;
    const auto result = reflect::sanitize::core::check_tape(
        std::span<const reflect::sanitize::core::tape_token>{simple_tokens,
                                                             1U},
        std::string_view{"[]"});
    if (!result || triggered_allocations != 0) {
      std::fputs("tape validation allocated on the inline path\n", stderr);
      return 1;
    }
  }

  static constexpr reflect::sanitize::node_witness nodes[] = {
      reflect::sanitize::node_witness{
          reflect::engine::kind::null_value, false, 0, 0},
      reflect::sanitize::node_witness{
          reflect::engine::kind::string, false, 0, 3},
      reflect::sanitize::node_witness{
          reflect::engine::kind::array, false, 0, 2},
      reflect::sanitize::node_witness{
          reflect::engine::kind::integer, false, 0, 0},
      reflect::sanitize::node_witness{
          reflect::engine::kind::boolean, true, 0, 0},
      reflect::sanitize::node_witness{
          reflect::engine::kind::object, false, 0, 1},
  };
  static constexpr std::uint32_t elements[] = {3U, 4U};
  static constexpr reflect::sanitize::member_witness members[] = {
      reflect::sanitize::member_witness{0, 1, 4}};
  const reflect::sanitize::dom_witness witness{
      nodes, elements, members, 3U, 5U};
  triggered_allocations = 0;
  {
    fail_allocation_guard guard;
    const auto result = reflect::sanitize::check_dom(witness);
    if (!result || triggered_allocations != 0) {
      std::fputs("dom validation allocated on the direct path\n", stderr);
      return 1;
    }
  }

  constexpr std::size_t inline_depth = 512U;
  const auto inline_tokens = nested_tokens(inline_depth);
  const std::string inline_input = nested_input(inline_depth);
  triggered_allocations = 0;
  {
    fail_allocation_guard guard;
    const auto result = reflect::sanitize::core::check_tape(
        std::span<const reflect::sanitize::core::tape_token>{inline_tokens},
        inline_input);
    if (!result || triggered_allocations != 0) {
      std::fputs("tape validation allocated at the default depth\n", stderr);
      return 1;
    }
  }

  constexpr std::size_t deep_depth = 513U;
  const auto deep_tokens = nested_tokens(deep_depth);
  const std::string deep_input = nested_input(deep_depth);
  triggered_allocations = 0;
  {
    fail_allocation_guard guard;
    const auto result = reflect::sanitize::core::check_tape(
        std::span<const reflect::sanitize::core::tape_token>{deep_tokens},
        deep_input, deep_depth);
    if (result || triggered_allocations != 1 ||
        result.error().code_id !=
            reflect::sanitize::core::code::runtime_internal_failure) {
      std::fputs("tape fallback allocation failure was not reported\n", stderr);
      return 1;
    }
  }
  const auto deep_result = reflect::sanitize::core::check_tape(
      std::span<const reflect::sanitize::core::tape_token>{deep_tokens},
      deep_input, deep_depth);
  if (!deep_result) {
    std::fputs("tape fallback validation failed without fault injection\n",
               stderr);
    return 1;
  }
  return 0;
}
