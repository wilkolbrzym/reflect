#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <print>
#include <string>
#include <string_view>

import reflect;

int main(int argc, char** argv) {
  std::filesystem::path base =
      std::filesystem::temp_directory_path() / "reflect_io_example";
  if (argc > 1) {
    base = std::filesystem::path{argv[1]};
  }
  std::error_code error;
  std::filesystem::remove_all(base, error);
  std::filesystem::create_directories(base, error);

  const std::filesystem::path input_path = base / "input.json";
  const std::filesystem::path output_path = base / "output.json";
  const std::filesystem::path text_path = base / "notes.txt";
  const std::filesystem::path copy_path = base / "copy.txt";

  auto written = reflect::json::io::write_text_file(
      input_path, R"({"name":"Alice","tags":["c++","simd"]})");
  if (!written) {
    std::println(stderr, "{}", written.error().message);
    return 1;
  }

  reflect::json::parse_options options;
  options.max_depth = 128;
  auto doc = reflect::json::io::parse_file(input_path, options);
  if (!doc) {
    std::println(stderr, "{}", doc.error().message);
    return 1;
  }
  auto name = reflect::json::get<std::string>(*doc, "name");
  if (!name) {
    return 1;
  }
  std::println("name={}", *name);

  reflect::json::write_options write;
  write.pretty = true;
  write.sort_keys = true;
  auto saved = reflect::json::io::write_file(output_path, *doc, write);
  if (!saved) {
    return 1;
  }
  auto saved_text = reflect::json::io::read_text_file(output_path);
  if (!saved_text) {
    return 1;
  }
  std::println("saved={}", *saved_text);

  auto text = reflect::json::io::write_text_file(text_path, std::string_view{"raw bytes\n"});
  if (!text) {
    return 1;
  }
  auto raw = reflect::json::io::read_text_file(text_path);
  if (!raw) {
    return 1;
  }
  auto copied = reflect::json::io::write_text_file(copy_path, *raw);
  if (!copied) {
    return 1;
  }
  std::println("raw_len={}", raw->size());

  auto missing = reflect::json::io::read_text_file(base / "missing.json");
  if (missing || missing.error().code != reflect::engine::error_code::custom) {
    return 1;
  }
  std::println("missing_code={}",
               reflect::engine::error_code_name(missing.error().code));

  std::filesystem::remove_all(base, error);
  return 0;
}
