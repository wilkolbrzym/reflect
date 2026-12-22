module;

#include <concepts>
#include <cstddef>
#include <expected>
#include <string>
#include <type_traits>
#include <string_view>
#include <utility>

export module reflect.json.validate;

import reflect.engine;
import reflect.engine.format;
import reflect.json.clean;
import reflect.json.scanner;
import reflect.json.stream;

export namespace reflect::json {

// One-stop convenience aliases for the deterministic clean toolkit so callers
// can use reflect::json::minify/pretty/canonical/prune/merge/fingerprint/shape
// without importing reflect.json.clean explicitly. The clean namespace remains
// the authoritative implementation.
using pretty_options = clean::pretty_options;
using canonical_options = clean::canonical_options;
using prune_options = clean::prune_options;
using merge_options = clean::merge_options;
using conflict_policy = clean::conflict_policy;
using digest = clean::digest;

// Validate one complete JSON text under `options`. On failure the returned
// error carries absolute byte offset, 1-based line and column, and the exact
// scanner diagnostic.
inline engine::result<void> validate(
    std::string_view input,
    const engine::format::parse_options& options = {}) {
  engine::result<scanner::structural_index> built =
      scanner::build(input, options);
  if (!built) {
    return std::unexpected<engine::error>{std::move(built.error())};
  }
  return engine::result<void>{};
}

// Boolean convenience wrapper over validate(). Allocates the structural tape
// through the scanner; prefer validate() when the diagnostic is needed.
inline bool is_valid(std::string_view input,
                     const engine::format::parse_options& options = {}) {
  return validate(input, options).has_value();
}

// Validate every document in a stream under `options` and return the number
// of documents. On the first error the diagnostic is absolute in the stream
// input and its path starts with the document index: "/<document-index>..."
// for a malformed document or "/<next-document-index>" for a framing error
// before the next value, followed by any nested pointer segments.
inline engine::result<std::size_t> validate_many(
    std::string_view input, const stream::stream_options& options = {}) {
  stream::document_stream documents = stream::parse_many(input, options);
  std::size_t count = 0;
  for (;;) {
    stream::document_stream::next_type next = documents.next();
    if (!next) {
      return std::unexpected<engine::error>{std::move(next.error())};
    }
    if (!*next) {
      break;
    }
    ++count;
  }
  return count;
}

inline engine::result<std::size_t> validate_many(
    std::string_view input, stream::stream_format format,
    const engine::format::parse_options& options = {}) {
  stream::stream_options stream_options;
  stream_options.format = format;
  stream_options.value_options = options;
  return validate_many(input, stream_options);
}

inline bool is_valid_many(
    std::string_view input, const stream::stream_options& options = {}) {
  return validate_many(input, options).has_value();
}

inline bool is_valid_many(std::string_view input, stream::stream_format format,
                          const engine::format::parse_options& options = {}) {
  return validate_many(input, format, options).has_value();
}

inline engine::result<std::string> minify(std::string_view input) {
  return clean::minify(input);
}

inline engine::result<std::string> pretty(std::string_view input) {
  return clean::pretty(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, pretty_options>
inline engine::result<std::string> pretty(std::string_view input,
                                          const Options& options) {
  return clean::pretty(input, options);
}

inline engine::result<std::string> canonical(std::string_view input) {
  return clean::canonical(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, canonical_options>
inline engine::result<std::string> canonical(std::string_view input,
                                             const Options& options) {
  return clean::canonical(input, options);
}

inline engine::result<std::string> prune(std::string_view input) {
  return clean::prune(input);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, prune_options>
inline engine::result<std::string> prune(std::string_view input,
                                         const Options& options) {
  return clean::prune(input, options);
}

inline engine::result<std::string> merge(std::string_view left,
                                         std::string_view right) {
  return clean::merge(left, right);
}

template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, merge_options>
inline engine::result<std::string> merge(std::string_view left,
                                         std::string_view right,
                                         const Options& options) {
  return clean::merge(left, right, options);
}

inline engine::result<digest> fingerprint(std::string_view input) {
  return clean::fingerprint(input);
}

inline engine::result<std::string> shape(std::string_view input) {
  return clean::shape(input);
}

}  // namespace reflect::json
