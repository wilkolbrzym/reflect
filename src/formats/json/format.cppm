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

// Stream adapter over the deterministic JSON stream framer. The default
// whitespace-delimited framing is used; each framed slice is materialized as
// an engine document and delivered to the sink. Framing and value errors keep
// the stream module's absolute offsets and "/<document-index>" paths.
inline engine::result<std::size_t> format_parse_many(
    const tag&, std::string_view input,
    engine::format::parse_options options,
    reflect::format::document_sink& sink) {
  reflect::json::stream::stream_options stream_options;
  stream_options.value_options = options;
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
    engine::result<engine::document> parsed =
        reflect::json::parser::parse(item.source(), options);
    if (!parsed) {
      engine::error problem = std::move(parsed.error());
      problem.offset += item.offset();
      problem.line = 0;
      problem.column = 0;
      problem.path = "/" + std::to_string(item.index()) +
                     ((problem.path.empty() || problem.path.front() == '/')
                          ? ""
                          : "/") +
                     problem.path;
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
