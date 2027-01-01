#include <algorithm>
#include <cctype>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <vector>

import reflect.test.harness;

using reflect::test::check;
using reflect::test::fail;
using reflect::test::registrar;

namespace {

namespace fs = std::filesystem;

const fs::path source_root{REFLECT_SOURCE_DIR};

std::string read_file(const fs::path& path) {
  std::ifstream input(path, std::ios::binary);
  if (!input) {
    return {};
  }
  std::string text;
  char character = '\0';
  while (input.get(character)) {
    text.push_back(character);
  }
  return text;
}

bool contains(std::string_view haystack, std::string_view needle) {
  return haystack.find(needle) != std::string_view::npos;
}

std::string lower_ascii(std::string text) {
  for (char& character : text) {
    character = static_cast<char>(
        std::tolower(static_cast<unsigned char>(character)));
  }
  return text;
}

std::string code_only(std::string_view text) {
  std::string out;
  out.reserve(text.size());
  std::size_t start = 0;
  while (start <= text.size()) {
    const std::size_t end = text.find('\n', start);
    const std::string_view line{
        text.data() + start,
        (end == std::string_view::npos ? text.size() : end) - start};
    std::size_t first = 0;
    while (first < line.size() &&
           std::isspace(static_cast<unsigned char>(line[first])) != 0) {
      ++first;
    }
    const std::string_view trimmed = line.substr(first);
    if (!trimmed.starts_with("//")) {
      const std::size_t comment = trimmed.find("//");
      out.append(trimmed.substr(0, comment));
      out.push_back('\n');
    }
    if (end == std::string_view::npos) {
      break;
    }
    start = end + 1;
  }
  return out;
}

std::vector<fs::path> files_with_extension(const fs::path& root,
                                           std::string_view extension) {
  std::vector<fs::path> result;
  std::error_code error;
  for (fs::recursive_directory_iterator it(root, error), end;
       !error && it != end; it.increment(error)) {
    if (!it->is_regular_file(error)) {
      continue;
    }
    if (it->path().extension() == extension) {
      result.push_back(it->path());
    }
    error.clear();
  }
  return result;
}

std::vector<std::string> cmake_module_paths() {
  const std::string cmake = read_file(source_root / "CMakeLists.txt");
  std::vector<std::string> paths;
  std::size_t pos = 0;
  while ((pos = cmake.find("src/", pos)) != std::string::npos) {
    std::size_t end = pos;
    while (end < cmake.size()) {
      const unsigned char character =
          static_cast<unsigned char>(cmake[end]);
      if (std::isspace(character) != 0 || cmake[end] == '"' ||
          cmake[end] == ')' || cmake[end] == ';') {
        break;
      }
      ++end;
    }
    const std::string_view token{cmake.data() + pos, end - pos};
    if (token.ends_with(".cppm")) {
      paths.emplace_back(token);
    }
    pos = end > pos ? end : pos + 1;
  }
  return paths;
}

std::string module_name_of(const std::string& text) {
  const std::size_t start = text.find("export module ");
  if (start == std::string::npos) {
    return {};
  }
  const std::size_t begin = start + std::string_view{"export module "}.size();
  const std::size_t end = text.find(';', begin);
  if (end == std::string::npos) {
    return {};
  }
  return text.substr(begin, end - begin);
}

bool valid_marker_name(std::string_view name) {
  if (name.empty() ||
      !(name.front() >= 'a' && name.front() <= 'z')) {
    return false;
  }
  bool has_dot = false;
  bool previous_dot = false;
  for (const char character : name) {
    if (character == '.') {
      if (previous_dot || !has_dot) {
        has_dot = true;
      }
      previous_dot = true;
      continue;
    }
    if (!((character >= 'a' && character <= 'z') ||
          (character >= '0' && character <= '9') || character == '_')) {
      return false;
    }
    previous_dot = false;
  }
  return has_dot && !previous_dot;
}

}  // namespace

// @test conformance.modules.cmake_manifest
[[maybe_unused]] static const registrar test_conformance_modules_cmake_manifest{
    "conformance.modules.cmake_manifest", [] {
      const std::vector<std::string> listed = cmake_module_paths();
      check(!listed.empty(), "CMake lists module sources");
      std::vector<std::string> actual;
      for (const fs::path& path : files_with_extension(source_root / "src", ".cppm")) {
        actual.push_back("src/" + fs::relative(path, source_root / "src").generic_string());
      }
      std::sort(actual.begin(), actual.end());
      std::vector<std::string> unique_listed = listed;
      std::sort(unique_listed.begin(), unique_listed.end());
      unique_listed.erase(
          std::unique(unique_listed.begin(), unique_listed.end()),
          unique_listed.end());
      for (const std::string& path : actual) {
        check(std::binary_search(unique_listed.begin(), unique_listed.end(), path),
              "module source is listed in CMakeLists.txt: " + path);
      }
      for (const std::string& path : unique_listed) {
        check(fs::is_regular_file(source_root / path),
              "CMake module source exists: " + path);
        check(!module_name_of(read_file(source_root / path)).empty(),
              "module source has export module declaration: " + path);
      }
    }};

// @test conformance.tests.markers_unique_and_registered
[[maybe_unused]] static const registrar test_conformance_tests_markers_unique_and_registered{
    "conformance.tests.markers_unique_and_registered", [] {
      const std::string tests_cmake =
          read_file(source_root / "tests" / "CMakeLists.txt");
      std::vector<std::string> file_names;
      std::vector<std::string> markers;
      std::error_code error;
      for (fs::recursive_directory_iterator it(source_root / "tests", error),
                                           directory_end;
           !error && it != directory_end; it.increment(error)) {
        if (!it->is_regular_file(error)) {
          continue;
        }
        const std::string name = it->path().filename().string();
        if (!name.starts_with("test_") || it->path().extension() != ".cpp") {
          continue;
        }
        file_names.push_back(name);
        check(contains(tests_cmake, name),
              "test source is registered in tests/CMakeLists.txt: " + name);
        if (name == "test_harness.cpp" || name == "test_main.cpp") {
          continue;
        }
        const std::string text = read_file(it->path());
        std::size_t local_markers = 0;
        std::size_t start = 0;
        while (start <= text.size()) {
          const std::size_t line_end = text.find('\n', start);
          const std::string line = text.substr(
              start, (line_end == std::string::npos ? text.size() : line_end) -
                         start);
          if (line.starts_with("// @test ")) {
            const std::string marker = line.substr(9);
            ++local_markers;
            check(valid_marker_name(marker),
                  "test marker has valid name in " + name + ": " + marker);
            check(std::find(markers.begin(), markers.end(), marker) == markers.end(),
                  "test marker is unique: " + marker);
            markers.push_back(marker);
          }
          if (line_end == std::string::npos) {
            break;
          }
          start = line_end + 1;
        }
        check(local_markers > 0, "test source has @test markers: " + name);
      }
      check(file_names.size() >= 20, "test suite has substantial source files");
      check(markers.size() >= 1000, "test suite has at least 1000 focused tests");
    }};

// @test conformance.fuzz.targets_and_workflows
[[maybe_unused]] static const registrar test_conformance_fuzz_targets_and_workflows{
    "conformance.fuzz.targets_and_workflows", [] {
      const std::vector<std::string> targets{
          "fuzz_beve",
          "fuzz_json_dom_clean",
          "fuzz_json_ondemand",
          "fuzz_json_stream_patch",
          "fuzz_json_typed_builder",
      };
      const std::string project_cmake = read_file(source_root / "CMakeLists.txt");
      const std::string fuzz_cmake =
          read_file(source_root / "tests" / "fuzz" / "CMakeLists.txt");
      const std::string fuzz_workflow =
          read_file(source_root / ".github" / "workflows" / "fuzz.yml");
      const std::string stress_workflow =
          read_file(source_root / ".github" / "workflows" / "stress.yml");
      for (const std::string& target : targets) {
        check(fs::is_regular_file(source_root / "tests" / "fuzz" / (target + ".cpp")),
              "fuzzer source exists: " + target);
        check(contains(fuzz_cmake, target),
              "fuzzer target registered in CMake: " + target);
        check(contains(fuzz_workflow, target),
              "fuzzer target listed in workflow: " + target);
      }
      check(
          !contains(
              fuzz_cmake,
              "target_compile_options(reflect PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})") &&
              !contains(
                  fuzz_cmake,
                  "target_compile_options(reflect PUBLIC ${REFLECT_FUZZ_COMPILE_OPTIONS})"),
          "fuzzer coverage does not instrument the shared reflect target");
      check(
          contains(
              fuzz_cmake,
              "-fsanitize=fuzzer-no-link,address,undefined") &&
              contains(fuzz_cmake, "-fsanitize=fuzzer,address,undefined"),
          "fuzzer compile and link options include address and undefined sanitizers");
      check(
          contains(
              fuzz_cmake,
              "target_compile_options(reflect_fuzz PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})"),
          "fuzzer coverage instruments the reflect_fuzz target");
      check(
          contains(
              fuzz_cmake,
              "target_compile_options(${target} PRIVATE ${REFLECT_FUZZ_COMPILE_OPTIONS})") &&
              contains(
                  fuzz_cmake,
                  "target_link_options(${target} PRIVATE ${REFLECT_FUZZ_LINK_OPTIONS})"),
          "fuzzer harnesses share compile and link sanitizer options");
      check(
          contains(fuzz_cmake,
                   "target_link_libraries(${target} PRIVATE reflect_fuzz)"),
          "fuzzer targets link reflect_fuzz");
      check(contains(project_cmake, "add_library(reflect_fuzz)") &&
                contains(project_cmake,
                         "reflect_configure_library(reflect_fuzz)"),
            "fuzz library target shares the reflect library configuration");
      check(contains(fuzz_workflow, "workflow_dispatch:"),
            "fuzz workflow supports workflow_dispatch");
      check(contains(fuzz_workflow, "-workers="),
            "fuzz workflow uses all cores via workers");
      check(!contains(fuzz_workflow, "-DCMAKE_CXX_FLAGS=\"-fsanitize="),
            "fuzz workflow relies on CMake target sanitizer instrumentation");
      check(contains(stress_workflow, "ASan+UBSan"),
            "stress workflow runs ASan+UBSan");
      check(contains(stress_workflow, "Clang 23") &&
                contains(stress_workflow, "GCC 16"),
            "stress workflow covers Clang and GCC sanitizers");
      check(contains(stress_workflow, "--repeat until-fail:"),
            "stress workflow repeats full test suite");
    }};

// @test conformance.labels.policy_present
[[maybe_unused]] static const registrar test_conformance_labels_policy_present{
    "conformance.labels.policy_present", [] {
      const std::string labels =
          read_file(source_root / ".github" / "labels.json");
      check(contains(labels, "\"type: bug\"") &&
                contains(labels, "\"type: tests\"") &&
                contains(labels, "\"type: ci\"") &&
                contains(labels, "\"area: tests\"") &&
                contains(labels, "\"area: ci\"") &&
                contains(labels, "\"area: reflection\""),
            "label catalog contains required type and area labels");
      const std::string contributing = read_file(source_root / "CONTRIBUTING.md");
      check(contains(contributing, "Every pull request") &&
                contains(contributing, "`type:` label") &&
                contains(contributing, "`area:` label") &&
                contains(contributing, "Labels are mandatory"),
            "CONTRIBUTING documents mandatory type and area labels");
      const std::string pr_template =
          read_file(source_root / ".github" / "pull_request_template.md");
      check(contains(pr_template, "Labels applied"),
            "PR template has a mandatory labels checklist item");
      const std::string guard =
          read_file(source_root / ".github" / "workflows" / "label-guard.yml");
      check(contains(guard, "pull_request_target:") &&
                contains(guard, "type:") && contains(guard, "area:"),
            "label guard workflow enforces labels");
    }};

// @test conformance.docs.modules_documented
[[maybe_unused]] static const registrar test_conformance_docs_modules_documented{
    "conformance.docs.modules_documented", [] {
      const std::string api_reference =
          read_file(source_root / "docs" / "api-reference.md");
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string module = module_name_of(read_file(path));
        check(!module.empty(), "module unit declares module: " + path.string());
        if (contains(module, ":")) {
          continue;
        }
        check(contains(api_reference, module),
              "api-reference documents module: " + module);
      }
      const std::string readme = read_file(source_root / "README.md");
      for (const std::string link :
           {"docs/api-reference.md", "docs/usage.md", "CONTRIBUTING.md"}) {
        check(contains(readme, link), "README links to " + link);
      }
    }};

// @test conformance.determinism.no_entropy_or_heuristics
[[maybe_unused]] static const registrar test_conformance_determinism_no_entropy_or_heuristics{
    "conformance.determinism.no_entropy_or_heuristics", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string code = lower_ascii(code_only(read_file(path)));
        for (const std::string forbidden :
             {"random_device", "mt19937", "ranlux", "srand(", "std::rand",
              "random_shuffle", "system_clock", "steady_clock",
              "high_resolution_clock"}) {
          check(!contains(code, forbidden),
                "library source must not use nondeterministic API '" +
                    forbidden + "' in " + path.string());
        }
        for (const std::string forbidden :
             {"heuristic(", "repair(", "autocorrect(", "fuzzy(",
              "guess("}) {
          check(!contains(code, forbidden),
                "library source must not add heuristic-style function '" +
                    forbidden + "' in " + path.string());
        }
      }
    }};

// @test conformance.ci.compiler_and_sanitizer_matrix
[[maybe_unused]] static const registrar test_conformance_ci_compiler_and_sanitizer_matrix{
    "conformance.ci.compiler_and_sanitizer_matrix", [] {
      const std::string ci =
          read_file(source_root / ".github" / "workflows" / "ci.yml");
      for (const std::string required :
           {"g++-16", "clang-23", "ubuntu-24.04-arm", "clang-release",
            "gcc-release", "ASan+UBSan", "test_style_check.py",
            "test_conformance_check.py", "conformance_check.py",
            "test_select_tests.py"}) {
        check(contains(ci, required),
              "ci.yml contains required coverage item: " + required);
      }
      check(contains(ci, "GCC 16 ASan+UBSan") &&
                contains(ci, "Clang 23 ASan+UBSan"),
            "ci.yml runs sanitizers for GCC and Clang");
    }};

// @test conformance.modules.umbrella_exports
[[maybe_unused]] static const registrar test_conformance_modules_umbrella_exports{
    "conformance.modules.umbrella_exports", [] {
      const std::string reflect_umbrella =
          read_file(source_root / "src" / "reflect.cppm");
      const std::string json_umbrella =
          read_file(source_root / "src" / "formats" / "json" / "json.cppm");
      for (const fs::path& path :
           files_with_extension(source_root / "src" / "engine", ".cppm")) {
        const std::string module = module_name_of(read_file(path));
        check(contains(reflect_umbrella, "export import " + module + ";"),
              "reflect umbrella exports " + module);
      }
      for (const fs::path& path :
           files_with_extension(source_root / "src" / "formats" / "json", ".cppm")) {
        const std::string module = module_name_of(read_file(path));
        if (module == "reflect.json" || module == "reflect.json.lexer") {
          continue;
        }
        check(contains(json_umbrella, "export import " + module + ";"),
              "json umbrella exports " + module);
      }
      check(contains(reflect_umbrella, "export import reflect.simd;"),
            "reflect umbrella exports reflect.simd");
    }};

// @test conformance.cmake.build_presets
[[maybe_unused]] static const registrar test_conformance_cmake_build_presets{
    "conformance.cmake.build_presets", [] {
      const std::string presets =
          read_file(source_root / "CMakePresets.json");
      for (const std::string name :
           {"gcc-debug", "gcc-release", "clang-debug", "clang-release"}) {
        check(contains(presets, "\"" + name + "\""),
              "CMakePresets.json defines preset: " + name);
      }
      check(contains(presets, "g++-16") && contains(presets, "clang++-23"),
            "CMake presets name supported compilers");
    }};

// @test conformance.cmake.embedded_source_paths
[[maybe_unused]] static const registrar test_conformance_cmake_embedded_source_paths{
    "conformance.cmake.embedded_source_paths", [] {
      const std::string cmake = read_file(source_root / "CMakeLists.txt");
      check(!contains(cmake, "${CMAKE_SOURCE_DIR}"),
            "CMakeLists.txt does not resolve Reflect sources via CMAKE_SOURCE_DIR");
      const std::string tests_cmake =
          read_file(source_root / "tests" / "CMakeLists.txt");
      check(!contains(tests_cmake, "${CMAKE_SOURCE_DIR}"),
            "tests/CMakeLists.txt does not resolve Reflect sources via CMAKE_SOURCE_DIR");
    }};

// @test conformance.cmake.private_warning_flags
[[maybe_unused]] static const registrar test_conformance_cmake_private_warning_flags{
    "conformance.cmake.private_warning_flags", [] {
      const std::string cmake = read_file(source_root / "CMakeLists.txt");
      check(contains(cmake, "function(reflect_enable_project_warnings target)") &&
                contains(cmake, "reflect_enable_project_warnings(${target})"),
            "CMakeLists.txt defines and applies private project warning helper");
      check(!contains(cmake, "target_compile_options(reflect PUBLIC /W4") &&
                !contains(cmake, "target_compile_options(${target} PUBLIC /W4") &&
                !contains(cmake,
                          "target_compile_options(${target} PUBLIC -Werror)") &&
                !contains(cmake, "target_compile_options(reflect PUBLIC -Wall"),
            "Reflect warnings and -Werror are not PUBLIC usage requirements");
      for (const std::string path :
           {"tests/CMakeLists.txt", "examples/CMakeLists.txt",
            "benchmarks/CMakeLists.txt", "tools/CMakeLists.txt",
            "tests/fuzz/CMakeLists.txt"}) {
        check(contains(read_file(source_root / path),
                       "reflect_enable_project_warnings("),
              "project target file applies private warnings: " + path);
      }
    }};

// @test conformance.cmake.gcc16_memcpy_workaround
[[maybe_unused]] static const registrar test_conformance_cmake_gcc16_memcpy_workaround{
    "conformance.cmake.gcc16_memcpy_workaround", [] {
      const std::string cmake = read_file(source_root / "CMakeLists.txt");
      check(cmake.find("CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 16") !=
                std::string::npos &&
                contains(cmake,
                         "target_compile_options(${target} PUBLIC -fno-builtin-memcpy)"),
            "CMakeLists.txt propagates the GCC 16 ealias workaround to consumers");
    }};

// @test conformance.cmake.reflectsan_runtime_standard
[[maybe_unused]] static const registrar test_conformance_cmake_reflectsan_runtime_standard{
    "conformance.cmake.reflectsan_runtime_standard", [] {
      const std::string cmake = read_file(source_root / "CMakeLists.txt");
      check(contains(cmake, "CXX_STANDARD 17") &&
                contains(cmake, "CXX_STANDARD_REQUIRED ON") &&
                contains(cmake, "CXX_EXTENSIONS OFF") &&
                contains(cmake, "CXX_SCAN_FOR_MODULES OFF"),
            "reflectsan_rt sets C++17 without modules or module scanning");
      check(!contains(cmake, "target_compile_features(reflectsan_rt"),
            "reflectsan_rt does not rely on compile features for C++17");
    }};
