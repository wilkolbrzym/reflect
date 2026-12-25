module;

#include <concepts>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <utility>

export module reflect.json.format;

import reflect.engine;
import reflect.engine.format;
import reflect.format;
import reflect.json.ondemand;
import reflect.json.parser;
import reflect.json.serializer;
import reflect.json.stream;
import reflect.json.validate;

export namespace reflect::json {

struct tag {};

inline constexpr tag frontend{};

inline constexpr std::string_view format_name(const tag&) noexcept {
  return "json";
}

inline engine::result<engine::document> format_parse(
    const tag&, std::string_view input,
    engine::format::parse_options options) {
  return reflect::json::parser::parse(input, options);
}

inline std::string format_stringify(const tag&,
                                    const engine::document& document) {
  return reflect::json::stringify(document);
}

inline engine::result<void> format_validate(
    const tag&, std::string_view input,
    engine::format::parse_options options) {
  return reflect::json::validate(input, options);
}

inline constexpr bool format_supports_ondemand(const tag&) noexcept {
  return true;
}

// On-demand adapter over reflect.json.ondemand. The lazy document borrows the
// caller input; valid(), input(), type(), root(), and checked accessors keep
// the on-demand module's exact semantics. Errors, offsets, line/column, and
// paths are returned unchanged.
inline engine::result<reflect::json::ondemand::document>
format_ondemand_parse(const tag&, std::string_view input,
                      engine::format::parse_options options) {
  return reflect::json::ondemand::parse(input, options);
}

// Typed on-demand adapter over reflect::json.ondemand::parse<T>. Delegation
// keeps direct typed-read fallbacks, checked conversion errors, the
// string_view compatibility specialization, and string_view-member rejection.
template <class T>
engine::result<T> format_ondemand_parse_typed(
    const tag&, std::string_view input,
    engine::format::parse_options options) {
  return reflect::json::ondemand::parse<T>(input, options);
}

// Stream adapter over the deterministic JSON stream framer. Each framed slice
// is materialized as an engine document and delivered to the sink. Framing and
// value errors keep the stream module's absolute offsets and
// "/<document-index>" paths; unknown generic framing values fail
// deterministically before framing starts.
inline engine::result<std::size_t> format_parse_many(
    const tag&, std::string_view input,
    const reflect::format::stream_options& options,
    reflect::format::document_sink& sink) {
  reflect::json::stream::stream_options stream_options;
  stream_options.value_options = options.value_options;
  switch (options.framing) {
    case reflect::format::stream_framing::whitespace_delimited:
      stream_options.format =
          reflect::json::stream::stream_format::whitespace_delimited;
      break;
    case reflect::format::stream_framing::newline_delimited:
      stream_options.format =
          reflect::json::stream::stream_format::newline_delimited;
      break;
    case reflect::format::stream_framing::comma_delimited:
      stream_options.format =
          reflect::json::stream::stream_format::comma_delimited;
      break;
    case reflect::format::stream_framing::comma_delimited_array:
      stream_options.format =
          reflect::json::stream::stream_format::comma_delimited_array;
      break;
    case reflect::format::stream_framing::record_sequence:
      stream_options.format =
          reflect::json::stream::stream_format::json_sequence;
      break;
    default: {
      engine::error problem{0, "unknown stream framing",
                            engine::error_code::custom};
      problem.path = "/0";
      engine::locate_error(input, problem);
      return std::unexpected<engine::error>{std::move(problem)};
    }
  }
  reflect::json::stream::document_stream documents =
      reflect::json::stream::parse_many(input, stream_options);
  std::size_t count = 0;
  for (;;) {
    reflect::json::stream::document_stream::next_type next = documents.next();
    if (!next) {
      return std::unexpected<engine::error>{std::move(next.error())};
    }
    if (!*next) {
      break;
    }
    const reflect::json::stream::stream_document& item = **next;
    engine::result<engine::document> parsed = reflect::json::parser::parse(
        item.source(), options.value_options);
    if (!parsed) {
      engine::error problem = std::move(parsed.error());
      problem.offset += item.offset();
      problem.line = 0;
      problem.column = 0;
      std::string path = "/" + std::to_string(item.index());
      if (!problem.path.empty()) {
        if (problem.path.front() != '/') {
          path += '/';
        }
        path += problem.path;
      }
      problem.path = std::move(path);
      engine::locate_error(input, problem);
      return std::unexpected<engine::error>{std::move(problem)};
    }
    engine::result<void> consumed = sink.consume(*parsed);
    if (!consumed) {
      return std::unexpected<engine::error>{std::move(consumed.error())};
    }
    ++count;
  }
  return count;
}

}  // namespace reflect::json
