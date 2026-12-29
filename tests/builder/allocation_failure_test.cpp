#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

import reflect;

namespace {

enum class hook_kind {
  none,
  bad_alloc,
  length_error,
  invalid_argument,
  invalid_argument_then_bad_alloc,
  unknown,
};

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

int fail_remaining_allocations = 0;
hook_kind hook_exception = hook_kind::none;
int triggered_allocations = 0;
bool fail_at_active = false;
std::size_t allocation_count = 0;
std::size_t fail_at_index = fail_none;

class fail_allocation_guard {
 public:
  explicit fail_allocation_guard(
      int count = 1, hook_kind kind = hook_kind::bad_alloc) noexcept
      : previous_count_(fail_remaining_allocations),
        previous_kind_(hook_exception) {
    fail_remaining_allocations = count;
    hook_exception = kind;
  }
  ~fail_allocation_guard() {
    fail_remaining_allocations = previous_count_;
    hook_exception = previous_kind_;
  }
  fail_allocation_guard(const fail_allocation_guard&) = delete;
  fail_allocation_guard& operator=(const fail_allocation_guard&) = delete;

 private:
  int previous_count_;
  hook_kind previous_kind_;
};

class fail_at_allocation_guard {
 public:
  explicit fail_at_allocation_guard(
      std::size_t index, hook_kind kind = hook_kind::bad_alloc) noexcept
      : previous_active_(fail_at_active),
        previous_index_(fail_at_index),
        previous_kind_(hook_exception) {
    allocation_count = 0;
    fail_at_index = index;
    hook_exception = kind;
    fail_at_active = true;
  }
  ~fail_at_allocation_guard() {
    fail_at_active = previous_active_;
    fail_at_index = previous_index_;
    hook_exception = previous_kind_;
  }
  fail_at_allocation_guard(const fail_at_allocation_guard&) = delete;
  fail_at_allocation_guard& operator=(const fail_at_allocation_guard&) =
      delete;

 private:
  bool previous_active_;
  std::size_t previous_index_;
  hook_kind previous_kind_;
};

struct invalid_argument_error : std::invalid_argument {
  invalid_argument_error() : std::invalid_argument("") {}
  const char* what() const noexcept override {
    return "invalid argument hook";
  }
};

struct length_error_error : std::length_error {
  length_error_error() : std::length_error("") {}
  const char* what() const noexcept override {
    return "length error hook";
  }
};

struct unknown_hook_error {
  int code = 7;
};

[[noreturn]] void throw_hook_exception(hook_kind kind) {
  switch (kind) {
    case hook_kind::invalid_argument:
      throw invalid_argument_error{};
    case hook_kind::invalid_argument_then_bad_alloc:
      if (triggered_allocations == 1) {
        throw invalid_argument_error{};
      }
      throw std::bad_alloc{};
    case hook_kind::length_error:
      throw length_error_error{};
    case hook_kind::unknown:
      throw unknown_hook_error{};
    case hook_kind::bad_alloc:
    case hook_kind::none:
    default:
      throw std::bad_alloc{};
  }
}

int failures = 0;

void check(bool condition, const char* label, const char* what) {
  if (!condition) {
    std::fprintf(stderr, "FAIL: %s: %s\n", label, what);
    ++failures;
  }
}

const char* mode_name(int mode) {
  switch (mode) {
    case 0:
      return "root";
    case 1:
      return "document";
    default:
      return "nested";
  }
}

void check_embedding_failure(const reflect::engine::document& doc, int mode,
                             hook_kind kind,
                             reflect::engine::error_code expected_code,
                             std::string_view expected_message,
                             int failure_count, const char* label) {
  reflect::json::builder b;
  if (mode == 2) {
    b.begin_array();
  }
  triggered_allocations = 0;
  bool threw = false;
  {
    fail_allocation_guard guard{failure_count, kind};
    try {
      if (mode == 0) {
        b.value(doc.root());
      } else if (mode == 1) {
        b.value(doc);
      } else {
        b.value(doc.root());
      }
    } catch (const std::exception&) {
      threw = true;
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "conversion failure escaped builder");
  check(triggered_allocations == failure_count, label,
        "expected allocation failure count");
  check(b.failed() && !b.ok(), label, "builder did not latch failure");
  check(!b.complete(), label, "failed builder reports complete");
  check(b.error().code == expected_code, label, "wrong error code");
  check(std::string_view{b.error().message} == expected_message, label,
        "wrong error message");
  check(b.error().offset == std::size_t{0}, label, "nonzero error offset");

  auto built = b.build();
  check(!built.has_value(), label, "failed builder build succeeded");
  if (!built) {
    check(built.error().code == expected_code, label,
          "sticky build code mismatch");
    check(std::string_view{built.error().message} == expected_message, label,
          "sticky build message mismatch");
  }
  auto text = b.str();
  check(!text.has_value(), label, "failed builder str succeeded");
  if (!text) {
    check(text.error().code == expected_code, label,
          "sticky str code mismatch");
    check(std::string_view{text.error().message} == expected_message, label,
          "sticky str message mismatch");
  }

  b.clear();
  check(b.ok() && !b.failed(), label, "clear did not recover builder");
  check(b.empty(), label, "clear did not empty builder");
  check(b.depth() == std::size_t{0}, label, "clear did not reset depth");
  check(b.error().message.empty(), label,
        "clear did not reset error message");
  b.value(doc);
  auto recovered = b.build();
  check(recovered.has_value(), label, "recovered build failed");
  if (recovered) {
    check(reflect::json::stringify(*recovered) == "[1,2,3,4]", label,
          "recovered document differs");
  }
}

template <class Value>
void check_slot_allocation_failure(const char* label, bool open_object,
                                   const Value& input,
                                   reflect::engine::error_code expected_code) {
  reflect::json::builder b;
  if (open_object) {
    b.begin_object();
  } else {
    b.integer(1);
  }
  triggered_allocations = 0;
  bool threw = false;
  {
    fail_allocation_guard guard{1, hook_kind::bad_alloc};
    try {
      b.value(input);
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "slot validation allocation failure escaped");
  check(triggered_allocations == 1, label,
        "slot validation failpoint was not triggered");
  check(b.failed() && !b.ok(), label,
        "slot validation failure did not latch");
  check(b.error().code == expected_code, label,
        "wrong slot validation error code");
  check(std::string_view{b.error().message} == "out of memory", label,
        "wrong slot validation fallback message");
  b.clear();
  check(b.ok() && b.empty(), label,
        "slot validation failure clear did not recover");
}

void prepare_embedding_builder(reflect::json::builder& b, int target) {
  if (target == 0) {
    b.begin_array();
    return;
  }
  b.begin_object();
  if (target == 2) {
    for (int index = 0; index < 8; ++index) {
      const std::string key = "k" + std::to_string(index);
      b.key(key).integer(index);
    }
  }
  b.key("embedded");
}

template <class Value>
std::string embedded_root_text(const Value& input) {
  reflect::json::builder b;
  b.value(input);
  auto built = b.build();
  if (!built) {
    return {};
  }
  return reflect::json::stringify(*built);
}

template <class Value>
std::size_t count_embedding_allocations(const char* label, int target,
                                        const Value& input) {
  reflect::json::builder b;
  prepare_embedding_builder(b, target);
  bool threw = false;
  {
    fail_at_allocation_guard guard{fail_none, hook_kind::none};
    try {
      b.value(input);
    } catch (...) {
      threw = true;
    }
  }
  check(!threw, label, "baseline embedding threw");
  check(!b.failed(), label, "baseline embedding failed");
  return allocation_count;
}

template <class Value>
void check_embedding_attach_failures(const char* label, int target,
                                     const Value& input,
                                     const std::string& expected_recovered) {
  const std::size_t count =
      count_embedding_allocations(label, target, input);
  check(count > 0U, label, "baseline embedding allocated nothing");
  for (std::size_t index = 0; index < count; ++index) {
    reflect::json::builder b;
    prepare_embedding_builder(b, target);
    triggered_allocations = 0;
    bool threw = false;
    {
      fail_at_allocation_guard guard{index, hook_kind::bad_alloc};
      try {
        b.value(input);
      } catch (...) {
        threw = true;
      }
    }
    const std::string case_label =
        std::string{label} + " index " + std::to_string(index);
    check(!threw, case_label.c_str(),
          "attach-time allocation failure escaped");
    check(triggered_allocations == 1, case_label.c_str(),
          "attach-time failpoint was not triggered");
    check(b.failed() && !b.ok(), case_label.c_str(),
          "attach-time failure did not latch");
    check(!b.complete(), case_label.c_str(),
          "failed attach reports complete");
    check(b.depth() == std::size_t{1}, case_label.c_str(),
          "failed attach changed depth");
    check(b.error().code == reflect::engine::error_code::custom,
          case_label.c_str(), "wrong attach error code");
    check(std::string_view{b.error().message} == "out of memory",
          case_label.c_str(), "wrong attach error message");
    check(b.error().offset == std::size_t{0}, case_label.c_str(),
          "nonzero attach error offset");

    auto built = b.build();
    check(!built.has_value(), case_label.c_str(),
          "failed attach build succeeded");
    if (!built) {
      check(built.error().code == reflect::engine::error_code::custom,
            case_label.c_str(), "sticky attach build code mismatch");
      check(std::string_view{built.error().message} == "out of memory",
            case_label.c_str(), "sticky attach build message mismatch");
    }
    auto text = b.str();
    check(!text.has_value(), case_label.c_str(),
          "failed attach str succeeded");
    if (!text) {
      check(text.error().code == reflect::engine::error_code::custom,
            case_label.c_str(), "sticky attach str code mismatch");
      check(std::string_view{text.error().message} == "out of memory",
            case_label.c_str(), "sticky attach str message mismatch");
    }

    b.clear();
    check(b.ok() && !b.failed(), case_label.c_str(),
          "clear did not recover failed attach");
    check(b.empty(), case_label.c_str(),
          "clear did not empty failed attach builder");
    check(b.depth() == std::size_t{0}, case_label.c_str(),
          "clear did not reset failed attach depth");
    check(b.error().message.empty(), case_label.c_str(),
          "clear did not reset failed attach error");
    b.value(input);
    auto recovered = b.build();
    check(recovered.has_value(), case_label.c_str(),
          "recovered attach build failed");
    if (recovered) {
      check(reflect::json::stringify(*recovered) == expected_recovered,
            case_label.c_str(), "recovered attach document differs");
    }
  }
}

}  // namespace

[[gnu::noinline]] void* operator new(std::size_t size) {
  if (fail_at_active) {
    const std::size_t index = allocation_count++;
    if (index == fail_at_index) {
      ++triggered_allocations;
      throw_hook_exception(hook_exception);
    }
  } else if (fail_remaining_allocations > 0) {
    --fail_remaining_allocations;
    ++triggered_allocations;
    throw_hook_exception(hook_exception);
  }
  void* const pointer = std::malloc(size == 0U ? 1U : size);
  if (pointer == nullptr) {
    throw std::bad_alloc{};
  }
  return pointer;
}

[[gnu::noinline]] void* operator new[](std::size_t size) {
  return ::operator new(size);
}

[[gnu::noinline]] void* operator new(std::size_t size,
                                     const std::nothrow_t&) noexcept {
  try {
    return ::operator new(size);
  } catch (...) {
    return nullptr;
  }
}

[[gnu::noinline]] void* operator new[](std::size_t size,
                                       const std::nothrow_t&) noexcept {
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
  auto parsed = reflect::json::parse(std::string_view{"[1,2,3,4]"});
  if (!parsed) {
    std::fputs("setup parse failed\n", stderr);
    return 1;
  }

  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " bad_alloc";
    check_embedding_failure(
        *parsed, mode, hook_kind::bad_alloc,
        reflect::engine::error_code::custom, std::string_view{"out of memory"},
        1, label.c_str());
  }
  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " length_error";
    check_embedding_failure(
        *parsed, mode, hook_kind::length_error,
        reflect::engine::error_code::custom,
        std::string_view{"storage limit exceeded"}, 1, label.c_str());
  }
  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " invalid_argument";
    check_embedding_failure(
        *parsed, mode, hook_kind::invalid_argument,
        reflect::engine::error_code::type_mismatch,
        std::string_view{"value conversion failed: invalid argument hook"},
        1, label.c_str());
  }
  for (int mode = 0; mode < 3; ++mode) {
    std::string label = std::string{mode_name(mode)};
    label += " unknown";
    check_embedding_failure(
        *parsed, mode, hook_kind::unknown,
        reflect::engine::error_code::custom,
        std::string_view{
            "value conversion failed with an unknown exception"},
        1, label.c_str());
  }

  check_embedding_failure(
      *parsed, 0, hook_kind::bad_alloc,
      reflect::engine::error_code::custom, std::string_view{"out of memory"}, 1,
      "root bad_alloc conversion message");

  // Formatting the conversion failure message itself must fall back to the
  // stable allocation-free out-of-memory message (#365).
  check_embedding_failure(
      *parsed, 0, hook_kind::invalid_argument_then_bad_alloc,
      reflect::engine::error_code::type_mismatch,
      std::string_view{"out of memory"}, 2,
      "invalid_argument formatting fallback");

  // Successful embedded document staging remains unaffected.
  {
    reflect::json::builder document_ok;
    document_ok.value(*parsed);
    auto embedded = document_ok.build();
    check(embedded.has_value(), "document embedding success",
          "document embedding build failed");
    if (embedded) {
      check(reflect::json::stringify(*embedded) == "[1,2,3,4]",
            "document embedding success", "embedded document differs");
    }
  }

  check_slot_allocation_failure(
      "root duplicate slot", false, *parsed,
      reflect::engine::error_code::trailing_data);
  check_slot_allocation_failure(
      "object missing key slot", true, *parsed,
      reflect::engine::error_code::syntax);

  auto object_doc = reflect::json::parse(R"({"a":1,"b":2})");
  check(object_doc.has_value(), "object document setup", "parse failed");
  if (!object_doc) {
    return 1;
  }
  const reflect::engine::document empty_doc{};
  const std::string object_text = embedded_root_text(*object_doc);
  const std::string empty_text = embedded_root_text(empty_doc);
  check(!object_text.empty(), "object document setup",
        "baseline text empty");
  check(!empty_text.empty(), "empty document setup",
        "baseline text empty");
  check_embedding_attach_failures(
      "object document into open array", 0, *object_doc, object_text);
  check_embedding_attach_failures(
      "object document into open object", 1, *object_doc, object_text);
  check_embedding_attach_failures(
      "object document into hash-indexed object", 2, *object_doc,
      object_text);
  check_embedding_attach_failures(
      "empty document into open array", 0, empty_doc, empty_text);
  check_embedding_attach_failures(
      "empty document into open object", 1, empty_doc, empty_text);
  check_embedding_attach_failures(
      "empty document into hash-indexed object", 2, empty_doc, empty_text);

  if (failures != 0) {
    std::fprintf(stderr, "%d builder allocation check(s) failed\n",
                 failures);
    return 1;
  }
  std::printf("builder allocation checks passed\n");
  return 0;
}

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif
