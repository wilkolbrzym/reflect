module;

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <type_traits>
#include <string_view>
#include <utility>
#include <vector>

export module reflect.json.validate;

import reflect.engine;
import reflect.engine.format;
import reflect.json.clean;
import reflect.json.scanner;
import reflect.json.stream;

namespace reflect::json::validate_detail {

// Validation-only stage 2 over the scanner's stage 1 event stream. It mirrors
// the fast structural indexer's grammar, depth, number, and string checks
// without materializing tokens. A false result falls back to the canonical
// scanner build so every diagnostic keeps its exact offset and message.
inline bool check_events(std::string_view input,
                         const engine::format::parse_options& options,
                         const std::uint32_t* events,
                         std::size_t event_count,
                         const std::uint32_t* closes,
                         std::size_t close_count) noexcept {
  const char* const data = input.data();
  const std::size_t size = input.size();
  const std::uint32_t event_limit = static_cast<std::uint32_t>(event_count);
  const std::uint32_t validation_mask =
      options.validate_utf8 ? (scanner::detail::kEscapedFlag |
                               scanner::detail::kNonAsciiFlag)
                            : scanner::detail::kEscapedFlag;
  constexpr std::size_t kParentCapacity =
      engine::format::hard_max_depth + 2;
  static thread_local std::uint16_t parent_states[kParentCapacity];
  std::uint32_t state = scanner::detail::kRootExpect;
  std::size_t depth = 0;
  std::uint32_t i = 0;
  std::uint32_t close_cursor = 0;
  while (i < event_limit) {
    const std::uint32_t entry = events[i];
    const std::uint32_t pos = entry & scanner::detail::kPositionMask;
    const char c = data[pos];
    if (c == '"') {
      if (close_cursor >= close_count) {
        return false;
      }
      const std::uint32_t close_pos = closes[close_cursor++];
      if (close_pos <= pos) {
        return false;
      }
      ++i;
      const std::uint32_t action = scanner::detail::kStringAction.values[state];
      if (action == scanner::detail::kActionInvalid) {
        return false;
      }
      state = action & 0xFFU;
      if ((entry & validation_mask) != 0) {
        const std::string_view body{
            data + pos + 1,
            static_cast<std::size_t>(close_pos - pos - 1)};
        if (!scanner::detail::validate_string_body_fast(
                body, options.validate_utf8)) {
          return false;
        }
      }
      continue;
    }
    const std::uint16_t action =
        scanner::detail::kByteAction.values[state][static_cast<unsigned char>(c)];
    if (action < 0x10U) {
      state = action;
      ++i;
      continue;
    }
    if (action == scanner::detail::kActionInvalid) {
      return false;
    }
    if (action < 0x300U) {
      const std::uint32_t next = action & 0x0FU;
      const bool object = action >= 0x200U;
      if (depth + 1 > options.max_depth || depth >= kParentCapacity) {
        return false;
      }
      parent_states[depth] = static_cast<std::uint16_t>(next);
      ++depth;
      state = object ? scanner::detail::kObjectFirst
                     : scanner::detail::kArrayFirst;
      ++i;
      continue;
    }
    if (action < 0x400U) {
      if (depth == 0) {
        return false;
      }
      --depth;
      state = parent_states[depth];
      ++i;
      continue;
    }
    const std::uint32_t end =
        i + 1 < event_limit
            ? (events[i + 1] & scanner::detail::kPositionMask)
            : static_cast<std::uint32_t>(size);
    std::uint32_t scalar_end = end;
    while (scalar_end > pos &&
           scanner::detail::is_json_whitespace(data[scalar_end - 1])) {
      --scalar_end;
    }
    scanner::token_kind kind = scanner::token_kind::null_value;
    if (!scanner::detail::classify_scalar_fast(
            data + pos, static_cast<std::size_t>(scalar_end - pos),
            size - pos, kind)) {
      return false;
    }
    state = action & 0x0FU;
    ++i;
  }
  return depth == 0 && state == scanner::detail::kRootDone;
}

inline bool validate_fast(std::string_view input,
                          const engine::format::parse_options& options) noexcept {
  static thread_local std::vector<std::uint32_t> event_storage;
  static thread_local std::vector<std::uint32_t> close_storage;
  const std::size_t event_hint = input.size() / 2 + 256;
  if (event_storage.size() < event_hint) {
    event_storage.resize(event_hint);
  }
  const std::size_t close_hint = input.size() / 8 + 128;
  if (close_storage.size() < close_hint) {
    close_storage.resize(close_hint);
  }
  scanner::detail::stage1_indexer stage1{input.data(), input.size(),
                                         event_storage, close_storage};
  if (!stage1.run()) {
    constexpr std::size_t kRetainLimitFail = std::size_t{1} << 20;
    if (event_storage.capacity() > kRetainLimitFail) {
      std::vector<std::uint32_t>().swap(event_storage);
    }
    if (close_storage.capacity() > kRetainLimitFail) {
      std::vector<std::uint32_t>().swap(close_storage);
    }
    return false;
  }
  const bool ok = check_events(input, options, stage1.events(), stage1.count(),
                               stage1.closes(), stage1.close_count());
  constexpr std::size_t kRetainLimit = std::size_t{1} << 20;
  if (event_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(event_storage);
  }
  if (close_storage.capacity() > kRetainLimit) {
    std::vector<std::uint32_t>().swap(close_storage);
  }
  return ok;
}

}  // namespace reflect::json::validate_detail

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
  if (input.size() <= scanner::detail::kMaxFastInput &&
      !options.allow_trailing &&
      options.duplicates != engine::format::duplicate_keys::reject) {
    engine::format::parse_options effective = options;
    effective.max_depth = engine::format::effective_max_depth(options);
    if (validate_detail::validate_fast(input, effective)) {
      return engine::result<void>{};
    }
  }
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
