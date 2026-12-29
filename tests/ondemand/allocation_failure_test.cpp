#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <new>
#include <string>
#include <string_view>
#include <utility>

import reflect.engine;
import reflect.json.ondemand;

namespace {

bool allocation_failure_armed = false;
int triggered_allocations = 0;

class allocation_failure_guard {
 public:
  allocation_failure_guard() noexcept
      : previous_armed_(allocation_failure_armed) {
    allocation_failure_armed = true;
  }
  ~allocation_failure_guard() noexcept {
    allocation_failure_armed = previous_armed_;
  }
  allocation_failure_guard(const allocation_failure_guard&) = delete;
  allocation_failure_guard& operator=(const allocation_failure_guard&) =
      delete;

 private:
  bool previous_armed_;
};

[[noreturn]] void fail_allocation() {
  allocation_failure_armed = false;
  ++triggered_allocations;
  throw std::bad_alloc{};
}

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

}  // namespace

extern "C" void* __real__Znwm(std::size_t size);
extern "C" void* __real__Znam(std::size_t size);

extern "C" void* __wrap__Znwm(std::size_t size) {
  if (allocation_failure_armed) {
    fail_allocation();
  }
  return __real__Znwm(size);
}

extern "C" void* __wrap__Znam(std::size_t size) {
  if (allocation_failure_armed) {
    fail_allocation();
  }
  return __real__Znam(size);
}

namespace {

using reflect::engine::error_code;
using reflect::json::ondemand::document;
using reflect::json::ondemand::object_lookup;
using reflect::json::ondemand::owning_document;
using reflect::json::ondemand::value;

struct miss_state {
  bool has_value = true;
  error_code code = error_code::syntax;
  std::size_t offset = 999;
  std::uint32_t line = 0;
  std::uint32_t column = 0;
  std::string message;
  bool path_empty = false;
};

template <class Operation>
miss_state run_failed_miss(Operation&& operation) {
  miss_state state;
  {
    allocation_failure_guard guard;
    auto result = operation();
    state.has_value = result.has_value();
    if (!result) {
      state.code = result.error().code;
      state.offset = result.error().offset;
      state.line = result.error().line;
      state.column = result.error().column;
      state.message = result.error().message;
      state.path_empty = result.error().path.empty();
    }
  }
  return state;
}

}  // namespace

int main() {
  const std::string input =
      "{\"abcdefghijklmnopqrstuvwxyz\":1,\"a/b\":2,"
      "\"aaaaaaaaaaaaaaaaaaaa/bbbbbbbbbbbbbbbb\":3}";
  constexpr std::string_view long_escaped_pointer =
      "/aaaaaaaaaaaaaaaaaaaa~1bbbbbbbbbbbbbbbb";
  auto parsed = reflect::json::ondemand::parse(std::string_view{input});
  if (!parsed) {
    std::fputs("parse failed\n", stderr);
    return 1;
  }
  const document doc = std::move(*parsed);
  const value root = doc.root();
  auto owned_result =
      reflect::json::ondemand::parse_owning(std::string{input});
  if (!owned_result) {
    std::fputs("owning parse failed\n", stderr);
    return 1;
  }
  owning_document owned = std::move(*owned_result);

  check(root.at("/abcdefghijklmnopqrstuvwxyz").as_int64() == std::int64_t{1},
        "value::at plain pointer");
  check(root.at("/a~1b").as_int64() == std::int64_t{2},
        "value::at escaped pointer");
  check(root.at(long_escaped_pointer).as_int64() == std::int64_t{3},
        "value::at long escaped pointer");
  check(doc.at("/abcdefghijklmnopqrstuvwxyz").as_int64() ==
            std::int64_t{1},
        "document::at plain pointer");
  check(owned.at("/a~1b").as_int64() == std::int64_t{2},
        "owning_document::at escaped pointer");

  int before = triggered_allocations;
  bool valid = false;
  {
    allocation_failure_guard guard;
    valid = root.at("").valid();
  }
  check(valid, "empty pointer allocation-free root lookup");
  check(triggered_allocations == before,
        "empty pointer performed an allocation");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = root.at(long_escaped_pointer).valid();
  }
  check(!valid, "value::at allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "value::at failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = root.at_pointer(long_escaped_pointer).valid();
  }
  check(!valid, "value::at_pointer allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "value::at_pointer failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = doc.at(long_escaped_pointer).valid();
  }
  check(!valid, "document::at allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "document::at failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = doc.at_pointer(long_escaped_pointer).valid();
  }
  check(!valid, "document::at_pointer allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "document::at_pointer failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = owned.at(long_escaped_pointer).valid();
  }
  check(!valid, "owning_document::at allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "owning_document::at failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = owned.at_pointer(long_escaped_pointer).valid();
  }
  check(!valid, "owning_document::at_pointer allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "owning_document::at_pointer failure was not triggered");

  before = triggered_allocations;
  valid = true;
  {
    allocation_failure_guard guard;
    valid = root.at("/aaaaaaaaaaaaaaaaaaaa~1bbbbbbbbbbbbbbbbX").valid();
  }
  check(!valid, "missing pointer target allocation fallback invalid");
  check(triggered_allocations == before + 1,
        "missing pointer target failure was not triggered");

  auto lookup_parsed = reflect::json::ondemand::parse(
      std::string_view{"{\"abcdefghijklmnopqrstuvwxyz\":1}"});
  if (!lookup_parsed) {
    std::fputs("lookup parse failed\n", stderr);
    return 1;
  }
  const document lookup_doc = std::move(*lookup_parsed);
  const value lookup_root = lookup_doc.root();
  const auto miss_empty =
      lookup_root.lookup().find_field(std::string_view{});
  check(!miss_empty.has_value(), "empty key miss");
  if (!miss_empty) {
    check(miss_empty.error().code == error_code::missing_key,
          "empty key miss code");
    check(miss_empty.error().message == std::string{"missing key ''"},
          "empty key miss message");
  }
  const auto miss_one =
      lookup_root.lookup().find_field(std::string_view{"x"});
  check(!miss_one.has_value(), "one-byte key miss");
  if (!miss_one) {
    check(miss_one.error().code == error_code::missing_key,
          "one-byte key miss code");
    check(miss_one.error().message == std::string{"missing key 'x'"},
          "one-byte key miss message");
  }
  const auto miss_long = lookup_root.lookup().find_field(
      std::string_view{"abcdefghijklmnopqrstuvwxyz!"});
  check(!miss_long.has_value(), "long key miss");
  if (!miss_long) {
    check(miss_long.error().code == error_code::missing_key,
          "long key miss code");
    check(miss_long.error().message ==
              std::string{"missing key 'abcdefghijklmnopqrstuvwxyz!'"},
          "long key miss message");
  }

  const miss_state failed_empty = run_failed_miss([&] {
    return lookup_root.lookup().find_field(std::string_view{});
  });
  check(!failed_empty.has_value, "allocation failure empty key miss");
  check(failed_empty.code == error_code::missing_key,
        "allocation failure empty key code");
  check(failed_empty.offset == std::size_t{0},
        "allocation failure empty key offset");
  check(failed_empty.line == std::uint32_t{1},
        "allocation failure empty key line");
  check(failed_empty.column == std::uint32_t{1},
        "allocation failure empty key column");
  check(failed_empty.path_empty, "fallback miss has no path");

  const miss_state failed_one = run_failed_miss([&] {
    return lookup_root.lookup().find_field(std::string_view{"x"});
  });
  check(!failed_one.has_value, "allocation failure one-byte miss");
  check(failed_one.code == error_code::missing_key,
        "allocation failure one-byte key code");
  check(failed_one.offset == std::size_t{0},
        "allocation failure one-byte key offset");
  check(failed_one.line == std::uint32_t{1},
        "allocation failure one-byte key line");
  check(failed_one.column == std::uint32_t{1},
        "allocation failure one-byte key column");

  before = triggered_allocations;
  const miss_state failed_long = run_failed_miss([&] {
    return lookup_root.lookup().find_field(
        std::string_view{"abcdefghijklmnopqrstuvwxyz!"});
  });
  check(!failed_long.has_value, "allocation failure long miss");
  check(failed_long.code == error_code::missing_key,
        "allocation failure long key code");
  check(failed_long.offset == std::size_t{0},
        "allocation failure long key offset");
  check(failed_long.line == std::uint32_t{1},
        "allocation failure long key line");
  check(failed_long.column == std::uint32_t{1},
        "allocation failure long key column");
  check(failed_long.message == std::string{"missing key"},
        "fallback miss message");
  check(failed_long.path_empty, "fallback miss path empty");
  check(triggered_allocations == before + 1,
        "long key failure was not triggered");

  before = triggered_allocations;
  const miss_state failed_unordered = run_failed_miss([&] {
    return lookup_root.lookup().find_field_unordered(
        std::string_view{"abcdefghijklmnopqrstuvwxyz!"});
  });
  check(!failed_unordered.has_value, "allocation failure unordered miss");
  check(failed_unordered.code == error_code::missing_key,
        "allocation failure unordered key code");
  check(failed_unordered.message == std::string{"missing key"},
        "unordered fallback miss message");
  check(triggered_allocations == before + 1,
        "unordered long key failure was not triggered");

  const miss_state failed_literal = run_failed_miss([&] {
    return lookup_root.lookup().find_field("abcdefghijklmnopqrstuvwxyz!");
  });
  check(!failed_literal.has_value, "allocation failure literal miss");
  check(failed_literal.code == error_code::missing_key,
        "allocation failure literal key code");

  const miss_state failed_invalid_object = run_failed_miss([&] {
    return object_lookup{}.find_field("x");
  });
  check(!failed_invalid_object.has_value,
        "allocation failure invalid object lookup");
  check(failed_invalid_object.code == error_code::type_mismatch,
        "allocation failure invalid object code");

  return failures == 0 ? 0 : 1;
}
