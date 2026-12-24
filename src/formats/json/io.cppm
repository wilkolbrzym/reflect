module;

#include <cstddef>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

export module reflect.json.io;

import reflect.engine;
import reflect.engine.format;
import reflect.json.parser;
import reflect.json.serializer;

export namespace reflect::json::io {

using parse_options = engine::format::parse_options;
using write_options = reflect::json::write_options;
using owning_document = engine::document;

namespace detail {

inline engine::error io_error(std::string message) {
  return engine::error{0, std::move(message), engine::error_code::custom, 0, 0,
                       {}};
}

}  // namespace detail

// Read an entire file as binary bytes. No newline translation or trimming is
// performed. Missing files, directories, and read failures return
// engine::error_code::custom with a descriptive message.
inline engine::result<std::string> read_text_file(
    const std::filesystem::path& path) {
  const std::string name = path.string();
  if (path.empty()) {
    return std::unexpected<engine::error>{
        detail::io_error("file does not exist: '" + name + "'")};
  }
  if (name.find('\0') != std::string::npos) {
    return std::unexpected<engine::error>{detail::io_error(
        "cannot access file '" + name + "': path contains a NUL byte")};
  }
  std::error_code error;
  const std::filesystem::file_status status =
      std::filesystem::status(path, error);
  if (error == std::errc::no_such_file_or_directory) {
    return std::unexpected<engine::error>{
        detail::io_error("file does not exist: '" + name + "'")};
  }
  if (error) {
    return std::unexpected<engine::error>{detail::io_error(
        "cannot access file '" + name + "': " + error.message())};
  }
  if (status.type() == std::filesystem::file_type::not_found ||
      !std::filesystem::exists(status)) {
    return std::unexpected<engine::error>{
        detail::io_error("file does not exist: '" + name + "'")};
  }
  if (std::filesystem::is_directory(status)) {
    return std::unexpected<engine::error>{
        detail::io_error("path is a directory: '" + name + "'")};
  }
  std::ifstream input(path, std::ios::binary);
  if (!input.is_open()) {
    return std::unexpected<engine::error>{
        detail::io_error("cannot open file '" + name + "' for reading")};
  }
  std::string content;
  char buffer[8192];
  while (input) {
    input.read(buffer, static_cast<std::streamsize>(sizeof(buffer)));
    const std::streamsize count = input.gcount();
    if (count > 0) {
      content.append(buffer, static_cast<std::size_t>(count));
    }
    if (input.bad()) {
      return std::unexpected<engine::error>{
          detail::io_error("failed while reading file '" + name + "'")};
    }
    if (input.eof()) {
      break;
    }
  }
  if (!input.eof() && input.fail()) {
    return std::unexpected<engine::error>{
        detail::io_error("failed while reading file '" + name + "'")};
  }
  return content;
}

// Write bytes exactly as provided, truncating any existing file. The file is
// opened in binary mode so no newline translation occurs.
inline engine::result<void> write_text_file(const std::filesystem::path& path,
                                            std::string_view content) {
  const std::string name = path.string();
  if (path.empty()) {
    return std::unexpected<engine::error>{
        detail::io_error("cannot open file '" + name + "' for writing")};
  }
  if (name.find('\0') != std::string::npos) {
    return std::unexpected<engine::error>{detail::io_error(
        "cannot open file '" + name + "' for writing: path contains a NUL "
        "byte")};
  }
  if (content.size() >
      static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
    return std::unexpected<engine::error>{
        detail::io_error("content too large for file '" + name + "'")};
  }
  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!output.is_open()) {
    return std::unexpected<engine::error>{
        detail::io_error("cannot open file '" + name + "' for writing")};
  }
  if (!content.empty()) {
    output.write(content.data(),
                 static_cast<std::streamsize>(content.size()));
  }
  output.flush();
  if (!output) {
    return std::unexpected<engine::error>{
        detail::io_error("failed while writing file '" + name + "'")};
  }
  output.close();
  if (!output) {
    return std::unexpected<engine::error>{
        detail::io_error("failed while closing file '" + name + "'")};
  }
  return {};
}

// Read, parse, and return an owning document. File system failures use
// engine::error_code::custom; JSON syntax and option failures are reported
// exactly as reflect::json::parser::parse reports them.
inline engine::result<owning_document> parse_file(
    const std::filesystem::path& path, const parse_options& options = {}) {
  engine::result<std::string> content = read_text_file(path);
  if (!content) {
    return std::unexpected<engine::error>{std::move(content.error())};
  }
  engine::result<owning_document> parsed =
      reflect::json::parser::parse(*content, options);
  if (!parsed) {
    return std::unexpected<engine::error>{std::move(parsed.error())};
  }
  return parsed;
}

// Serialize a document with write_options and write the exact bytes to path.
inline engine::result<void> write_file(const std::filesystem::path& path,
                                       const engine::document& doc,
                                       const write_options& options = {}) {
  return write_text_file(path, reflect::json::stringify(doc, options));
}

// Serialize a value with write_options and write the exact bytes to path.
inline engine::result<void> write_file(const std::filesystem::path& path,
                                       const engine::value& root,
                                       const write_options& options = {}) {
  return write_text_file(path, reflect::json::stringify(root, options));
}

}  // namespace reflect::json::io
