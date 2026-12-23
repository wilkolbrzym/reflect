module;

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <exception>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

module reflect.test.harness;

namespace reflect::test {

namespace {

struct test_entry {
  std::string name;
  test_function function;
};

std::vector<test_entry>& registry() {
  static std::vector<test_entry> entries;
  return entries;
}

struct options {
  bool list = false;
  bool verbose = false;
  std::vector<std::string> run_names;
  std::vector<std::string> filters;
};

void print_usage() {
  std::fputs(
      "usage: reflect_tests [--list] [--verbose] [--run <name>]... "
      "[--filter <substring>]...\n",
      stdout);
}

bool parse_options(int argc, char** argv, options& parsed) {
  for (int index = 1; index < argc; ++index) {
    const std::string_view argument{argv[index]};
    if (argument == "--list") {
      parsed.list = true;
    } else if (argument == "--verbose" || argument == "-v") {
      parsed.verbose = true;
    } else if (argument == "--help" || argument == "-h") {
      print_usage();
      std::exit(0);
    } else if (argument == "--run") {
      if (index + 1 >= argc) {
        std::fputs("missing value for --run\n", stderr);
        return false;
      }
      ++index;
      parsed.run_names.emplace_back(argv[index]);
    } else if (argument == "--filter") {
      if (index + 1 >= argc) {
        std::fputs("missing value for --filter\n", stderr);
        return false;
      }
      ++index;
      parsed.filters.emplace_back(argv[index]);
    } else {
      std::fprintf(stderr, "unknown argument: %s\n", argv[index]);
      return false;
    }
  }
  return true;
}

bool matches_filters(std::string_view name,
                     const std::vector<std::string>& filters) {
  if (filters.empty()) {
    return true;
  }
  for (const auto& filter : filters) {
    if (name.find(filter) != std::string_view::npos) {
      return true;
    }
  }
  return false;
}

bool selected_by_run_names(std::string_view name,
                           const std::vector<std::string>& run_names) {
  if (run_names.empty()) {
    return true;
  }
  for (const auto& run_name : run_names) {
    if (name == run_name) {
      return true;
    }
  }
  return false;
}

void print_failure(std::string_view name, const std::string& detail) {
  std::fprintf(stderr, "[FAIL] %.*s\n  %s\n", static_cast<int>(name.size()),
               name.data(), detail.c_str());
}

}  // namespace

void register_test(std::string_view name, test_function function) {
  registry().push_back(test_entry{std::string{name}, function});
}

registrar::registrar(std::string_view name, test_function function) {
  register_test(name, function);
}

int run_tests(int argc, char** argv) {
  options parsed;
  if (!parse_options(argc, argv, parsed)) {
    print_usage();
    return 2;
  }

  if (parsed.list) {
    for (const auto& entry : registry()) {
      std::fputs(entry.name.c_str(), stdout);
      std::fputc('\n', stdout);
    }
    return 0;
  }

  std::size_t selected = 0;
  std::size_t passed = 0;
  std::size_t failed = 0;
  const auto start = std::chrono::steady_clock::now();

  for (const auto& entry : registry()) {
    if (!selected_by_run_names(entry.name, parsed.run_names) ||
        !matches_filters(entry.name, parsed.filters)) {
      continue;
    }
    ++selected;
    try {
      entry.function();
      ++passed;
      if (parsed.verbose) {
        std::printf("[PASS] %s\n", entry.name.c_str());
      }
    } catch (const failure& error) {
      ++failed;
      print_failure(entry.name, error.what());
    } catch (const std::exception& error) {
      ++failed;
      print_failure(entry.name,
                    std::string("unexpected std::exception: ") + error.what());
    } catch (...) {
      ++failed;
      print_failure(entry.name, "unexpected unknown exception");
    }
  }

  const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(
                           std::chrono::steady_clock::now() - start)
                           .count();
  const double elapsed_ms =
      static_cast<double>(elapsed) / 1000.0;

  if (selected == 0) {
    std::fputs("no tests matched the requested selection\n", stderr);
    return 2;
  }

  std::printf(
      "reflect_tests: %zu passed, %zu failed, %zu selected in %.3f ms\n",
      passed, failed, selected, elapsed_ms);
  return failed == 0 ? 0 : 1;
}

}  // namespace reflect::test
