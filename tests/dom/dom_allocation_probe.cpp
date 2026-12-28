#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

import reflect;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

bool zero_padding_ok(
    const reflect::json::dom::padded_string& buffer) noexcept {
  const char* const padding = buffer.padding();
  for (std::size_t i = 0;
       i < reflect::json::dom::padded_string::padding_bytes; ++i) {
    if (padding[i] != '\0') {
      return false;
    }
  }
  return true;
}

bool state_matches(const reflect::json::dom::padded_string& buffer,
                   std::string_view expected) noexcept {
  if (buffer.size() != expected.size() || buffer.view() != expected ||
      buffer.empty() != expected.empty()) {
    return false;
  }
  if (buffer.data() == nullptr ||
      buffer.padding() != buffer.data() + buffer.size()) {
    return false;
  }
  return zero_padding_ok(buffer);
}

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_calls = 0;
std::size_t fail_at = fail_none;
bool armed = false;
bool count_only = false;
bool fail_from_index = false;

void reset_window() {
  allocation_calls = 0;
  fail_at = fail_none;
  armed = false;
  count_only = false;
  fail_from_index = false;
}

template <class Operation>
std::size_t baseline_allocations(Operation&& operation, const char* what) {
  reset_window();
  armed = true;
  count_only = true;
  bool threw = false;
  try {
    operation();
  } catch (...) {
    threw = true;
  }
  armed = false;
  count_only = false;
  check(!threw, what);
  return allocation_calls;
}

template <class Operation>
void expect_bad_alloc_unchanged(reflect::json::dom::padded_string& buffer,
                                std::string_view expected,
                                std::size_t fail_index, bool fail_from,
                                Operation&& operation, const char* what) {
  reset_window();
  armed = true;
  count_only = false;
  fail_at = fail_index;
  fail_from_index = fail_from;
  bool threw_bad_alloc = false;
  bool threw_other = false;
  bool succeeded = false;
  try {
    operation();
    succeeded = true;
  } catch (const std::bad_alloc&) {
    threw_bad_alloc = true;
  } catch (...) {
    threw_other = true;
  }
  armed = false;
  check(threw_bad_alloc && !threw_other && !succeeded, what);
  check(state_matches(buffer, expected), what);
}

}  // namespace

void* operator new(std::size_t size) {
  if (armed) {
    const std::size_t index = allocation_calls++;
    if (!count_only &&
        (fail_from_index ? index >= fail_at : index == fail_at)) {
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
  using reflect::json::dom::padded_string;
  using reflect::json::dom::padded_string_view;
  using reflect::json::dom::parser;

  const std::string payload1000(1000, 'z');
  const std::string payload200(200, 'q');
  const std::string old_value = "abc";
  const std::string long_value(64, 'm');

  {
    padded_string baseline{std::string_view{old_value}};
    const std::size_t count = baseline_allocations(
        [&] {
          baseline.assign(payload1000);
          check(state_matches(baseline, payload1000),
                "baseline longer assign");
        },
        "baseline longer assign threw");
    check(count > 0, "longer assign allocates");
    for (std::size_t index = 0; index < count; ++index) {
      padded_string buffer{std::string_view{old_value}};
      expect_bad_alloc_unchanged(
          buffer, old_value, index, false,
          [&] { buffer.assign(payload1000); },
          "longer assign allocation failure keeps previous value");
      buffer.assign(payload1000);
      check(state_matches(buffer, payload1000),
            "longer assign retry succeeds");
    }
  }

  {
    padded_string baseline;
    const std::size_t count = baseline_allocations(
        [&] {
          baseline.assign(payload1000);
          check(state_matches(baseline, payload1000),
                "baseline empty assign");
        },
        "baseline empty assign threw");
    check(count > 0, "empty longer assign allocates");
    for (std::size_t index = 0; index < count; ++index) {
      padded_string buffer;
      expect_bad_alloc_unchanged(
          buffer, std::string_view{}, index, false,
          [&] { buffer.assign(payload1000); },
          "empty longer assign allocation failure stays empty");
      buffer.assign(payload1000);
      check(state_matches(buffer, payload1000),
            "empty longer assign retry succeeds");
    }
  }

  {
    padded_string baseline{std::string_view{old_value}};
    const std::size_t count = baseline_allocations(
        [&] {
          baseline.assign(payload200);
          check(state_matches(baseline, payload200),
                "baseline 200-byte assign");
        },
        "baseline 200-byte assign threw");
    check(count > 0, "200-byte assign allocates");
    for (std::size_t index = 0; index < count; ++index) {
      padded_string buffer{std::string_view{old_value}};
      expect_bad_alloc_unchanged(
          buffer, old_value, index, true,
          [&] { buffer.assign(payload200); },
          "persistent 200-byte assign failure keeps previous value");
      buffer.assign(payload200);
      check(state_matches(buffer, payload200),
            "200-byte assign retry succeeds");
    }
  }

  {
    padded_string buffer;
    buffer.reserve(128);
    buffer.assign(std::string(120, 'a'));
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_at = 0;
    bool threw = false;
    try {
      buffer.assign("short");
    } catch (...) {
      threw = true;
    }
    armed = false;
    fail_from_index = false;
    check(!threw, "reused assign does not allocate");
    check(allocation_calls == 0, "reused assign allocation count is zero");
    check(state_matches(buffer, "short"), "reused assign content");
  }

  {
    const std::string_view aliased_expected =
        std::string_view{long_value}.substr(3, 40);
    padded_string baseline{std::string_view{long_value}};
    const std::size_t count = baseline_allocations(
        [&] {
          baseline.assign(baseline.view().substr(3, 40));
          check(state_matches(baseline, aliased_expected),
                "baseline aliased assign");
        },
        "baseline aliased assign threw");
    check(count > 0, "aliased assign stages a copy");
    for (std::size_t index = 0; index < count; ++index) {
      padded_string buffer{std::string_view{long_value}};
      expect_bad_alloc_unchanged(
          buffer, long_value, index, true,
          [&] { buffer.assign(buffer.view().substr(3, 40)); },
          "aliased assign failure keeps previous value");
      buffer.assign(buffer.view().substr(3, 40));
      check(state_matches(buffer, aliased_expected),
            "aliased assign retry succeeds");
    }
  }

  {
    padded_string buffer{std::string_view{long_value}};
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_at = 0;
    bool threw = false;
    try {
      buffer.assign(std::string_view{});
    } catch (...) {
      threw = true;
    }
    armed = false;
    fail_from_index = false;
    check(!threw, "empty assign does not allocate");
    check(allocation_calls == 0, "empty assign allocation count is zero");
    check(state_matches(buffer, std::string_view{}),
          "empty assign clears content and restores padding");
    check(buffer.capacity() >= long_value.size(),
          "empty assign keeps capacity");
  }

  {
    padded_string buffer{std::string_view{old_value}};
    bool threw_length = false;
    try {
      buffer.assign(std::string_view{"x", static_cast<std::size_t>(-1)});
    } catch (const std::length_error&) {
      threw_length = true;
    } catch (...) {
    }
    check(threw_length, "assign rejects overflowing size");
    check(state_matches(buffer, old_value),
          "overflowing assign keeps previous value");
  }

  {
    padded_string buffer{std::string_view{old_value}};
    const std::size_t count = baseline_allocations(
        [&] { buffer.reserve(1024); }, "baseline reserve threw");
    check(count > 0, "large reserve allocates");
    padded_string failed{std::string_view{old_value}};
    reset_window();
    armed = true;
    fail_at = 0;
    bool threw_bad_alloc = false;
    try {
      failed.reserve(1024);
    } catch (const std::bad_alloc&) {
      threw_bad_alloc = true;
    } catch (...) {
    }
    armed = false;
    check(threw_bad_alloc, "reserve propagates bad_alloc");
    check(state_matches(failed, old_value),
          "failed reserve keeps previous value");
    failed.reserve(1024);
    failed.assign(payload1000);
    check(state_matches(failed, payload1000),
          "reserve retry accepts long assign");
  }

  {
    parser facade;
    padded_string buffer{"{\"ok\":true}"};
    const std::string replacement(1000, 'x');
    padded_string sample{"{\"ok\":true}"};
    const std::size_t count = baseline_allocations(
        [&] { sample.assign(replacement); },
        "baseline parser buffer assign threw");
    check(count > 0, "parser buffer replacement allocates");
    for (std::size_t index = 0; index < count; ++index) {
      expect_bad_alloc_unchanged(
          buffer, "{\"ok\":true}", index, false,
          [&] { buffer.assign(replacement); },
          "failed parser buffer assign keeps parsed input");
      auto parsed = facade.parse_borrowed(padded_string_view{buffer});
      check(parsed.has_value(), "previous padded input still parses");
      if (parsed) {
        check(parsed->root()["ok"].as_bool() == true,
              "previous padded input value");
      }
    }
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d padded_string allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("padded_string allocation checks passed\n");
  return 0;
}
