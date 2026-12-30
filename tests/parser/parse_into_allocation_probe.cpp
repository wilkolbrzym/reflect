#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <limits>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import reflect;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

thread_local bool fail_next_malloc = false;
std::size_t wrapped_malloc_calls = 0;

void arm_next_malloc_failure() noexcept { fail_next_malloc = true; }

template <class Function>
void expect_bad_alloc(Function&& function, const char* what) {
  bool threw_bad_alloc = false;
  bool threw_other = false;
  try {
    std::forward<Function>(function)();
  } catch (const std::bad_alloc&) {
    threw_bad_alloc = true;
  } catch (...) {
    threw_other = true;
  }
  if (threw_other) {
    check(false, "unexpected non-bad_alloc exception");
  }
  check(threw_bad_alloc, what);
}

// Holds documents that each own one class-zero node block until a wrapped
// malloc call is observed. That proves the engine's per-size free list is
// empty, so the next one-node adoption must allocate through malloc.
std::vector<reflect::engine::document> pin_cached_node_blocks() {
  std::vector<reflect::engine::document> pinned;
  pinned.reserve(8);
  for (;;) {
    const std::size_t before = wrapped_malloc_calls;
    reflect::engine::builder holder;
    holder.adopt(reflect::engine::document{});
    pinned.push_back(holder.release_document());
    if (wrapped_malloc_calls != before) {
      return pinned;
    }
  }
}

void check_expected_owned_document(const reflect::engine::document& slot) {
  check(slot.root()["name"].as_string() == "Alice",
        "owned parse_into document value");
}

void check_expected_reset(const reflect::engine::document& slot,
                          const char* what) {
  check(slot.node_count() == std::size_t{0}, what);
  check(slot.empty(), what);
}

}  // namespace

extern "C" {

void* __real_malloc(std::size_t size);

void* __wrap_malloc(std::size_t size) {
  ++wrapped_malloc_calls;
  if (fail_next_malloc) {
    fail_next_malloc = false;
    return nullptr;
  }
  return __real_malloc(size);
}

}  // extern "C"

int main() {
  using reflect::engine::document;
  using reflect::json::dom::padded_string;
  using reflect::json::dom::padded_string_view;
  using reflect::json::dom::parser;

  const std::string_view owned_input{"{\"name\":\"Alice\"}"};

  {
    parser facade;
    document slot;
    check_expected_reset(slot, "fresh owned slot starts empty");
    arm_next_malloc_failure();
    expect_bad_alloc(
        [&] {
          auto result = facade.parse_into(slot, owned_input);
          static_cast<void>(result);
        },
        "fresh parse_into propagates bad_alloc");
    check_expected_reset(slot, "fresh parse_into failure resets slot");
  }

  {
    parser facade;
    padded_string borrowed_input{"{\"name\":\"Alice\"}"};
    document slot;
    check_expected_reset(slot, "fresh borrowed slot starts empty");
    arm_next_malloc_failure();
    expect_bad_alloc(
        [&] {
          auto result = facade.parse_into_borrowed(
              slot, padded_string_view{borrowed_input});
          static_cast<void>(result);
        },
        "fresh parse_into_borrowed propagates bad_alloc");
    check_expected_reset(slot,
                         "fresh parse_into_borrowed failure resets slot");
  }

  {
    parser facade;
    document slot;
    auto filled = facade.parse_into(slot, owned_input);
    check(filled.has_value(), "owned setup parse succeeds");
    if (filled) {
      check_expected_owned_document(slot);
    }
    auto failed = facade.parse_into(slot, std::string_view{"{\"broken\":"});
    check(!failed.has_value(), "malformed parse resets owned slot");
    check_expected_reset(slot, "failed parse_into leaves empty slot");
    auto pinned = pin_cached_node_blocks();
    check(!pinned.empty(), "node block cache drained");
    arm_next_malloc_failure();
    expect_bad_alloc(
        [&] {
          auto result = facade.parse_into(slot, owned_input);
          static_cast<void>(result);
        },
        "reset parse_into propagates bad_alloc");
    check_expected_reset(slot, "reset parse_into failure resets slot");
  }

  {
    parser facade;
    padded_string valid_input{"{\"ok\":true}"};
    padded_string broken_input{"{\"broken\":"};
    padded_string borrowed_input{"{\"name\":\"Alice\"}"};
    document slot;
    auto filled =
        facade.parse_into(slot, padded_string_view{valid_input});
    check(filled.has_value(), "borrowed setup parse succeeds");
    auto failed = facade.parse_into(
        slot, padded_string_view{broken_input});
    check(!failed.has_value(), "malformed borrowed parse resets slot");
    check_expected_reset(slot, "failed borrowed parse leaves empty slot");
    auto pinned = pin_cached_node_blocks();
    check(!pinned.empty(), "borrowed node block cache drained");
    arm_next_malloc_failure();
    expect_bad_alloc(
        [&] {
          auto result = facade.parse_into_borrowed(
              slot, padded_string_view{borrowed_input});
          static_cast<void>(result);
        },
        "reset parse_into_borrowed propagates bad_alloc");
    check_expected_reset(slot,
                         "reset parse_into_borrowed failure resets slot");
  }

  {
    parser facade;
    document slot;
    auto owned = facade.parse_into(slot, owned_input);
    check(owned.has_value(), "normal parse_into succeeds");
    if (owned) {
      check_expected_owned_document(slot);
    }
    const std::size_t capacity = slot.capacity();
    auto repeated = facade.parse_into(
        slot, std::string_view{"{\"values\":[1,2,3]}"});
    check(repeated.has_value(), "repeated parse_into succeeds");
    if (repeated) {
      check(slot.capacity() >= capacity,
            "parse_into reuses document capacity");
      check(slot.root()["values"].size() == std::size_t{3},
            "parse_into array size");
      check(slot.root()["values"][2].as_int64() == std::int64_t{3},
            "parse_into array value");
    }
    auto broken = facade.parse_into(
        slot, std::string_view{"{\"broken\":"});
    check(!broken.has_value(), "malformed parse_into returns error");
    check_expected_reset(slot, "malformed parse_into resets slot");

    padded_string borrowed_input{"{\"borrowed\":\"text\"}"};
    auto borrowed = facade.parse_into_borrowed(
        slot, padded_string_view{borrowed_input});
    check(borrowed.has_value(), "normal parse_into_borrowed succeeds");
    if (borrowed) {
      const std::string_view text = slot.root()["borrowed"].as_string();
      check(text == "text", "borrowed parse_into value");
      const char* const base = borrowed_input.data();
      check(text.data() >= base &&
                text.data() < base + borrowed_input.size(),
            "borrowed parse_into view aliases input");
    }
  }

  {
    reflect::json::parser::workspace workspace;
    document target;
    constexpr std::string_view input{R"({"name":"Alice"})"};
    for (int warmup = 0; warmup < 4; ++warmup) {
      auto parsed = reflect::json::parser::parse(input, {}, workspace);
      check(parsed.has_value(), "move-assignment warmup parse succeeds");
      if (parsed) {
        target = std::move(*parsed);
      }
    }
    const std::size_t before = wrapped_malloc_calls;
    for (int iteration = 0; iteration < 128; ++iteration) {
      auto parsed = reflect::json::parser::parse(input, {}, workspace);
      check(parsed.has_value(), "repeated move-assignment parse succeeds");
      if (!parsed) {
        break;
      }
      target = std::move(*parsed);
      check(target.root()["name"].as_string() == "Alice",
            "repeated move-assignment content");
    }
    check(wrapped_malloc_calls == before,
          "repeated move assignment reuses document and control storage");
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d parse_into allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("parse_into allocation checks passed\n");
  return 0;
}
