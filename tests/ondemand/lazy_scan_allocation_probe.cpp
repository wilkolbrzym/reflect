#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <string_view>

import reflect.engine;
import reflect.engine.format;
import reflect.json.lazy_scan;

namespace {

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_count = 0;
std::size_t fail_index = fail_none;
bool armed = false;
bool count_only = false;
bool fail_from_index = false;

void reset_window() {
  allocation_count = 0;
  fail_index = fail_none;
  armed = false;
  count_only = false;
  fail_from_index = false;
}

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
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

[[gnu::noinline]] void operator delete(void* pointer) noexcept {
  std::free(pointer);
}
[[gnu::noinline]] void operator delete[](void* pointer) noexcept {
  std::free(pointer);
}
[[gnu::noinline]] void operator delete(void* pointer, std::size_t) noexcept {
  std::free(pointer);
}
[[gnu::noinline]] void operator delete[](void* pointer,
                                          std::size_t) noexcept {
  std::free(pointer);
}

namespace {

using reflect::json::lazy::event;
using reflect::json::lazy::lazy_document;
using reflect::json::lazy::view;

struct root_state {
  lazy_document doc;
  view root{};
};

std::unique_ptr<root_state> make_root_state(
    std::string_view input,
    reflect::engine::format::parse_options options = {}) {
  auto scanned = lazy_document::scan(input, options);
  if (!scanned) {
    return nullptr;
  }
  auto state = std::make_unique<root_state>();
  state->doc = std::move(*scanned);
  auto root = state->doc.root();
  if (!root) {
    return nullptr;
  }
  state->root = *root;
  return state;
}

std::unique_ptr<lazy_document> make_doc(std::string_view input) {
  auto scanned = lazy_document::scan(input);
  if (!scanned) {
    return nullptr;
  }
  auto doc = std::make_unique<lazy_document>();
  *doc = std::move(*scanned);
  return doc;
}

template <class Setup, class BaselineOperation, class FailureOperation>
void check_noexcept_failure_sweep(const char* name, Setup&& setup,
                                  BaselineOperation&& baseline_operation,
                                  FailureOperation&& failure_operation) {
  {
    auto state = setup();
    check(state != nullptr, "scenario setup failed");
    if (state == nullptr) {
      return;
    }
    reset_window();
    armed = true;
    count_only = true;
    bool baseline = false;
    bool baseline_threw = false;
    try {
      baseline = baseline_operation(state);
    } catch (...) {
      baseline_threw = true;
    }
    armed = false;
    count_only = false;
    const std::size_t count = allocation_count;
    if (baseline_threw || !baseline) {
      std::fprintf(stderr, "FAIL: %s baseline threw=%d result=%d\n", name,
                   baseline_threw ? 1 : 0, baseline ? 1 : 0);
      ++failures;
      return;
    }
    check(count != 0, "scenario baseline allocated nothing");
    for (std::size_t index = 0; index < count; ++index) {
      auto iteration_state = setup();
      if (iteration_state == nullptr) {
        check(false, "scenario iteration setup failed");
        continue;
      }
      reset_window();
      armed = true;
      fail_index = index;
      bool threw_bad_alloc = false;
      bool threw_other = false;
      bool result = false;
      try {
        result = failure_operation(iteration_state);
      } catch (const std::bad_alloc&) {
        threw_bad_alloc = true;
      } catch (...) {
        threw_other = true;
      }
      armed = false;
      if (threw_bad_alloc || threw_other || !result) {
        std::fprintf(stderr,
                     "FAIL: %s allocation index %zu bad_alloc=%d other=%d "
                     "result=%d\n",
                     name, index, threw_bad_alloc ? 1 : 0,
                     threw_other ? 1 : 0, result ? 1 : 0);
        ++failures;
      }
    }
    auto persistent_state = setup();
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_index = 0;
    bool threw_bad_alloc = false;
    bool threw_other = false;
    bool result = false;
    try {
      result = failure_operation(persistent_state);
    } catch (const std::bad_alloc&) {
      threw_bad_alloc = true;
    } catch (...) {
      threw_other = true;
    }
    armed = false;
    if (threw_bad_alloc || threw_other || !result) {
      std::fprintf(stderr,
                   "FAIL: %s persistent failpoint bad_alloc=%d other=%d "
                   "result=%d\n",
                   name, threw_bad_alloc ? 1 : 0, threw_other ? 1 : 0,
                   result ? 1 : 0);
      ++failures;
    }
  }
}

void check_escaped_string_case(const char* name, std::string_view input,
                               std::string_view expected) {
  auto make_state = [&]() { return make_root_state(input); };
  {
    auto state = make_state();
    check(state != nullptr, "escaped string setup failed");
    if (state == nullptr) {
      return;
    }
    reset_window();
    armed = true;
    count_only = true;
    bool baseline_ok = false;
    try {
      baseline_ok = state->root.as_string() == expected;
    } catch (...) {
      baseline_ok = false;
    }
    armed = false;
    count_only = false;
    const std::size_t count = allocation_count;
    if (!baseline_ok) {
      std::fprintf(stderr, "FAIL: %s as_string baseline mismatch\n", name);
      ++failures;
      return;
    }
    for (std::size_t index = 0; index < count; ++index) {
      auto iteration_state = make_state();
      if (iteration_state == nullptr) {
        check(false, "escaped as_string iteration setup failed");
        continue;
      }
      reset_window();
      armed = true;
      fail_index = index;
      bool threw_bad_alloc = false;
      bool threw_other = false;
      bool value_ok = false;
      try {
        const std::string_view text = iteration_state->root.as_string();
        value_ok = text == expected;
      } catch (const std::bad_alloc&) {
        threw_bad_alloc = true;
      } catch (...) {
        threw_other = true;
      }
      armed = false;
      if (threw_other || (!threw_bad_alloc && !value_ok)) {
        std::fprintf(stderr,
                     "FAIL: %s as_string index %zu bad_alloc=%d other=%d "
                     "value_ok=%d\n",
                     name, index, threw_bad_alloc ? 1 : 0,
                     threw_other ? 1 : 0, value_ok ? 1 : 0);
        ++failures;
      }
    }
  }

  {
    auto state = make_state();
    check(state != nullptr, "escaped get_string setup failed");
    if (state == nullptr) {
      return;
    }
    reset_window();
    armed = true;
    count_only = true;
    bool baseline_ok = false;
    try {
      auto result = state->root.get_string();
      baseline_ok = result.has_value() && *result == expected;
    } catch (...) {
      baseline_ok = false;
    }
    armed = false;
    count_only = false;
    const std::size_t count = allocation_count;
    if (!baseline_ok) {
      std::fprintf(stderr, "FAIL: %s get_string baseline mismatch\n", name);
      ++failures;
      return;
    }
    for (std::size_t index = 0; index < count; ++index) {
      auto iteration_state = make_state();
      if (iteration_state == nullptr) {
        check(false, "escaped get_string iteration setup failed");
        continue;
      }
      reset_window();
      armed = true;
      fail_index = index;
      bool threw_bad_alloc = false;
      bool threw_other = false;
      bool value_ok = false;
      bool returned_error = false;
      try {
        auto result = iteration_state->root.get_string();
        if (result) {
          value_ok = *result == expected;
        } else {
          returned_error = true;
        }
      } catch (const std::bad_alloc&) {
        threw_bad_alloc = true;
      } catch (...) {
        threw_other = true;
      }
      armed = false;
      if (threw_other || (!threw_bad_alloc && !returned_error && !value_ok)) {
        std::fprintf(stderr,
                     "FAIL: %s get_string index %zu bad_alloc=%d other=%d "
                     "error=%d value_ok=%d\n",
                     name, index, threw_bad_alloc ? 1 : 0,
                     threw_other ? 1 : 0, returned_error ? 1 : 0,
                     value_ok ? 1 : 0);
        ++failures;
      }
    }
  }
}

}  // namespace

int main() {
  using reflect::engine::format::duplicate_keys;
  using reflect::engine::format::parse_options;

  // Default-constructed and moved-from cursors are safe without a document.
  {
    reflect::json::lazy::cursor detached;
    event item{};
    check(detached.next(item) == reflect::json::lazy::cursor_status::end,
          "default cursor next end");
    check(!detached.has_error(), "default cursor no error");
  }

  // root() canonical fallback and whitespace-only end-of-input behavior.
  check_noexcept_failure_sweep(
      "root canonical fallback",
      []() { return make_doc("\"\\x\""); },
      [](const std::unique_ptr<lazy_document>& doc) {
        auto root = doc->root();
        return !root.has_value();
      },
      [](const std::unique_ptr<lazy_document>& doc) {
        auto root = doc->root();
        return !root.has_value();
      });
  check_noexcept_failure_sweep(
      "root whitespace end",
      []() { return make_doc("   \n\t "); },
      [](const std::unique_ptr<lazy_document>& doc) {
        auto root = doc->root();
        return !root.has_value();
      },
      [](const std::unique_ptr<lazy_document>& doc) {
        auto root = doc->root();
        return !root.has_value();
      });

  const std::string_view malformed_object = "{\"a\":1,}";
  const std::string_view malformed_array = "[1,]";

  check_noexcept_failure_sweep(
      "find_field malformed fallback",
      [&]() { return make_root_state(malformed_object); },
      [](const std::unique_ptr<root_state>& state) {
        auto found = state->root.find_field("missing");
        return !found.has_value();
      },
      [](const std::unique_ptr<root_state>& state) {
        auto found = state->root.find_field("missing");
        return !found.has_value();
      });
  check_noexcept_failure_sweep(
      "find_field_unordered malformed fallback",
      [&]() { return make_root_state(malformed_object); },
      [](const std::unique_ptr<root_state>& state) {
        auto found = state->root.find_field_unordered("a");
        return !found.has_value();
      },
      [](const std::unique_ptr<root_state>& state) {
        auto found = state->root.find_field_unordered("a");
        return !found.has_value();
      });
  check_noexcept_failure_sweep(
      "at_index malformed fallback",
      [&]() { return make_root_state(malformed_array); },
      [](const std::unique_ptr<root_state>& state) {
        auto item = state->root.at_index(1);
        return !item.has_value();
      },
      [](const std::unique_ptr<root_state>& state) {
        auto item = state->root.at_index(1);
        return !item.has_value();
      });
  check_noexcept_failure_sweep(
      "count_elements malformed fallback",
      [&]() { return make_root_state(malformed_object); },
      [](const std::unique_ptr<root_state>& state) {
        auto count = state->root.count_elements();
        return !count.has_value();
      },
      [](const std::unique_ptr<root_state>& state) {
        auto count = state->root.count_elements();
        return !count.has_value();
      });

  // Streaming for_each_member/element with malformed fallback.
  {
    auto run_member = [&](const std::unique_ptr<root_state>& state) {
      std::size_t calls = 0;
      auto result = state->root.for_each_member(
          [&](std::string_view, view) { ++calls; });
      return !result.has_value() && calls == 1;
    };
    auto run_element = [&](const std::unique_ptr<root_state>& state) {
      std::size_t calls = 0;
      auto result = state->root.for_each_element([&](view) { ++calls; });
      return !result.has_value() && calls == 1;
    };
    auto make_object = [&]() { return make_root_state(malformed_object); };
    auto make_array = [&]() { return make_root_state(malformed_array); };
    check_noexcept_failure_sweep("for_each_member malformed", make_object,
                                 run_member, run_member);
    check_noexcept_failure_sweep("for_each_element malformed", make_array,
                                 run_element, run_element);

    // Cached iteration after a first_wins lookup left a partial child index.
    parse_options first;
    first.duplicates = duplicate_keys::first_wins;
    auto make_cached = [&]() {
      auto state = make_root_state(malformed_object, first);
      if (state == nullptr) {
        return state;
      }
      auto found = state->root.find_field("a");
      if (!found || !found->has_value()) {
        return std::unique_ptr<root_state>{};
      }
      return state;
    };
    auto run_cached = [&](const std::unique_ptr<root_state>& state) {
      std::size_t calls = 0;
      auto result = state->root.for_each_member(
          [&](std::string_view, view) { ++calls; });
      return !result.has_value() && calls == 1;
    };
    check_noexcept_failure_sweep("for_each_member cached malformed",
                                 make_cached, run_cached, run_cached);
  }

  // Escaped strings: both short and above-SSO lengths surface throw/cache
  // allocation failures instead of returning an empty valid view.
  check_escaped_string_case("escaped short",
                            R"("a\nb")", std::string_view{"a\nb"});
  check_escaped_string_case(
      "escaped long",
      R"("top\nsecret-long-string-0123456789abcdef")",
      std::string_view{"top\nsecret-long-string-0123456789abcdef"});

  // Escaped cache insertion allocation failure at a deque block boundary.
  {
    std::string cache_input = "[";
    for (int i = 0; i < 32; ++i) {
      if (i != 0) {
        cache_input.push_back(',');
      }
      cache_input += R"("v\nlong-string-0123456789abcdef")";
    }
    cache_input += "]";
    const std::string_view cache_expected = "v\nlong-string-0123456789abcdef";
    auto make_filled = [&](std::size_t decoded) {
      auto state = make_root_state(cache_input);
      if (state == nullptr) {
        return state;
      }
      auto count = state->root.count_elements();
      if (!count || *count != std::size_t{32}) {
        return std::unique_ptr<root_state>{};
      }
      for (std::size_t i = 0; i < decoded; ++i) {
        auto item = state->root.at_index(i);
        if (!item || !item->has_value() ||
            (*item)->as_string() != cache_expected) {
          return std::unique_ptr<root_state>{};
        }
      }
      return state;
    };
    std::size_t cache_boundary = 0;
    bool found_boundary = false;
    for (std::size_t k = 0; k < 32; ++k) {
      auto state = make_filled(k);
      if (state == nullptr) {
        check(false, "cache boundary setup failed");
        break;
      }
      reset_window();
      armed = true;
      count_only = true;
      bool ok = false;
      try {
        auto item = state->root.at_index(k);
        ok = item && item->has_value() &&
             (*item)->as_string() == cache_expected;
      } catch (...) {
        ok = false;
      }
      armed = false;
      count_only = false;
      if (ok && allocation_count >= 2) {
        cache_boundary = k;
        found_boundary = true;
        break;
      }
    }
    check(found_boundary, "cache insertion allocation boundary found");
    if (found_boundary) {
      auto setup = [&]() { return make_filled(cache_boundary); };
      auto baseline = [&](const std::unique_ptr<root_state>& state) {
        auto item = state->root.at_index(cache_boundary);
        return item && item->has_value() &&
               (*item)->as_string() == cache_expected;
      };
      auto failure = [&](const std::unique_ptr<root_state>& state) {
        auto item = state->root.at_index(cache_boundary);
        if (!item || !item->has_value()) {
          return false;
        }
        try {
          return (*item)->as_string() == cache_expected;
        } catch (const std::bad_alloc&) {
          return true;
        } catch (...) {
          return false;
        }
      };
      check_noexcept_failure_sweep("escaped cache insertion", setup,
                                   baseline, failure);
    }
  }

  // Escaped object key lookup/iteration: allocation failures must not turn
  // the decoded key into an empty key match or callback key.
  {
    const std::string_view escaped_key_input =
        R"({"long\u0041key0123456789abcdef":42})";
    auto make_state = [&]() { return make_root_state(escaped_key_input); };
    {
      auto state = make_state();
      check(state != nullptr, "escaped key setup failed");
      if (state != nullptr) {
        auto found = state->root.find_field(std::string_view{});
        check(found.has_value() && !found->has_value(),
              "escaped key empty lookup baseline");
      }
    }
    auto baseline_lookup = [](const std::unique_ptr<root_state>& state) {
      auto found = state->root.find_field(std::string_view{});
      return found.has_value() && !found->has_value();
    };
    auto failure_lookup = [](const std::unique_ptr<root_state>& state) {
      auto found = state->root.find_field(std::string_view{});
      return !found.has_value();
    };
    check_noexcept_failure_sweep("escaped key empty lookup", make_state,
                                 baseline_lookup, failure_lookup);

    auto baseline_fresh_iteration =
        [](const std::unique_ptr<root_state>& state) {
          std::size_t calls = 0;
          std::size_t key_length = 0;
          auto result =
              state->root.for_each_member([&](std::string_view key, view) {
                ++calls;
                key_length = key.size();
              });
          return result.has_value() && calls == 1 && key_length == 24;
        };
    auto failure_fresh_iteration =
        [](const std::unique_ptr<root_state>& state) {
          std::size_t calls = 0;
          std::size_t key_length = 0;
          auto result =
              state->root.for_each_member([&](std::string_view key, view) {
                ++calls;
                key_length = key.size();
              });
          return !result.has_value() && calls == 0 && key_length == 0;
        };
    check_noexcept_failure_sweep("escaped key streaming iteration",
                                 make_state, baseline_fresh_iteration,
                                 failure_fresh_iteration);

    auto make_cached = [&]() {
      auto state = make_root_state(escaped_key_input);
      if (state == nullptr) {
        return state;
      }
      auto count = state->root.count_elements();
      if (!count || *count != std::size_t{1}) {
        return std::unique_ptr<root_state>{};
      }
      return state;
    };
    auto baseline_cached_iteration =
        [](const std::unique_ptr<root_state>& state) {
          std::size_t calls = 0;
          std::size_t key_length = 0;
          auto result =
              state->root.for_each_member([&](std::string_view key, view) {
                ++calls;
                key_length = key.size();
              });
          return result.has_value() && calls == 1 && key_length == 24;
        };
    auto failure_cached_iteration =
        [](const std::unique_ptr<root_state>& state) {
          std::size_t calls = 0;
          auto result = state->root.for_each_member(
              [&](std::string_view, view) { ++calls; });
          return !result.has_value() && calls == 0;
        };
    check_noexcept_failure_sweep("escaped key cached iteration", make_cached,
                                 baseline_cached_iteration,
                                 failure_cached_iteration);
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d lazy_scan allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("lazy_scan allocation checks passed\n");
  return 0;
}
