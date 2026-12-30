#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

import reflect;

namespace {

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_count = 0;
std::size_t fail_index = fail_none;
bool armed = false;
bool count_only = false;
bool fail_from_index = false;
bool fail_with_length_error = false;

void reset_window() {
  allocation_count = 0;
  fail_index = fail_none;
  armed = false;
  count_only = false;
  fail_from_index = false;
  fail_with_length_error = false;
}

struct injected_length_error : std::length_error {
  injected_length_error() : std::length_error("") {}
  const char* what() const noexcept override {
    return "injected length error";
  }
};

}  // namespace

void* operator new(std::size_t size) {
  if (armed) {
    const std::size_t index = allocation_count++;
    if (!count_only &&
        (fail_from_index ? index >= fail_index : index == fail_index)) {
      if (fail_with_length_error) {
        throw injected_length_error{};
      }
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

struct point {
  int x = 0;
  int y = 0;
};

auto reflect_fields(const point&) {
  return std::tuple{
      reflect::engine::field{"x", &point::x},
      reflect::engine::field{"y", &point::y},
  };
}

struct throwing_bad_alloc_value {
  int value = 0;
};

auto reflect_fields(const throwing_bad_alloc_value& input) {
  if (input.value < 0) {
    throw std::bad_alloc{};
  }
  return std::tuple{
      reflect::engine::field{"value",
                             &throwing_bad_alloc_value::value},
  };
}

struct throwing_length_error_value {
  int value = 0;
};

auto reflect_fields(const throwing_length_error_value& input) {
  if (input.value < 0) {
    throw injected_length_error{};
  }
  return std::tuple{
      reflect::engine::field{"value",
                             &throwing_length_error_value::value},
  };
}

std::string build_text(builder& input) {
  auto built = input.build();
  if (!built) {
    return {};
  }
  return reflect::json::stringify(*built);
}

void expect_failed_allocation(builder& b, std::size_t depth,
                              const char* expected = "out of memory") {
  check(b.failed(), "allocation failure latches failed()");
  check(!b.ok(), "failed builder is not ok()");
  check(!b.complete(), "failed builder is not complete()");
  check(b.depth() == depth, "allocation failure preserves frame depth");
  check(b.error().code == error_code::custom,
        "allocation failure latches custom code");
  check(b.error().message == std::string{expected},
        "allocation failure uses stable message");
  check(b.error().offset == 0, "allocation failure offset is zero");
  check(b.error().line == 0, "allocation failure line is zero");
  check(b.error().column == 0, "allocation failure column is zero");
  check(b.error().path.empty(), "allocation failure path is empty");
  auto built = b.build();
  check(!built.has_value(), "failed builder build reports error");
  if (!built) {
    check(built.error().code == error_code::custom,
          "failed build keeps custom code");
    check(built.error().message == std::string{expected},
          "failed build keeps stable message");
  }
}

template <class Prepare, class Operate, class Verify>
std::size_t sweep_one_shot(const char* name, Prepare prepare,
                           Operate operate, Verify verify,
                           bool throw_length_error = false) {
  std::size_t count = 0;
  {
    builder b;
    prepare(b);
    reset_window();
    armed = true;
    count_only = true;
    bool escaped = false;
    try {
      operate(b);
    } catch (...) {
      escaped = true;
    }
    armed = false;
    count = allocation_count;
    reset_window();
    if (escaped) {
      std::fprintf(stderr, "FAIL: %s baseline threw\n", name);
      ++failures;
      return count;
    }
  }
  for (std::size_t index = 0; index < count; ++index) {
    builder b;
    prepare(b);
    reset_window();
    armed = true;
    fail_index = index;
    fail_with_length_error = throw_length_error;
    bool escaped = false;
    try {
      operate(b);
    } catch (...) {
      escaped = true;
    }
    armed = false;
    reset_window();
    if (escaped) {
      std::fprintf(stderr, "FAIL: %s index %zu escaped exception\n", name,
                   index);
      ++failures;
      continue;
    }
    verify(b, index);
  }
  return count;
}

void run_allocate_through_persistent(const char* name,
                                     auto prepare,
                                     auto operate,
                                     auto verify,
                                     bool throw_length_error = false) {
  builder b;
  prepare(b);
  reset_window();
  armed = true;
  fail_from_index = true;
  fail_index = 0;
  fail_with_length_error = throw_length_error;
  bool escaped = false;
  try {
    operate(b);
  } catch (...) {
    escaped = true;
  }
  armed = false;
  reset_window();
  if (escaped) {
    std::fprintf(stderr, "FAIL: %s persistent failure escaped\n", name);
    ++failures;
    return;
  }
  verify(b);
}

void check_clear_and_rebuild_object_close() {
  builder b;
  b.begin_object();
  b.key("long-key-0123456789abcdef");
  b.begin_array();
  b.integer(1);
  reset_window();
  armed = true;
  fail_index = 0;
  bool escaped = false;
  try {
    b.end_array();
  } catch (...) {
    escaped = true;
  }
  armed = false;
  reset_window();
  check(!escaped, "object-parent array close failure did not escape");
  expect_failed_allocation(b, 2);
  b.end_object();
  check(b.failed(), "later end_object keeps failed state");
  check(b.error().code == error_code::custom,
        "later end_object does not latch syntax error");
  check(b.error().message == std::string{"out of memory"},
        "later end_object keeps allocation message");
  b.clear();
  check(b.ok(), "clear recovers failed builder");
  b.begin_object();
  b.key("long-key-0123456789abcdef");
  b.begin_array();
  b.integer(1);
  b.end_array();
  b.end_object();
  check(build_text(b) == std::string{R"json({"long-key-0123456789abcdef":[1]})json"},
        "rebuilt object-parent array produces intended JSON");
}

void check_allocation_paths() {
  const std::string long_key = "long-key-0123456789abcdef";
  const std::string long_value = "long-value-0123456789abcdef";

  // #440: nested empty array close into a fresh parent array (zero items).
  auto count = sweep_one_shot(
      "close empty array into array",
      [](builder& b) {
        b.begin_array().begin_array();
      },
      [](builder& b) {
        b.end_array();
      },
      [](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_array();
        check(b.error().message == std::string{"out of memory"},
              "failed close keeps allocation error after later close");
        b.clear();
        b.begin_array().begin_array().end_array().end_array();
        check(build_text(b) == std::string{"[[]]"},
              "recovered array-array close produces [[]]");
      });
  check(count > 0, "array-array close probe saw allocations");

  // #440: nested empty array close into a fresh parent object (zero keys).
  count = sweep_one_shot(
      "close empty array into object",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
        b.begin_array();
      },
      [](builder& b) {
        b.end_array();
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_object();
        check(b.error().code == error_code::custom,
              "failed array close does not introduce object syntax error");
        check(b.error().message == std::string{"out of memory"},
              "failed array close keeps object error");
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.begin_array();
        b.end_array();
        b.end_object();
        check(build_text(b) ==
                  std::string{R"json({"long-key-0123456789abcdef":[]})json"},
              "recovered object-array close produces intended JSON");
      });
  check(count > 0, "array-object close probe saw allocations");

  // #440: nested empty object close into a fresh parent array.
  count = sweep_one_shot(
      "close empty object into array",
      [](builder& b) {
        b.begin_array().begin_object();
      },
      [](builder& b) {
        b.end_object();
      },
      [](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_array();
        check(b.error().code == error_code::custom,
              "failed object close does not introduce array syntax error");
        b.clear();
        b.begin_array().begin_object().end_object().end_array();
        check(build_text(b) == std::string{"[{}]"},
              "recovered array-object close produces [{}]");
      });
  check(count > 0, "object-array close probe saw allocations");

  // #440: nested empty object close into a fresh parent object.
  count = sweep_one_shot(
      "close empty object into object",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
        b.begin_object();
      },
      [](builder& b) {
        b.end_object();
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_object();
        check(b.error().message == std::string{"out of memory"},
              "failed object close keeps object error");
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.begin_object();
        b.end_object();
        b.end_object();
        check(build_text(b) ==
                  std::string{R"json({"long-key-0123456789abcdef":{}})json"},
              "recovered object-object close produces intended JSON");
      });
  check(count > 0, "object-object close probe saw allocations");

  // #440: non-empty array close into a fresh object parent (flattening repro).
  count = sweep_one_shot(
      "close populated array into object",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
        b.begin_array();
        b.integer(1);
      },
      [](builder& b) {
        b.end_array();
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_object();
        check(b.error().code == error_code::custom,
              "failed populated array close keeps custom error");
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.begin_array();
        b.integer(1);
        b.end_array();
        b.end_object();
        check(build_text(b) ==
                  std::string{
                      R"json({"long-key-0123456789abcdef":[1]})json"},
              "recovered populated array close produces intended JSON");
      });
  check(count > 0, "populated array close probe saw allocations");

  // #440: non-empty object close into a fresh array parent.
  count = sweep_one_shot(
      "close populated object into array",
      [](builder& b) {
        b.begin_array();
        b.begin_object();
        b.key("a");
        b.integer(1);
      },
      [](builder& b) {
        b.end_object();
      },
      [](builder& b, std::size_t) {
        expect_failed_allocation(b, 2);
        b.end_array();
        check(b.error().code == error_code::custom,
              "failed populated object close keeps custom error");
        b.clear();
        b.begin_array();
        b.begin_object();
        b.key("a");
        b.integer(1);
        b.end_object();
        b.end_array();
        check(build_text(b) == std::string{R"json([{"a":1}])json"},
              "recovered populated object close produces intended JSON");
      });
  check(count > 0, "populated object close probe saw allocations");

  // Root container closes use pooled engine document storage; the global
  // operator new probe has no staging allocation there, so check the normal
  // root array/object results and that no frame is dropped.
  {
    builder b;
    b.begin_array().begin_array().integer(1).end_array().end_array();
    check(b.complete(), "root nested array is complete");
    auto built = b.build();
    check(built.has_value(), "root nested array build succeeds");
    if (built) {
      check(reflect::json::stringify(*built) == std::string{"[[1]]"},
            "root nested array produces [[1]]");
    }
  }
  {
    builder b;
    b.begin_object().key("k").begin_array().integer(1).end_array().end_object();
    check(b.complete(), "root object is complete");
    auto built = b.build();
    check(built.has_value(), "root object build succeeds");
    if (built) {
      check(reflect::json::stringify(*built) ==
                std::string{R"json({"k":[1]})json"},
            "root object produces {\"k\":[1]}");
    }
  }
  {
    builder b;
    b.begin_array().end_array();
    check(build_text(b) == std::string{"[]"}, "empty root array closes");
  }
  {
    builder b;
    b.begin_object().end_object();
    check(build_text(b) == std::string{"{}"}, "empty root object closes");
  }

  // #398: scalar string staging into a fresh object parent.
  count = sweep_one_shot(
      "object string",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
      },
      [&](builder& b) {
        b.string(long_value);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.end_object();
        check(b.failed(), "later end_object after string failure stays failed");
        check(b.error().message == std::string{"out of memory"},
              "later end_object after string failure keeps error");
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.string(long_value);
        b.end_object();
        check(build_text(b) ==
                  std::string{R"json({"long-key-0123456789abcdef":)json"
                              R"json("long-value-0123456789abcdef"})json"},
              "recovered object string produces intended JSON");
      });
  check(count > 0, "object string probe saw allocations");

  // #398: scalar string staging into a fresh array parent.
  count = sweep_one_shot(
      "array string",
      [](builder& b) {
        b.begin_array();
      },
      [&](builder& b) {
        b.string(long_value);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.end_array();
        check(b.error().code == error_code::custom,
              "later end_array after string failure keeps custom error");
        b.clear();
        b.begin_array();
        b.string(long_value);
        b.end_array();
        check(build_text(b) ==
                  std::string{R"json(["long-value-0123456789abcdef"])json"},
              "recovered array string produces intended JSON");
      });
  check(count > 0, "array string probe saw allocations");

  // #398: scalar integer attach into a fresh object parent.
  count = sweep_one_shot(
      "object integer",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
      },
      [](builder& b) {
        b.integer(7);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.integer(7);
        b.end_object();
        check(build_text(b) ==
                  std::string{
                      R"json({"long-key-0123456789abcdef":7})json"},
              "recovered object integer produces intended JSON");
      });
  check(count > 0, "object integer probe saw allocations");

  // #398: key byte storage failure.
  count = sweep_one_shot(
      "key bytes",
      [](builder& b) {
        b.begin_object();
      },
      [&](builder& b) {
        b.key(long_key);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.clear();
        b.begin_object();
        b.key(long_key);
        b.integer(1);
        b.end_object();
        check(build_text(b) ==
                  std::string{
                      R"json({"long-key-0123456789abcdef":1})json"},
              "recovered key produces intended JSON");
      });
  check(count > 0, "key bytes probe saw allocations");

  // #398: hash index construction failure after linear_key_limit entries.
  auto prepare_index = [&](builder& b) {
    b.begin_object();
    for (int index = 0; index < 8; ++index) {
      b.key("long-index-key-" + std::to_string(index) +
            "-0123456789abcdef");
      b.integer(index);
    }
  };
  auto expected_index_text = [&]() {
    builder expected;
    prepare_index(expected);
    expected.key("trigger-long-key-0123456789abcdef").integer(9);
    expected.end_object();
    return build_text(expected);
  }();
  count = sweep_one_shot(
      "key hash index",
      prepare_index,
      [](builder& b) {
        b.key("trigger-long-key-0123456789abcdef");
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        // A subsequent key/value must remain a no-op with the same error.
        b.integer(9);
        b.end_object();
        check(b.error().code == error_code::custom,
              "failed key index keeps custom error");
        check(b.error().message == std::string{"out of memory"},
              "failed key index keeps allocation message");
        b.clear();
        b.begin_object();
        for (int index = 0; index < 8; ++index) {
          b.key("long-index-key-" + std::to_string(index) +
                "-0123456789abcdef");
          b.integer(index);
        }
        b.key("trigger-long-key-0123456789abcdef").integer(9);
        b.end_object();
        check(build_text(b) == expected_index_text,
              "recovered key index produces intended JSON");
      });
  check(count > 0, "key hash index probe saw allocations");

  // #398: duplicate-key error message allocation failure latches OOM.
  count = sweep_one_shot(
      "key duplicate error message",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
        b.integer(1);
      },
      [&](builder& b) {
        b.key(long_key);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.clear();
        check(b.ok(), "clear recovers duplicate key allocation failure");
      });
  check(count > 0, "duplicate key message probe saw allocations");

  // #398: reflected value<T> conversion and attach allocations into object.
  const std::vector<int> numbers{1, 2, 3};
  count = sweep_one_shot(
      "value vector into object",
      [&](builder& b) {
        b.begin_object();
        b.key("items");
      },
      [&](builder& b) {
        b.value(numbers);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1);
        b.clear();
        b.begin_object();
        b.key("items");
        b.value(numbers);
        b.end_object();
        check(build_text(b) == std::string{R"json({"items":[1,2,3]})json"},
              "recovered value<T> object produces intended JSON");
      });
  check(count >= 2, "value<T> object probe saw conversion and attach allocations");

  // #398: one-shot length_error during value<T> conversion/attach maps to the
  // stable storage-limit message, not a formatted conversion exception.
  count = sweep_one_shot(
      "value vector length_error",
      [&](builder& b) {
        b.begin_object();
        b.key("items");
      },
      [&](builder& b) {
        b.value(numbers);
      },
      [&](builder& b, std::size_t) {
        expect_failed_allocation(b, 1, "storage limit exceeded");
        b.clear();
        b.begin_object();
        b.key("items");
        b.value(numbers);
        b.end_object();
        check(build_text(b) == std::string{R"json({"items":[1,2,3]})json"},
              "recovered length_error value<T> object produces intended JSON");
      },
      true);
  check(count >= 2,
        "value<T> length_error probe saw conversion and attach allocations");

  // #398: reflected value<T> attach into a fresh array parent.
  count = sweep_one_shot(
      "value struct into array",
      [](builder& b) {
        b.begin_array();
      },
      [](builder& b) {
        b.value(point{3, 4});
      },
      [](builder& b, std::size_t) {
        check(b.failed(), "value<T> array failure latches failed()");
        check(b.error().code == error_code::custom,
              "value<T> array failure latches custom code");
        b.clear();
        b.begin_array();
        b.value(point{3, 4});
        b.end_array();
        check(build_text(b) == std::string{R"json([{"x":3,"y":4}])json"},
              "recovered value<T> array produces intended JSON");
      });
  check(count >= 2, "value<T> array probe saw conversion and attach allocations");

  // #398: attach of an embedded scalar DOM value into an object.
  auto parsed = reflect::json::parse(std::string_view{R"json("abcdefghij")json"});
  check(parsed.has_value(), "DOM scalar parse succeeds");
  if (parsed) {
    count = sweep_one_shot(
        "engine value attach into object",
        [&](builder& b) {
          b.begin_object();
          b.key("k");
        },
        [&](builder& b) {
          b.value(parsed->root());
        },
        [&](builder& b, std::size_t) {
          expect_failed_allocation(b, 1);
          b.clear();
          b.begin_object();
          b.key("k");
          b.value(parsed->root());
          b.end_object();
          check(build_text(b) == std::string{R"json({"k":"abcdefghij"})json"},
                "recovered DOM scalar attach produces intended JSON");
        });
    check(count > 0, "engine value attach probe saw allocations");
  }

  // #398: allocation failures while converting embedded DOM arrays latch and
  // recover through clear().
  auto parsed_array = reflect::json::parse(std::string_view{"[1,2,3]"});
  check(parsed_array.has_value(), "DOM array parse succeeds");
  if (parsed_array) {
    count = sweep_one_shot(
        "engine array value into object",
        [&](builder& b) {
          b.begin_object();
          b.key("items");
        },
        [&](builder& b) {
          b.value(parsed_array->root());
        },
        [&](builder& b, std::size_t) {
          expect_failed_allocation(b, 1);
          b.clear();
          b.begin_object();
          b.key("items");
          b.value(parsed_array->root());
          b.end_object();
          check(build_text(b) == std::string{R"json({"items":[1,2,3]})json"},
                "recovered DOM array value produces intended JSON");
        });
    check(count >= 2,
          "engine array value probe saw conversion and attach allocations");
  }

  // #398: allocation failures while converting embedded DOM objects latch and
  // recover through clear().
  auto parsed_object = reflect::json::parse(std::string_view{
      R"json({"long-key-a-0123456789abcdef":1,"long-key-b-0123456789abcdef":2})json"});
  check(parsed_object.has_value(), "DOM object parse succeeds");
  if (parsed_object) {
    count = sweep_one_shot(
        "engine object value at root",
        [](builder&) {},
        [&](builder& b) {
          b.value(parsed_object->root());
        },
        [&](builder& b, std::size_t) {
          expect_failed_allocation(b, 0);
          check(b.empty(), "failed DOM object conversion stages no root");
          b.clear();
          b.value(parsed_object->root());
          check(build_text(b) ==
                    std::string{
                        R"json({"long-key-a-0123456789abcdef":1,)json"
                        R"json("long-key-b-0123456789abcdef":2})json"},
                "recovered DOM object value produces intended JSON");
        });
    check(count > 0, "engine object value probe saw allocations");
  }

  // #398: value<T> conversion hooks throwing allocation exceptions map to the
  // same stable errors without adding a formatting allocation.
  {
    builder b;
    bool escaped = false;
    try {
      b.value(throwing_bad_alloc_value{-1});
    } catch (...) {
      escaped = true;
    }
    check(!escaped, "bad_alloc conversion hook did not escape");
    check(b.failed(), "bad_alloc conversion hook latches failed()");
    check(b.error().code == error_code::custom,
          "bad_alloc conversion hook latches custom code");
    check(b.error().message == std::string{"out of memory"},
          "bad_alloc conversion hook uses stable message");
    b.clear();
    check(b.ok(), "clear recovers bad_alloc conversion hook");
  }
  {
    builder b;
    bool escaped = false;
    try {
      b.value(throwing_length_error_value{-1});
    } catch (...) {
      escaped = true;
    }
    check(!escaped, "length_error conversion hook did not escape");
    check(b.failed(), "length_error conversion hook latches failed()");
    check(b.error().code == error_code::custom,
          "length_error conversion hook latches custom code");
    check(b.error().message == std::string{"storage limit exceeded"},
          "length_error conversion hook uses stable message");
    b.clear();
    check(b.ok(), "clear recovers length_error conversion hook");
  }

  // #398: persistent allocation failure during value<T> attach uses the
  // allocation-free fallback message, not a formatted concrete exception.
  {
    builder b;
    b.begin_object();
    b.key("items");
    reset_window();
    armed = true;
    fail_from_index = true;
    fail_index = 1;  // conversion reserve succeeds; attach push fails.
    bool escaped = false;
    try {
      b.value(numbers);
    } catch (...) {
      escaped = true;
    }
    armed = false;
    reset_window();
    check(!escaped, "persistent value<T> attach failure did not escape");
    check(b.failed(), "persistent value<T> attach latches failed()");
    check(b.error().code == error_code::custom,
          "persistent value<T> attach latches custom code");
    check(b.error().message == std::string{"out of memory"},
          "persistent value<T> attach uses fallback message");
    b.clear();
    check(b.ok(), "clear recovers persistent value<T> attach failure");
  }

  // #398: persistent length_error during value<T> conversion latches the
  // stable storage-limit message without allocating.
  run_allocate_through_persistent(
      "persistent value length_error",
      [&](builder& b) {
        b.begin_object();
        b.key("items");
      },
      [&](builder& b) {
        b.value(numbers);
      },
      [](builder& b) {
        expect_failed_allocation(b, 1, "storage limit exceeded");
        b.clear();
        check(b.ok(), "clear recovers persistent length_error failure");
      },
      true);

  // #398: persistent allocation failure during object string attach.
  run_allocate_through_persistent(
      "persistent object string",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
      },
      [&](builder& b) {
        b.string(long_value);
      },
      [](builder& b) {
        expect_failed_allocation(b, 1);
        b.clear();
        check(b.ok(), "clear recovers persistent string failure");
      });

  // #398: persistent allocation failure during close_container.
  run_allocate_through_persistent(
      "persistent close",
      [&](builder& b) {
        b.begin_object();
        b.key(long_key);
        b.begin_array();
        b.integer(1);
      },
      [](builder& b) {
        b.end_array();
      },
      [&](builder& b) {
        expect_failed_allocation(b, 2);
        b.clear();
        check(b.ok(), "clear recovers persistent close failure");
      });

  // #398: str() serialization allocation failure preserves staged value.
  auto setup_str = [&](builder& b) {
    b.begin_object();
    b.key(long_key);
    b.begin_array();
    b.string(long_value);
    b.integer(2);
    b.end_array();
    b.end_object();
  };
  const std::string expected_str =
      std::string{R"json({"long-key-0123456789abcdef":)json"} +
      R"json(["long-value-0123456789abcdef",2]})json";
  count = sweep_one_shot(
      "builder str serialization",
      setup_str,
      [](builder& b) {
        auto text = b.str();
        (void)text;
      },
      [&](builder& b, std::size_t) {
        check(b.ok(), "str serialization failure does not fail builder");
        check(b.complete(), "str serialization failure keeps complete state");
        check(b.depth() == 0, "str serialization failure keeps depth zero");
        auto retried = b.str();
        check(retried.has_value(), "retry str after allocation failure works");
        if (retried) {
          check(*retried == expected_str,
                "retry str produces intended serialization");
        }
        check(b.empty(), "successful retried str consumes builder");
      });
  check(count > 0, "str serialization probe saw allocations");

  // str allocation failure preserves state for build() as well.
  {
    builder b;
    setup_str(b);
    reset_window();
    armed = true;
    fail_index = 0;
    auto failed = b.str();
    armed = false;
    reset_window();
    check(!failed.has_value(), "failed str reports error");
    if (!failed) {
      check(failed.error().code == error_code::custom,
            "failed str reports custom code");
      check(failed.error().message == std::string{"out of memory"},
            "failed str reports stable message");
    }
    check(b.ok(), "failed str leaves builder ok");
    check(b.complete(), "failed str leaves builder complete");
    auto built = b.build();
    check(built.has_value(), "build after failed str succeeds");
    if (built) {
      check(reflect::json::stringify(*built) == expected_str,
            "build after failed str returns staged value");
    }
    check(b.empty(), "build after failed str consumes builder");
  }

  check_clear_and_rebuild_object_close();
}

}  // namespace

void warm_up_engine_storage() {
  // Keep enough documents alive during warmup to populate the engine's
  // bounded document metadata pool. Later probes construct and retain
  // parsed documents alongside fresh builders, so a single warmup entry can
  // be exhausted and turn a pooled storage acquisition into a one-shot
  // allocation during a measured window.
  constexpr std::size_t warm_document_count = 8;
  std::vector<reflect::engine::document> documents;
  documents.reserve(warm_document_count);
  for (std::size_t index = 0; index < warm_document_count; ++index) {
    builder b;
    b.begin_array().integer(1).end_array();
    auto built = b.build();
    if (built) {
      documents.push_back(std::move(*built));
    }
  }
}

int main() {
  warm_up_engine_storage();
  check_allocation_paths();
  if (failures != 0) {
    std::fprintf(stderr, "%d builder allocation check(s) failed\n", failures);
    return 1;
  }
  std::printf("builder allocation checks passed\n");
  return 0;
}
