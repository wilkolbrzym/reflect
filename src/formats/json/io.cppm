module;

#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <limits>
#include <new>
#include <stdexcept>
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

// Maximum byte count accepted by read_text_file and parse_file by default.
// Engine documents and scanner/parser offsets use 32-bit byte offsets, so
// inputs above this bound cannot be represented regardless of available
// memory. Callers may pass a smaller limit to read_text_file/parse_file.
inline constexpr std::size_t max_text_file_bytes =
    std::numeric_limits<std::uint32_t>::max();

namespace detail {

inline engine::error io_error(std::string message) {
  return engine::error{0, std::move(message), engine::error_code::custom, 0, 0,
                       {}};
}

inline std::string read_path_label(const std::filesystem::path& path,
                                   const std::string& name) {
  if (!name.empty() || path.empty()) {
    return name;
  }
  return path.string();
}

inline engine::error io_allocation_failure_error(
    const std::filesystem::path& path,
    const std::string& name) noexcept {
  try {
    return io_error("failed to allocate memory while reading file '" +
                    read_path_label(path, name) + "'");
  } catch (...) {
    return io_error("out of memory");
  }
}

inline engine::error io_content_too_large_error(
    const std::filesystem::path& path,
    const std::string& name) noexcept {
  try {
    return io_error("content too large for file '" +
                    read_path_label(path, name) + "'");
  } catch (...) {
    return io_error("out of memory");
  }
}

}  // namespace detail

// Read an entire regular file as binary bytes. No newline translation or
// trimming is performed. Missing files, directories, non-regular files
// (devices, pipes, sockets), files larger than max_bytes, and read or
// allocation failures return engine::error_code::custom with a descriptive
// message; the result-based API never propagates allocation exceptions.
inline engine::result<std::string> read_text_file(
    const std::filesystem::path& path,
    std::size_t max_bytes = max_text_file_bytes) {
  std::string name;
  try {
    name = path.string();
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
  if (status.type() != std::filesystem::file_type::regular) {
    return std::unexpected<engine::error>{
        detail::io_error("not a regular file: '" + name + "'")};
  }
  std::error_code size_error;
  const std::uintmax_t size = std::filesystem::file_size(path, size_error);
  if (size_error == std::errc::no_such_file_or_directory) {
    return std::unexpected<engine::error>{
        detail::io_error("file does not exist: '" + name + "'")};
  }
  if (size_error) {
    return std::unexpected<engine::error>{detail::io_error(
        "cannot access file '" + name + "': " + size_error.message())};
  }
  if (size > static_cast<std::uintmax_t>(max_bytes)) {
    return std::unexpected<engine::error>{
        detail::io_error("content too large for file '" + name + "'")};
  }
  std::ifstream input(path, std::ios::binary);
  if (!input.is_open()) {
    return std::unexpected<engine::error>{
        detail::io_error("cannot open file '" + name + "' for reading")};
  }
  try {
    std::string content;
    const std::size_t expected = static_cast<std::size_t>(size);
    constexpr std::size_t stream_limit = static_cast<std::size_t>(
        std::numeric_limits<std::streamsize>::max());
    if (expected != 0 && expected <= stream_limit) {
      content.resize(expected);
      input.read(content.data(), static_cast<std::streamsize>(expected));
      const std::streamsize count = input.gcount();
      if (count > 0) {
        const std::size_t got = static_cast<std::size_t>(count);
        if (got < expected) {
          content.resize(got);
        }
      } else {
        content.clear();
      }
    } else {
      content.reserve(expected);
    }
    if (input.bad()) {
      return std::unexpected<engine::error>{
          detail::io_error("failed while reading file '" + name + "'")};
    }
    if (!input.eof()) {
      char buffer[8192];
      while (input) {
        input.read(buffer, static_cast<std::streamsize>(sizeof(buffer)));
        const std::streamsize count = input.gcount();
        if (count > 0) {
          const std::size_t chunk = static_cast<std::size_t>(count);
          if (chunk > max_bytes - content.size()) {
            return std::unexpected<engine::error>{
                detail::io_error("content too large for file '" + name + "'")};
          }
          content.append(buffer, chunk);
        }
        if (input.bad()) {
          return std::unexpected<engine::error>{
              detail::io_error("failed while reading file '" + name + "'")};
        }
        if (input.eof()) {
          break;
        }
      }
    }
    if (!input.eof() && input.fail()) {
      return std::unexpected<engine::error>{
          detail::io_error("failed while reading file '" + name + "'")};
    }
    return content;
  } catch (const std::bad_alloc&) {
    return std::unexpected<engine::error>{
        detail::io_allocation_failure_error(path, name)};
  } catch (const std::length_error&) {
    return std::unexpected<engine::error>{
        detail::io_content_too_large_error(path, name)};
  }
  } catch (const std::bad_alloc&) {
    return std::unexpected<engine::error>{
        detail::io_allocation_failure_error(path, name)};
  } catch (const std::length_error&) {
    return std::unexpected<engine::error>{
        detail::io_content_too_large_error(path, name)};
  }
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
    const std::filesystem::path& path, const parse_options& options = {},
    std::size_t max_bytes = max_text_file_bytes) {
  engine::result<std::string> content = read_text_file(path, max_bytes);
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
