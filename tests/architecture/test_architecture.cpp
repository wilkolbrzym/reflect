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
using reflect::test::check_eq;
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
  }
  return result;
}

std::size_t code_lines(const std::vector<fs::path>& paths) {
  std::size_t total = 0;
  for (const fs::path& path : paths) {
    const std::string text = read_file(path);
    std::size_t start = 0;
    while (start <= text.size()) {
      const std::size_t end = text.find('\n', start);
      const std::string_view line{
          text.data() + start,
          (end == std::string::npos ? text.size() : end) - start};
      std::size_t first = 0;
      while (first < line.size() &&
             std::isspace(static_cast<unsigned char>(line[first])) != 0) {
        ++first;
      }
      if (first < line.size() && line.substr(first, 2) != "//") {
        ++total;
      }
      if (end == std::string::npos) {
        break;
      }
      start = end + 1;
    }
  }
  return total;
}

// @test architecture.source.only_modules
[[maybe_unused]] static const registrar test_architecture_source_only_modules{
    "architecture.source.only_modules", [] {
      std::error_code error;
      for (fs::recursive_directory_iterator it(source_root / "src", error), end;
           !error && it != end; it.increment(error)) {
        if (!it->is_regular_file(error)) {
          continue;
        }
        const fs::path& path = it->path();
        const std::string extension = path.extension().string();
        if (extension == ".h" || extension == ".hpp" || extension == ".hxx" ||
            extension == ".hh") {
          fail("project source uses a non-module file: " +
               path.string());
        }
        if (extension == ".cpp") {
          const std::string text = read_file(path);
          if (text.find("module reflect.") == std::string::npos) {
            fail("project source uses a non-module file: " +
                 path.string());
          }
        }
      }
      const auto modules =
          files_with_extension(source_root / "src", ".cppm");
      check(modules.size() >= 8, "expected at least eight module units");
      for (const fs::path& path : modules) {
        const std::string text = read_file(path);
        check(text.find("export module") != std::string::npos,
              "module unit has an export module declaration: " +
                  path.string());
      }
    }};

// @test architecture.modules.required_files_exist
[[maybe_unused]] static const registrar test_architecture_modules_required_files_exist{
    "architecture.modules.required_files_exist", [] {
      const std::vector<fs::path> required{
          source_root / "src/engine/engine.cppm",
          source_root / "src/engine/reflection.cppm",
          source_root / "src/engine/format.cppm",
          source_root / "src/format/format.cppm",
          source_root / "src/formats/json/scanner.cppm",
          source_root / "src/formats/json/ondemand.cppm",
          source_root / "src/formats/json/stream.cppm",
          source_root / "src/formats/json/validate.cppm",
          source_root / "src/formats/json/lexer.cppm",
          source_root / "src/formats/json/parser.cppm",
          source_root / "src/formats/json/serializer.cppm",
          source_root / "src/formats/json/reflect.cppm",
          source_root / "src/formats/json/clean.cppm",
          source_root / "src/formats/json/builder.cppm",
          source_root / "src/formats/json/io.cppm",
          source_root / "src/formats/json/patch.cppm",
          source_root / "src/formats/json/pointer.cppm",
          source_root / "src/formats/json/format.cppm",
          source_root / "src/formats/json/json.cppm",
          source_root / "src/simd/common.cppm",
          source_root / "src/simd/swar.cppm",
          source_root / "src/simd/simd.cppm",
          source_root / "src/simd/sse2.cppm",
          source_root / "src/simd/sse42.cppm",
          source_root / "src/simd/avx2.cppm",
          source_root / "src/simd/avx512.cppm",
          source_root / "src/simd/neon.cppm",
          source_root / "src/reflect.cppm",
      };
      for (const fs::path& path : required) {
        check(fs::is_regular_file(path), "required module exists: " +
                                              path.string());
      }
    }};

// @test architecture.engine.has_no_json_knowledge
[[maybe_unused]] static const registrar test_architecture_engine_has_no_json_knowledge{
    "architecture.engine.has_no_json_knowledge", [] {
      const auto engine_modules =
          files_with_extension(source_root / "src/engine", ".cppm");
      check(!engine_modules.empty(), "engine modules found");
      for (const fs::path& path : engine_modules) {
        std::string text = read_file(path);
        for (char& character : text) {
          character = static_cast<char>(
              std::tolower(static_cast<unsigned char>(character)));
        }
        check(text.find("json") == std::string::npos,
              "engine must not mention JSON: " + path.string());
        check(text.find("import reflect.json") == std::string::npos,
              "engine must not import a format: " + path.string());
      }
    }};

// @test architecture.umbrella.reflect_exports_all
[[maybe_unused]] static const registrar test_architecture_umbrella_reflect_exports_all{
    "architecture.umbrella.reflect_exports_all", [] {
      const std::string text =
          read_file(source_root / "src/reflect.cppm");
      check(text.find("export module reflect;") != std::string::npos,
            "reflect module name");
      check(text.find("export import reflect.simd;") != std::string::npos,
            "reflect exports simd");
      check(text.find("export import reflect.engine;") != std::string::npos,
            "reflect exports engine");
      check(text.find("export import reflect.engine.reflection;") !=
                std::string::npos,
            "reflect exports engine reflection");
      check(text.find("export import reflect.engine.format;") !=
                std::string::npos,
            "reflect exports engine format contract");
      check(text.find("export import reflect.format;") != std::string::npos,
            "reflect exports unified format API");
      check(text.find("export import reflect.json;") != std::string::npos,
            "reflect exports json");
    }};

// @test architecture.umbrella.json_exports_format_modules
[[maybe_unused]] static const registrar test_architecture_umbrella_json_exports_format_modules{
    "architecture.umbrella.json_exports_format_modules", [] {
      const std::string text =
          read_file(source_root / "src/formats/json/json.cppm");
      check(text.find("export module reflect.json;") != std::string::npos,
            "json module name");
      check(text.find("export import reflect.json.scanner;") !=
                std::string::npos,
            "json exports scanner");
      check(text.find("export import reflect.json.ondemand;") !=
                std::string::npos,
            "json exports on-demand view");
      check(text.find("export import reflect.json.parser;") !=
                std::string::npos,
            "json exports parser");
      check(text.find("export import reflect.json.serializer;") !=
                std::string::npos,
            "json exports serializer");
      check(text.find("export import reflect.json.reflect;") !=
                std::string::npos,
            "json exports reflection adapter");
      check(text.find("export import reflect.json.clean;") !=
                std::string::npos,
            "json exports clean module");
      check(text.find("export import reflect.json.stream;") !=
                std::string::npos,
            "json exports stream module");
      check(text.find("export import reflect.json.validate;") !=
                std::string::npos,
            "json exports validate module");
      check(text.find("export import reflect.json.builder;") !=
                std::string::npos,
            "json exports builder module");
      check(text.find("export import reflect.json.io;") !=
                std::string::npos,
            "json exports io module");
      check(text.find("export import reflect.json.patch;") !=
                std::string::npos,
            "json exports patch module");
      check(text.find("export import reflect.json.pointer;") !=
                std::string::npos,
            "json exports pointer module");
      check(text.find("export import reflect.json.format;") !=
                std::string::npos,
            "json exports format adapter module");
    }};

// @test architecture.json.pointer_boundaries
[[maybe_unused]] static const registrar test_architecture_json_pointer_boundaries{
    "architecture.json.pointer_boundaries", [] {
      const std::string pointer =
          read_file(source_root / "src/formats/json/pointer.cppm");
      check(pointer.find("export module reflect.json.pointer;") !=
                std::string::npos,
            "pointer module name");
      check(pointer.find("import reflect.engine;") != std::string::npos,
            "pointer imports engine");
      check(pointer.find("import reflect.json") == std::string::npos,
            "pointer imports no JSON frontend module");
      check(pointer.find("import reflect.json.parser") == std::string::npos,
            "pointer does not import parser");
      check(pointer.find("import reflect.json.serializer") ==
                std::string::npos,
            "pointer does not import serializer");
      check(pointer.find("export namespace reflect::json::pointer") !=
                std::string::npos,
            "pointer exports its namespace");
    }};

// @test architecture.format_api_boundaries
[[maybe_unused]] static const registrar test_architecture_format_api_boundaries{
    "architecture.format_api_boundaries", [] {
      const std::string facade =
          read_file(source_root / "src/format/format.cppm");
      check(facade.find("export module reflect.format;") != std::string::npos,
            "unified format module name");
      check(facade.find("import reflect.engine;") != std::string::npos,
            "unified format imports engine");
      check(facade.find("import reflect.engine.format;") != std::string::npos,
            "unified format imports format contract");
      check(facade.find("import reflect.engine.reflection;") !=
                std::string::npos,
            "unified format imports engine reflection");
      std::string lowered = facade;
      for (char& character : lowered) {
        character = static_cast<char>(
            std::tolower(static_cast<unsigned char>(character)));
      }
      check(lowered.find("json") == std::string::npos,
            "unified format module has no format-specific names");

      const std::string adapter =
          read_file(source_root / "src/formats/json/format.cppm");
      check(adapter.find("export module reflect.json.format;") !=
                std::string::npos,
            "json format adapter module name");
      check(adapter.find("import reflect.engine;") != std::string::npos,
            "json format adapter imports engine");
      check(adapter.find("import reflect.engine.format;") != std::string::npos,
            "json format adapter imports format contract");
      check(adapter.find("import reflect.format;") != std::string::npos,
            "json format adapter imports unified facade");
      check(adapter.find("import reflect.json.parser;") != std::string::npos,
            "json format adapter imports parser");
      check(adapter.find("import reflect.json.serializer;") !=
                std::string::npos,
            "json format adapter imports serializer");
      check(adapter.find("import reflect.json.validate;") != std::string::npos,
            "json format adapter imports validate");
      check(adapter.find("import reflect.json.stream;") != std::string::npos,
            "json format adapter imports stream");
      check(adapter.find("import reflect.json;") == std::string::npos,
            "json format adapter does not import the json umbrella");
      check(adapter.find("export namespace reflect::json") !=
                std::string::npos,
            "json format adapter exports its namespace");
      for (const char* hook :
           {"format_name", "format_parse", "format_stringify",
            "format_validate", "format_parse_many",
            "format_supports_ondemand"}) {
        check(adapter.find(hook) != std::string::npos,
              std::string{"json format adapter defines "} + hook);
      }
    }};

// @test architecture.json.patch_boundaries
[[maybe_unused]] static const registrar test_architecture_json_patch_boundaries{
    "architecture.json.patch_boundaries", [] {
      const std::string patch =
          read_file(source_root / "src/formats/json/patch.cppm");
      check(patch.find("export module reflect.json.patch;") !=
                std::string::npos,
            "patch module name");
      check(patch.find("import reflect.engine;") != std::string::npos,
            "patch imports engine");
      check(patch.find("import reflect.engine.format;") != std::string::npos,
            "patch imports format options");
      check(patch.find("import reflect.json.parser;") != std::string::npos,
            "patch imports parser");
      check(patch.find("import reflect.json.serializer") == std::string::npos,
            "patch does not import serializer");
      check(patch.find("import reflect.json.reflect") == std::string::npos,
            "patch does not import reflection adapter");
      check(patch.find("import reflect.json;") == std::string::npos,
            "patch does not import the json umbrella");
      check(patch.find("export namespace reflect::json::patch") !=
                std::string::npos,
            "patch exports its namespace");
    }};

// @test architecture.json.stream_and_validate_boundaries
[[maybe_unused]] static const registrar test_architecture_json_stream_and_validate_boundaries{
    "architecture.json.stream_and_validate_boundaries", [] {
      const std::string stream =
          read_file(source_root / "src/formats/json/stream.cppm");
      check(stream.find("export module reflect.json.stream;") !=
                std::string::npos,
            "stream module name");
      check(stream.find("import reflect.engine;") != std::string::npos,
            "stream imports engine");
      check(stream.find("import reflect.engine.format;") !=
                std::string::npos,
            "stream imports format options");
      check(stream.find("import reflect.json.ondemand;") != std::string::npos,
            "stream imports on-demand view");
      check(stream.find("import reflect.json.parser") == std::string::npos,
            "stream does not import parser");
      check(stream.find("import reflect.json.serializer") ==
                std::string::npos,
            "stream does not import serializer");
      check(stream.find("import reflect.json.reflect") ==
                std::string::npos,
            "stream does not import reflection adapter");
      check(stream.find("import reflect.json.clean") == std::string::npos,
            "stream does not import clean module");
      check(stream.find("import reflect.json;") == std::string::npos,
            "stream does not import the json umbrella");

      const std::string validate =
          read_file(source_root / "src/formats/json/validate.cppm");
      check(validate.find("export module reflect.json.validate;") !=
                std::string::npos,
            "validate module name");
      check(validate.find("import reflect.engine;") != std::string::npos,
            "validate imports engine");
      check(validate.find("import reflect.json.scanner;") !=
                std::string::npos,
            "validate imports scanner");
      check(validate.find("import reflect.json.clean;") != std::string::npos,
            "validate wraps clean toolkit");
      check(validate.find("import reflect.json.stream;") !=
                std::string::npos,
            "validate imports stream");
      check(validate.find("import reflect.json;") == std::string::npos,
            "validate does not import the json umbrella");
    }};

// @test architecture.json.builder_and_io_boundaries
[[maybe_unused]] static const registrar test_architecture_json_builder_and_io_boundaries{
    "architecture.json.builder_and_io_boundaries", [] {
      const std::string builder =
          read_file(source_root / "src/formats/json/builder.cppm");
      check(builder.find("export module reflect.json.builder;") !=
                std::string::npos,
            "builder module name");
      check(builder.find("import reflect.engine;") != std::string::npos,
            "builder imports engine");
      check(builder.find("import reflect.engine.format;") !=
                std::string::npos,
            "builder imports format options");
      check(builder.find("import reflect.engine.reflection;") !=
                std::string::npos,
            "builder imports reflection adapter");
      check(builder.find("import reflect.json.serializer;") !=
                std::string::npos,
            "builder imports serializer");
      check(builder.find("import reflect.json.parser") == std::string::npos,
            "builder does not import parser");
      check(builder.find("import reflect.json;") == std::string::npos,
            "builder does not import the json umbrella");

      const std::string io =
          read_file(source_root / "src/formats/json/io.cppm");
      check(io.find("export module reflect.json.io;") != std::string::npos,
            "io module name");
      check(io.find("import reflect.engine;") != std::string::npos,
            "io imports engine");
      check(io.find("import reflect.engine.format;") != std::string::npos,
            "io imports format options");
      check(io.find("import reflect.json.parser;") != std::string::npos,
            "io imports parser");
      check(io.find("import reflect.json.serializer;") != std::string::npos,
            "io imports serializer");
      check(io.find("import reflect.json;") == std::string::npos,
            "io does not import the json umbrella");
    }};

// @test architecture.format.depends_only_on_engine
[[maybe_unused]] static const registrar test_architecture_format_depends_only_on_engine{
    "architecture.format.depends_only_on_engine", [] {
      const std::string lexer =
          read_file(source_root / "src/formats/json/lexer.cppm");
      check(lexer.find("import reflect.engine;") != std::string::npos,
            "lexer imports engine");
      check(lexer.find("import reflect.json.parser") == std::string::npos,
            "lexer does not import parser");

      const std::string parser =
          read_file(source_root / "src/formats/json/parser.cppm");
      check(parser.find("import reflect.engine;") != std::string::npos,
            "parser imports engine");
      check(parser.find("import reflect.json.lexer;") != std::string::npos,
            "parser imports lexer");
      check(parser.find("import reflect.json.serializer") == std::string::npos,
            "parser does not import serializer");

      const std::string serializer =
          read_file(source_root / "src/formats/json/serializer.cppm");
      check(serializer.find("import reflect.engine;") != std::string::npos,
            "serializer imports engine");
      check(serializer.find("import reflect.json.parser") == std::string::npos,
            "serializer does not import parser");

      const std::string reflect =
          read_file(source_root / "src/formats/json/reflect.cppm");
      check(reflect.find("import reflect.engine.reflection;") !=
                std::string::npos,
            "json reflection imports engine reflection");
      check(reflect.find("import reflect.json.parser;") != std::string::npos,
            "json reflection imports parser");
      check(reflect.find("import reflect.json.serializer;") !=
                std::string::npos,
            "json reflection imports serializer");
    }};

// @test architecture.modules.no_project_header_includes
[[maybe_unused]] static const registrar test_architecture_modules_no_project_header_includes{
    "architecture.modules.no_project_header_includes", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string text = read_file(path);
        check(text.find("#include \"") == std::string::npos,
              "module unit must not include a quoted header: " +
                  path.string());
      }
    }};

// @test style.source.is_ascii
[[maybe_unused]] static const registrar test_style_source_is_ascii{
    "style.source.is_ascii", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string text = read_file(path);
        for (const char character : text) {
          if (static_cast<unsigned char>(character) >= 0x80U) {
            fail("non-ASCII byte in source module: " + path.string());
          }
        }
      }
    }};

// @test style.source.no_tabs
[[maybe_unused]] static const registrar test_style_source_no_tabs{
    "style.source.no_tabs", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        check(read_file(path).find('\t') == std::string::npos,
              "no tabs in source: " + path.string());
      }
    }};

// @test style.source.line_length_limit
[[maybe_unused]] static const registrar test_style_source_line_length_limit{
    "style.source.line_length_limit", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string text = read_file(path);
        std::size_t start = 0;
        while (start <= text.size()) {
          const std::size_t end = text.find('\n', start);
          const std::size_t stop =
              end == std::string::npos ? text.size() : end;
          check(stop - start <= 120,
                "line length <= 120 in " + path.string());
          if (end == std::string::npos) {
            break;
          }
          start = end + 1;
        }
      }
    }};

// @test style.source.no_trailing_whitespace
[[maybe_unused]] static const registrar test_style_source_no_trailing_whitespace{
    "style.source.no_trailing_whitespace", [] {
      for (const fs::path& path :
           files_with_extension(source_root / "src", ".cppm")) {
        const std::string text = read_file(path);
        std::size_t start = 0;
        while (start <= text.size()) {
          const std::size_t end = text.find('\n', start);
          const std::size_t stop =
              end == std::string::npos ? text.size() : end;
          if (stop > start) {
            const char last = text[stop - 1];
            check(last != ' ' && last != '\t',
                  "no trailing whitespace in " + path.string());
          }
          if (end == std::string::npos) {
            break;
          }
          start = end + 1;
        }
      }
    }};

// @test style.tests.loc_ratio_at_least_two
[[maybe_unused]] static const registrar test_style_tests_loc_ratio_at_least_two{
    "style.tests.loc_ratio_at_least_two", [] {
      const auto library_files =
          files_with_extension(source_root / "src", ".cppm");
      std::vector<fs::path> test_files =
          files_with_extension(source_root / "tests", ".cpp");
      const auto test_modules =
          files_with_extension(source_root / "tests", ".cppm");
      test_files.insert(test_files.end(), test_modules.begin(),
                        test_modules.end());
      const std::size_t library_loc = code_lines(library_files);
      const std::size_t test_loc = code_lines(test_files);
      check(library_loc > 0, "library code exists");
      check(test_loc >= library_loc * 2,
            "test LOC is at least 2x library LOC");
    }};

// @test architecture.modules.no_forward_import_cycles
[[maybe_unused]] static const registrar test_architecture_modules_no_forward_import_cycles{
    "architecture.modules.no_forward_import_cycles", [] {
      const std::string parser =
          read_file(source_root / "src/formats/json/parser.cppm");
      const std::string serializer =
          read_file(source_root / "src/formats/json/serializer.cppm");
      const std::string lexer =
          read_file(source_root / "src/formats/json/lexer.cppm");
      check(parser.find("import reflect.json.serializer") == std::string::npos,
            "parser does not import serializer");
      check(serializer.find("import reflect.json.parser") == std::string::npos,
            "serializer does not import parser");
      check(lexer.find("import reflect.json.serializer") == std::string::npos,
            "lexer does not import serializer");
    }};

// @test architecture.simd.has_no_format_knowledge
[[maybe_unused]] static const registrar test_architecture_simd_has_no_format_knowledge{
    "architecture.simd.has_no_format_knowledge", [] {
      const auto simd_modules =
          files_with_extension(source_root / "src/simd", ".cppm");
      check(!simd_modules.empty(), "simd modules found");
      for (const fs::path& path : simd_modules) {
        std::string text = read_file(path);
        for (char& character : text) {
          character = static_cast<char>(
              std::tolower(static_cast<unsigned char>(character)));
        }
        check(text.find("json") == std::string::npos,
              "simd must not mention JSON: " + path.string());
        check(text.find("import reflect.json") == std::string::npos,
              "simd must not import a format: " + path.string());
      }
    }};

// @test architecture.format_contract.depends_only_on_engine
[[maybe_unused]] static const registrar test_architecture_format_contract_depends_only_on_engine{
    "architecture.format_contract.depends_only_on_engine", [] {
      const std::string text =
          read_file(source_root / "src/engine/format.cppm");
      check(text.find("export module reflect.engine.format;") !=
                std::string::npos,
            "format contract module name");
      check(text.find("import reflect.engine;") != std::string::npos,
            "format contract imports engine");
      check(text.find("import reflect.engine.reflection;") !=
                std::string::npos,
            "format contract imports engine reflection");
      check(text.find("import reflect.json") == std::string::npos,
            "format contract does not import a format");
    }};

// @test architecture.json.scanner_and_ondemand_boundaries
[[maybe_unused]] static const registrar test_architecture_json_scanner_and_ondemand_boundaries{
    "architecture.json.scanner_and_ondemand_boundaries", [] {
      const std::string scanner =
          read_file(source_root / "src/formats/json/scanner.cppm");
      check(scanner.find("export module reflect.json.scanner;") !=
                std::string::npos,
            "scanner module name");
      check(scanner.find("import reflect.simd") != std::string::npos,
            "scanner imports simd");
      check(scanner.find("import reflect.engine") != std::string::npos,
            "scanner imports engine");
      check(scanner.find("import reflect.json.parser") == std::string::npos,
            "scanner does not import parser");
      check(scanner.find("import reflect.json.serializer") ==
                std::string::npos,
            "scanner does not import serializer");
      check(scanner.find("import reflect.json.ondemand") == std::string::npos,
            "scanner does not import on-demand view");
      check(scanner.find("import reflect.json.reflect") == std::string::npos,
            "scanner does not import reflection adapter");

      const std::string ondemand =
          read_file(source_root / "src/formats/json/ondemand.cppm");
      check(ondemand.find("export module reflect.json.ondemand;") !=
                std::string::npos,
            "on-demand module name");
      check(ondemand.find("import reflect.json.scanner") != std::string::npos,
            "on-demand imports scanner");
      check(ondemand.find("import reflect.engine") != std::string::npos,
            "on-demand imports engine");
      check(ondemand.find("import reflect.engine.reflection") !=
                std::string::npos,
            "on-demand imports engine reflection");
      check(ondemand.find("import reflect.json.parser") == std::string::npos,
            "on-demand does not import parser");
      check(ondemand.find("import reflect.json.serializer") ==
                std::string::npos,
            "on-demand does not import serializer");
      check(ondemand.find("import reflect.json.reflect") == std::string::npos,
            "on-demand does not import reflection adapter");
    }};

// @test architecture.formats.are_isolated
[[maybe_unused]] static const registrar test_architecture_formats_are_isolated{
    "architecture.formats.are_isolated", [] {
      std::vector<fs::path> format_dirs;
      std::vector<std::string> format_names;
      std::error_code error;
      const fs::path formats_root = source_root / "src/formats";
      for (fs::directory_iterator it(formats_root, error), end;
           !error && it != end; it.increment(error)) {
        if (!it->is_directory(error)) {
          continue;
        }
        format_dirs.push_back(it->path());
        format_names.push_back(it->path().filename().string());
      }
      check(!format_dirs.empty(), "format directories found");
      for (std::size_t index = 0; index < format_dirs.size(); ++index) {
        const auto modules = files_with_extension(format_dirs[index], ".cppm");
        check(!modules.empty(),
              "format has module units: " + format_dirs[index].string());
        for (const fs::path& path : modules) {
          const std::string text = read_file(path);
          for (std::size_t other = 0; other < format_names.size(); ++other) {
            if (other == index) {
              continue;
            }
            check(text.find("import reflect." + format_names[other]) ==
                      std::string::npos,
                  "format module imports another format: " + path.string());
          }
        }
      }
      for (const fs::path& path :
           files_with_extension(source_root / "src/engine", ".cppm")) {
        const std::string text = read_file(path);
        for (const std::string& name : format_names) {
          check(text.find("import reflect." + name) == std::string::npos,
                "engine module imports a format: " + path.string());
        }
      }
    }};

// @test architecture.json.clean_boundaries
[[maybe_unused]] static const registrar test_architecture_json_clean_boundaries{
    "architecture.json.clean_boundaries", [] {
      const std::string clean =
          read_file(source_root / "src/formats/json/clean.cppm");
      check(clean.find("export module reflect.json.clean;") !=
                std::string::npos,
            "clean module name");
      check(clean.find("import reflect.engine;") != std::string::npos,
            "clean imports engine");
      check(clean.find("import reflect.engine.format;") != std::string::npos,
            "clean imports format options");
      check(clean.find("import reflect.json.parser;") != std::string::npos,
            "clean imports parser");
      check(clean.find("import reflect.json.scanner;") != std::string::npos,
            "clean imports scanner");
      check(clean.find("import reflect.json.serializer;") != std::string::npos,
            "clean imports serializer");
      check(clean.find("import reflect.json;") == std::string::npos,
            "clean does not import the json umbrella");
      check(clean.find("import reflect.json.ondemand") == std::string::npos,
            "clean does not depend on on-demand view");
      check(clean.find("import reflect.json.reflect") == std::string::npos,
            "clean does not depend on json reflection");
    }};

}  // namespace
