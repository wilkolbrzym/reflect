#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <new>
#include <string_view>
#include <sys/wait.h>
#include <unistd.h>

import reflect;

namespace {

constexpr std::size_t fail_none = static_cast<std::size_t>(-1);

std::size_t allocation_calls = 0;
std::size_t fail_at = fail_none;
int allocation_mode = 0;  // 0 = off, 1 = count, 2 = fail one allocation

enum class operation : int {
  json_parse,
  parser_parse,
  parser_parse_borrowed,
  dom_parse,
  dom_parse_borrowed,
  dom_validate,
  parser_parse_into,
  dom_parse_into,
};

struct operation_name {
  operation kind;
  const char* name;
};

int execute_case(operation kind, std::string_view input, int mode,
                 std::size_t fail_index) {
  reflect::json::dom::padded_string padded{input};
  reflect::engine::document slot;
  reflect::json::dom::parser dom_parser;
  allocation_calls = 0;
  fail_at = fail_index;
  allocation_mode = mode;
  bool bad_alloc = false;
  bool other_exception = false;
  bool bad_result = false;
  try {
    switch (kind) {
      case operation::json_parse: {
        auto result = reflect::json::parse(input);
        bad_result = !result.has_value();
        break;
      }
      case operation::parser_parse: {
        auto result = reflect::json::parser::parse(input);
        bad_result = !result.has_value();
        break;
      }
      case operation::parser_parse_borrowed: {
        auto result = reflect::json::parser::parse_borrowed(input);
        bad_result = !result.has_value();
        break;
      }
      case operation::dom_parse: {
        auto result = dom_parser.parse(input);
        bad_result = !result.has_value();
        break;
      }
      case operation::dom_parse_borrowed: {
        auto result = dom_parser.parse_borrowed(
            reflect::json::dom::padded_string_view{padded});
        bad_result = !result.has_value();
        break;
      }
      case operation::dom_validate: {
        auto result = dom_parser.validate_dom(input);
        bad_result = !result.has_value();
        break;
      }
      case operation::parser_parse_into: {
        auto result = reflect::json::parser::parse_into(slot, input);
        bad_result = !result.has_value();
        break;
      }
      case operation::dom_parse_into: {
        auto result = dom_parser.parse_into(slot, input);
        bad_result = !result.has_value();
        break;
      }
    }
  } catch (const std::bad_alloc&) {
    bad_alloc = true;
  } catch (...) {
    other_exception = true;
  }
  allocation_mode = 0;
  if (mode == 1) {
    if (bad_alloc || other_exception || bad_result ||
        allocation_calls >= 200) {
      return 200;
    }
    return static_cast<int>(allocation_calls);
  }
  if (bad_alloc && !other_exception && !bad_result) {
    return 0;
  }
  if (other_exception) {
    return 2;
  }
  if (bad_result) {
    return 4;
  }
  return 3;
}

int run_child(operation kind, std::string_view input, int mode,
              std::size_t fail_index) {
  const pid_t pid = fork();
  if (pid < 0) {
    return -1;
  }
  if (pid == 0) {
    const int code = execute_case(kind, input, mode, fail_index);
    _exit(code & 0xFF);
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      return -1;
    }
  }
  if (!WIFEXITED(status)) {
    return -2;
  }
  return WEXITSTATUS(status);
}

}  // namespace

extern "C" {

void* __real_malloc(std::size_t size);

void* __wrap_malloc(std::size_t size) {
  if (allocation_mode != 0) {
    const std::size_t index = allocation_calls++;
    if (allocation_mode == 2 && index == fail_at) {
      return nullptr;
    }
  }
  return __real_malloc(size);
}

}  // extern "C"

int main() {
  int failures = 0;
  auto report = [&](const char* what) {
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
  };

  {
    auto parsed = reflect::json::parse(std::string_view{"\"abc\""});
    if (!parsed || parsed->root().as_string() != "abc") {
      report("normal scalar string parse");
    }
    auto borrowed = reflect::json::parser::parse_borrowed(
        std::string_view{"\"abc\""});
    if (!borrowed || borrowed->root().as_string() != "abc") {
      report("normal borrowed scalar string parse");
    }
    auto number = reflect::json::parse(std::string_view{"1.5"});
    if (!number || !number->root().is_double() ||
        number->root().as_double() != 1.5) {
      report("normal scalar float parse");
    }
    auto array = reflect::json::parse(std::string_view{"[1.5,2.5]"});
    if (!array || array->root().size() != std::size_t{2}) {
      report("normal array parse");
    }
  }

  // Warm the document pool once and keep the document alive so the pool cache
  // does not satisfy the allocations exercised below.
  auto warm = reflect::json::parse(std::string_view{"[1.5,2.5]"});
  if (!warm) {
    report("pool warm parse");
    return 1;
  }

  constexpr std::string_view inputs[] = {
      "\"abc\"", "1.5", "[1.5,2.5]",
      R"({"a":1,"b":{"c":2},"d":3})",
      R"({"k0":0,"k1":1,"k2":2,"k3":3,"k4":4,"k5":5,"k6":6,"k7":7,"k8":8,"k9":9,"k10":10,"k11":11,"k12":12,"k13":13,"k14":14,"k15":15,"k16":16,"k17":17,"nested":{"leaf":true},"tail":19})"};
  constexpr operation_name operations[] = {
      {operation::json_parse, "json::parse"},
      {operation::parser_parse, "parser::parse"},
      {operation::parser_parse_borrowed, "parser::parse_borrowed"},
      {operation::dom_parse, "dom::parser::parse"},
      {operation::dom_parse_borrowed, "dom::parser::parse_borrowed"},
      {operation::dom_validate, "dom::parser::validate_dom"},
      {operation::parser_parse_into, "parser::parse_into"},
      {operation::dom_parse_into, "dom::parser::parse_into"},
  };

  for (const operation_name& entry : operations) {
    for (const std::string_view input : inputs) {
      const int counted = run_child(entry.kind, input, 1, 0);
      if (counted < 0 || counted >= 200) {
        std::fprintf(stderr, "FAIL: count %s %.*s status=%d\n", entry.name,
                     static_cast<int>(input.size()), input.data(), counted);
        ++failures;
        continue;
      }
      for (int index = 0; index < counted; ++index) {
        const int status =
            run_child(entry.kind, input, 2, static_cast<std::size_t>(index));
        if (status != 0) {
          std::fprintf(stderr,
                       "FAIL: %s %.*s allocation index %d status=%d\n",
                       entry.name, static_cast<int>(input.size()), input.data(),
                       index, status);
          ++failures;
        }
      }
    }
  }

  if (failures != 0) {
    std::fprintf(stderr, "%d scalar allocation check(s) failed\n", failures);
    return 1;
  }
  std::printf("scalar allocation checks passed\n");
  return 0;
}
