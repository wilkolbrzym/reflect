#include <array>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string>
#include <string_view>
#include <utility>

import reflect;

namespace {

int failures = 0;

void check(bool condition, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  }
}

void check_at(bool condition, const char* what, std::size_t index,
              bool fail_from) {
  if (!condition) {
    std::fprintf(stderr,
                 "FAIL: %s (allocation index %zu, fail_from=%d)\n", what,
                 index, fail_from ? 1 : 0);
    ++failures;
  }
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

namespace {

using reflect::engine::error_code;
using reflect::json::ondemand::document;
using reflect::json::ondemand::member_view;
using reflect::json::ondemand::owning_document;
using reflect::json::ondemand::value;

bool parse_document(std::string_view input, document& out) {
  auto parsed = reflect::json::ondemand::parse(input);
  if (!parsed) {
    return false;
  }
  out = std::move(*parsed);
  return true;
}

template <class Operation>
std::size_t count_allocations(std::string_view input,
                              Operation&& operation, const char* what) {
  document doc;
  if (!parse_document(input, doc)) {
    check(false, what);
    return 0;
  }
  reset_window();
  armed = true;
  count_only = true;
  bool ok = false;
  bool threw = false;
  try {
    ok = operation(doc);
  } catch (...) {
    threw = true;
  }
  armed = false;
  count_only = false;
  if (threw || !ok || allocation_calls == 0) {
    check(false, what);
    return 0;
  }
  return allocation_calls;
}

template <class Operation>
void expect_bad_alloc_propagation(std::string_view input,
                                  std::size_t count,
                                  Operation&& operation, const char* what) {
  for (std::size_t index = 0; index < count; ++index) {
    document doc;
    if (!parse_document(input, doc)) {
      check(false, what);
      return;
    }
    reset_window();
    armed = true;
    fail_at = index;
    bool threw_bad_alloc = false;
    bool threw_other = false;
    bool succeeded = false;
    try {
      succeeded = operation(doc);
    } catch (const std::bad_alloc&) {
      threw_bad_alloc = true;
    } catch (...) {
      threw_other = true;
    }
    armed = false;
    check_at(threw_bad_alloc && !threw_other && !succeeded, what, index,
             false);
    bool retry_ok = false;
    bool retry_threw = false;
    try {
      retry_ok = operation(doc);
    } catch (...) {
      retry_threw = true;
    }
    check_at(retry_ok && !retry_threw, what, index, false);
  }
}

template <class Operation>
void expect_noexcept_empty_fallback(std::string_view input,
                                    std::string_view expected,
                                    Operation&& operation,
                                    const char* what) {
  document baseline_doc;
  if (!parse_document(input, baseline_doc)) {
    check(false, what);
    return;
  }
  reset_window();
  armed = true;
  count_only = true;
  std::string_view baseline_value;
  bool baseline_threw = false;
  try {
    baseline_value = operation(baseline_doc);
  } catch (...) {
    baseline_threw = true;
  }
  armed = false;
  count_only = false;
  if (baseline_threw || baseline_value != expected || allocation_calls == 0) {
    check(false, what);
    return;
  }
  const std::size_t count = allocation_calls;
  for (std::size_t index = 0; index < count; ++index) {
    document doc;
    if (!parse_document(input, doc)) {
      check(false, what);
      return;
    }
    reset_window();
    armed = true;
    fail_at = index;
    std::string_view got;
    bool threw = false;
    try {
      got = operation(doc);
    } catch (...) {
      threw = true;
    }
    armed = false;
    check_at(!threw && got.empty(), what, index, false);
    std::string_view retried;
    bool retry_threw = false;
    try {
      retried = operation(doc);
    } catch (...) {
      retry_threw = true;
    }
    check_at(!retry_threw && retried == expected, what, index, false);
  }
}

void check_root_string_paths() {
  struct string_case {
    const char* name;
    std::string_view input;
    std::string_view expected;
  };
  const string_case cases[] = {
      {"short escaped root string", R"("a\nb")", "a\nb"},
      {"long escaped root string",
       R"("top\nsecret-long-string-0123456789abcdef")",
       "top\nsecret-long-string-0123456789abcdef"},
  };
  for (const string_case& item : cases) {
    const std::string_view input = item.input;
    const std::string_view expected = item.expected;
    std::size_t count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().get_string();
          return result.has_value() && *result == expected;
        },
        "baseline value::get_string escaped");
    expect_bad_alloc_propagation(
        input, count,
        [&](document& doc) {
          auto result = doc.root().get_string();
          return result.has_value() && *result == expected;
        },
        "value::get_string propagates bad_alloc");

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.get_string();
          return result.has_value() && *result == expected;
        },
        "baseline document::get_string escaped");
    expect_bad_alloc_propagation(
        input, count,
        [&](document& doc) {
          auto result = doc.get_string();
          return result.has_value() && *result == expected;
        },
        "document::get_string propagates bad_alloc");

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().get<std::string>();
          return result.has_value() && *result == expected;
        },
        "baseline get<std::string> escaped");
    expect_bad_alloc_propagation(
        input, count,
        [&](document& doc) {
          auto result = doc.root().get<std::string>();
          return result.has_value() && *result == expected;
        },
        "get<std::string> propagates bad_alloc");

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().get<std::string_view>();
          return result.has_value() && *result == expected;
        },
        "baseline get<std::string_view> escaped");
    expect_bad_alloc_propagation(
        input, count,
        [&](document& doc) {
          auto result = doc.root().get<std::string_view>();
          return result.has_value() && *result == expected;
        },
        "get<std::string_view> propagates bad_alloc");

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.get<std::string>();
          return result.has_value() && *result == expected;
        },
        "baseline document::get<std::string> escaped");
    expect_bad_alloc_propagation(
        input, count,
        [&](document& doc) {
          auto result = doc.get<std::string>();
          return result.has_value() && *result == expected;
        },
        "document::get<std::string> propagates bad_alloc");

    auto owned_baseline =
        reflect::json::ondemand::parse_owning(std::string{item.input});
    check(owned_baseline.has_value(), "owning baseline parse");
    reset_window();
    armed = true;
    count_only = true;
    std::string_view owned_text;
    bool owned_threw = false;
    if (owned_baseline) {
      try {
        auto result = owned_baseline->get_string();
        owned_text = result.has_value() ? *result : std::string_view{};
        owned_threw = !result.has_value();
      } catch (...) {
        owned_threw = true;
      }
    }
    armed = false;
    count_only = false;
    check(!owned_threw && owned_text == expected,
          "baseline owning_document::get_string escaped");
    const std::size_t owned_count = allocation_calls;
    for (std::size_t index = 0; index < owned_count; ++index) {
      auto owned =
          reflect::json::ondemand::parse_owning(std::string{item.input});
      if (!owned) {
        check(false, "owning parse retry");
        return;
      }
      reset_window();
      armed = true;
      fail_at = index;
      bool bad = false;
      bool other = false;
      bool succeeded = false;
      try {
        auto result = owned->get_string();
        succeeded = result.has_value() && *result == expected;
      } catch (const std::bad_alloc&) {
        bad = true;
      } catch (...) {
        other = true;
      }
      armed = false;
      check_at(bad && !other && !succeeded,
               "owning_document::get_string propagates bad_alloc", index,
               false);
    }
  }
}

void check_noexcept_string_paths() {
  struct string_case {
    const char* name;
    std::string_view input;
    std::string_view expected;
  };
  const string_case root_cases[] = {
      {"short escaped root string", R"("a\nb")", "a\nb"},
      {"long escaped root string",
       R"("top\nsecret-long-string-0123456789abcdef")",
       "top\nsecret-long-string-0123456789abcdef"},
  };
  for (const string_case& item : root_cases) {
    expect_noexcept_empty_fallback(
        item.input, item.expected,
        [](document& doc) { return doc.root().as_string(); },
        "as_string allocation fallback keeps noexcept");
    expect_noexcept_empty_fallback(
        item.input, item.expected,
        [](document& doc) {
          auto handle = doc.root().get_raw_json_string();
          return handle ? handle->value() : std::string_view{};
        },
        "raw_json_string::value allocation fallback keeps noexcept");
  }

  const string_case key_cases[] = {
      {"short escaped key", R"({"a\nb":42})", "a\nb"},
      {"long escaped key", R"({"long\u0041key0123456789abcdef":42})",
       "longAkey0123456789abcdef"},
  };
  for (const string_case& item : key_cases) {
    expect_noexcept_empty_fallback(
        item.input, item.expected,
        [](document& doc) { return doc.root().key_at(0); },
        "key_at allocation fallback keeps noexcept");

    document baseline_doc;
    check(parse_document(item.input, baseline_doc), "iteration baseline parse");
    reset_window();
    armed = true;
    count_only = true;
    bool baseline_ok = false;
    bool baseline_threw = false;
    try {
      auto view = baseline_doc.root().members();
      auto it = view.begin();
      member_view member = *it;
      baseline_ok = member.key == item.expected && member.value.valid() &&
                    member.value.as_int64() == 42;
    } catch (...) {
      baseline_threw = true;
    }
    armed = false;
    count_only = false;
    check(!baseline_threw && baseline_ok, "baseline member iteration");
    const std::size_t count = allocation_calls;
    for (std::size_t index = 0; index < count; ++index) {
      document doc;
      if (!parse_document(item.input, doc)) {
        check(false, "iteration parse");
        return;
      }
      auto view = doc.root().members();
      auto it = view.begin();
      reset_window();
      armed = true;
      fail_at = index;
      member_view member;
      bool threw = false;
      try {
        member = *it;
      } catch (...) {
        threw = true;
      }
      armed = false;
      check_at(!threw && member.key.empty() && !member.value.valid(),
               "member iteration allocation fallback keeps noexcept", index,
               false);
      auto retry_view = doc.root().members();
      auto retry_it = retry_view.begin();
      member_view retried = *retry_it;
      check_at(retried.key == item.expected && retried.value.valid() &&
                   retried.value.as_int64() == 42,
               "member iteration retry succeeds", index, false);
    }
  }
}

void check_decode_cache_growth() {
  std::string input = "[";
  std::array<std::string, 10> expected;
  for (std::size_t i = 0; i < expected.size(); ++i) {
    if (i != 0) {
      input.push_back(',');
    }
    const std::string prefix = "item-" + std::to_string(i) +
                               "-escaped\\nvalue-0123456789";
    input.push_back('"');
    input += prefix;
    input.push_back('"');
    expected[i] = "item-" + std::to_string(i) +
                  "-escaped\nvalue-0123456789";
  }
  input.push_back(']');

  const auto operation = [&](document& doc) {
    std::size_t index = 0;
    for (value item : doc.root().elements()) {
      if (index >= expected.size()) {
        return false;
      }
      auto result = item.get_string();
      if (!result || *result != expected[index]) {
        return false;
      }
      ++index;
    }
    return index == expected.size();
  };

  const std::size_t count = count_allocations(
      input, operation, "baseline decoded cache growth");
  check(count > 8, "decoded cache growth exercises multiple allocations");
  for (std::size_t fail_index = 0; fail_index < count; ++fail_index) {
    document doc;
    if (!parse_document(input, doc)) {
      check(false, "decoded cache growth parse");
      return;
    }
    reset_window();
    armed = true;
    fail_at = fail_index;
    bool threw_bad_alloc = false;
    bool threw_other = false;
    bool succeeded = false;
    try {
      succeeded = operation(doc);
    } catch (const std::bad_alloc&) {
      threw_bad_alloc = true;
    } catch (...) {
      threw_other = true;
    }
    armed = false;
    check_at(threw_bad_alloc && !threw_other && !succeeded,
             "decoded cache growth propagates bad_alloc", fail_index, false);
    bool retried = false;
    bool retry_threw = false;
    try {
      retried = operation(doc);
    } catch (...) {
      retry_threw = true;
    }
    check_at(retried && !retry_threw,
             "decoded cache growth retry succeeds", fail_index, false);
  }
}

void check_lookup_paths() {
  struct lookup_case {
    const char* name;
    std::string_view input;
    std::string_view key;
    std::int64_t expected;
  };
  const lookup_case cases[] = {
      {"short escaped key", R"({"a\nb":42})", "a\nb", 42},
      {"long escaped key", R"({"long\u0041key0123456789abcdef":42})",
       "longAkey0123456789abcdef", 42},
      {"wide escaped key",
       R"({"k0":0,"k1":1,"k2":2,"k3":3,"k4":4,"k5":5,"k6":6,"k7":7,"long\u0041key0123456789abcdef":42})",
       "longAkey0123456789abcdef", 42},
  };
  for (const lookup_case& item : cases) {
    const std::string_view input = item.input;
    const std::string_view actual_key = item.key;
    const std::int64_t actual_value = item.expected;

    std::size_t count = count_allocations(
        input,
        [&](document& doc) {
          return !doc.root()[std::string_view{}].valid();
        },
        "baseline empty-key operator[]");
    for (std::size_t index = 0; index < count; ++index) {
      document doc;
      if (!parse_document(input, doc)) {
        check(false, "lookup parse");
        return;
      }
      reset_window();
      armed = true;
      fail_at = index;
      bool valid = false;
      bool threw = false;
      try {
        value matched = doc.root()[std::string_view{}];
        valid = matched.valid();
      } catch (...) {
        threw = true;
      }
      armed = false;
      check_at(!threw && !valid,
               "empty-key operator[] never matches escaped key", index,
               false);
      value actual = doc.root()[actual_key];
      check_at(actual.valid() && actual.as_int64() == actual_value,
               "operator[] retry finds escaped key", index, false);
    }

    count = count_allocations(
        input,
        [&](document& doc) {
          return !doc.root().contains(std::string_view{});
        },
        "baseline empty-key contains");
    for (std::size_t index = 0; index < count; ++index) {
      document doc;
      if (!parse_document(input, doc)) {
        check(false, "lookup parse");
        return;
      }
      reset_window();
      armed = true;
      fail_at = index;
      bool contained = true;
      bool threw = false;
      try {
        contained = doc.root().contains(std::string_view{});
      } catch (...) {
        threw = true;
      }
      armed = false;
      check_at(!threw && !contained,
               "empty-key contains never matches escaped key", index, false);
      check_at(doc.root().contains(actual_key),
               "contains retry finds escaped key", index, false);
    }

    count = count_allocations(
        input,
        [&](document& doc) {
          return !doc.root().find_field(std::string_view{}).has_value();
        },
        "baseline empty-key find_field");
    for (std::size_t index = 0; index < count; ++index) {
      document doc;
      if (!parse_document(input, doc)) {
        check(false, "lookup parse");
        return;
      }
      reset_window();
      armed = true;
      fail_at = index;
      bool found = true;
      bool threw = false;
      try {
        found =
            doc.root().find_field(std::string_view{}).has_value();
      } catch (...) {
        threw = true;
      }
      armed = false;
      check_at(!threw && !found,
               "empty-key find_field never matches escaped key", index,
               false);
      auto actual = doc.root().find_field(actual_key);
      check_at(actual.has_value() &&
                   actual->as_int64() == actual_value,
               "find_field retry finds escaped key", index, false);
    }

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().lookup().find_field(std::string_view{});
          return !result &&
                 result.error().code == error_code::missing_key;
        },
        "baseline empty-key object_lookup");
    for (const bool fail_from : {false, true}) {
      for (std::size_t index = 0; index < count; ++index) {
        document doc;
        if (!parse_document(input, doc)) {
          check(false, "lookup parse");
          return;
        }
        reset_window();
        armed = true;
        fail_at = index;
        fail_from_index = fail_from;
        bool found = true;
        bool threw = false;
        error_code code = error_code::syntax;
        try {
          auto result =
              doc.root().lookup().find_field(std::string_view{});
          found = result.has_value();
          if (!found) {
            code = result.error().code;
          }
        } catch (...) {
          threw = true;
        }
        armed = false;
        check_at(!threw && !found && code == error_code::missing_key,
                 "empty-key object_lookup never matches escaped key", index,
                 fail_from);
        auto actual = doc.root().lookup().find_field(actual_key);
        check_at(actual.has_value() &&
                     actual->as_int64() == actual_value,
                 "object_lookup retry finds escaped key", index, fail_from);
      }
    }

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().get<std::int64_t>(std::string_view{});
          return !result && result.error().code == error_code::missing_key;
        },
        "baseline empty-key typed get");
    for (const bool fail_from : {false, true}) {
      for (std::size_t index = 0; index < count; ++index) {
        document doc;
        if (!parse_document(input, doc)) {
          check(false, "lookup parse");
          return;
        }
        reset_window();
        armed = true;
        fail_at = index;
        fail_from_index = fail_from;
        bool success = true;
        bool unexpected = false;
        try {
          auto result =
              doc.root().get<std::int64_t>(std::string_view{});
          success = result.has_value();
          if (!success) {
            unexpected = result.error().code != error_code::missing_key;
          }
        } catch (const std::bad_alloc&) {
        } catch (...) {
          unexpected = true;
        }
        armed = false;
        check_at(!unexpected && !success,
                 "empty-key typed get never succeeds", index, fail_from);
        auto actual = doc.root().get<std::int64_t>(actual_key);
        check_at(actual.has_value() && *actual == actual_value,
                 "typed get retry finds escaped key", index, fail_from);
      }
    }

    count = count_allocations(
        input,
        [&](document& doc) {
          auto result = doc.root().at("/");
          return !result.valid();
        },
        "baseline empty-key pointer at");
    for (const bool fail_from : {false, true}) {
      for (std::size_t index = 0; index < count; ++index) {
        document doc;
        if (!parse_document(input, doc)) {
          check(false, "lookup parse");
          return;
        }
        reset_window();
        armed = true;
        fail_at = index;
        fail_from_index = fail_from;
        bool valid = true;
        bool threw = false;
        try {
          valid = doc.root().at("/").valid();
        } catch (...) {
          threw = true;
        }
        armed = false;
        check_at(!threw && !valid,
                 "empty-key pointer at never matches escaped key", index,
                 fail_from);
        auto actual = doc.root().at(
            "/" + std::string{actual_key});
        check_at(actual.valid() && actual.as_int64() == actual_value,
                 "pointer at retry finds escaped key", index, fail_from);
      }
    }
  }
}

}  // namespace

int main() {
  check_root_string_paths();
  check_noexcept_string_paths();
  check_decode_cache_growth();
  check_lookup_paths();
  if (failures != 0) {
    std::fprintf(stderr, "%d on-demand allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("on-demand allocation checks passed\n");
  return 0;
}
