module;

#include <concepts>
#include <cstddef>
#include <expected>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

export module reflect.format;

import reflect.engine;
import reflect.engine.format;
import reflect.engine.reflection;

export namespace reflect::format {

using parse_options = engine::format::parse_options;
using duplicate_keys = engine::format::duplicate_keys;
inline constexpr std::size_t hard_max_depth = engine::format::hard_max_depth;
using engine::format::effective_max_depth;
using engine::format::format_frontend;
using engine::format::is_format_frontend_v;

// Abstract callback used by the optional format_parse_many hook. Each parsed
// document is delivered in stream order; returning an error stops the stream
// and propagates that error to the parse_many caller.
class document_sink {
 public:
  document_sink() = default;
  document_sink(const document_sink&) = delete;
  document_sink& operator=(const document_sink&) = delete;
  virtual ~document_sink() = default;
  virtual engine::result<void> consume(const engine::document& document) = 0;
};

// Optional ADL hook: format_validate(const Tag&, string_view, parse_options)
// returning engine::result<void>. When absent, validate<Format> falls back to
// parse<Format> and discards the document.
template <class Format>
concept native_validate_format =
    format_frontend<Format> &&
    requires(const Format& tag, std::string_view input, parse_options options) {
      { format_validate(tag, input, options) } ->
          std::same_as<engine::result<void>>;
    };

// Optional ADL hook: format_parse_many(const Tag&, string_view, parse_options,
// document_sink&) returning engine::result<std::size_t>.
template <class Format>
concept stream_format =
    format_frontend<Format> &&
    requires(const Format& tag, std::string_view input, parse_options options,
             document_sink& sink) {
      { format_parse_many(tag, input, options, sink) } ->
          std::same_as<engine::result<std::size_t>>;
    };

namespace detail {

template <class Format>
  requires format_frontend<Format>
constexpr std::string_view traits_name() {
  return engine::format::format_name<Format>();
}

template <class Format>
constexpr std::string_view traits_name() {
  return {};
}

template <class Format>
  requires native_validate_format<Format>
engine::result<void> call_format_validate(const Format& tag,
                                          std::string_view input,
                                          parse_options options) {
  return format_validate(tag, input, options);
}

template <class Format>
  requires stream_format<Format>
engine::result<std::size_t> call_format_parse_many(const Format& tag,
                                                   std::string_view input,
                                                   parse_options options,
                                                   document_sink& sink) {
  return format_parse_many(tag, input, options, sink);
}

// Optional constexpr capability declaration:
//   constexpr bool format_supports_ondemand(const Tag&) noexcept;
// It advertises that a format-specific on-demand module exists; the generic
// facade does not wrap on-demand documents yet.
template <class Format>
  requires requires(const Format& tag) {
    { format_supports_ondemand(tag) } -> std::convertible_to<bool>;
  }
constexpr bool ondemand_declared() {
  return static_cast<bool>(format_supports_ondemand(Format{}));
}

template <class Format>
constexpr bool ondemand_declared() {
  return false;
}

}  // namespace detail

template <class Format>
concept ondemand_format =
    format_frontend<Format> && detail::ondemand_declared<Format>();

// Compile-time description of a format tag. Capabilities are derived from the
// ADL hooks found for Format; there is no runtime probing or auto-detection.
template <class Format>
struct format_traits {
  using tag_type = Format;

  static constexpr bool frontend = format_frontend<Format>;
  static constexpr bool parse = frontend;
  static constexpr bool stringify = frontend;
  static constexpr bool validate = frontend;
  static constexpr bool parse_typed = frontend;
  static constexpr bool stringify_typed = frontend;
  static constexpr bool native_validate = native_validate_format<Format>;
  static constexpr bool stream = stream_format<Format>;
  static constexpr bool ondemand = ondemand_format<Format>;

  // Evals to the ADL format_name hook; constexpr-evaluable when the hook is
  // constexpr. Empty for a type that is not a format frontend.
  static constexpr std::string_view name() {
    return detail::traits_name<Format>();
  }
};

// Parse input into the format-neutral document model. The format is chosen
// explicitly by the caller-supplied tag type; there is no content sniffing.
template <format_frontend Format>
engine::result<engine::document> parse(std::string_view input,
                                       parse_options options = {}) {
  return engine::format::parse<Format>(input, options);
}

// Parse and convert directly into a reflected C++ type.
template <class T, format_frontend Format>
engine::result<T> parse_typed(std::string_view input,
                              parse_options options = {}) {
  return engine::format::parse_typed<Format, T>(input, options);
}

// Serialize a format-neutral document through the selected format.
template <format_frontend Format>
std::string stringify(const engine::document& document) {
  return engine::format::stringify_document<Format>(document);
}

// Convert a C++ value to a document and serialize it through the format.
template <class T, format_frontend Format>
std::string stringify_typed(const T& value) {
  return engine::format::stringify<Format>(value);
}

// Validate input under the selected format. Formats with a native
// format_validate hook use it; others parse and discard the document. On
// failure the returned error matches the format frontend error contract.
template <format_frontend Format>
engine::result<void> validate(std::string_view input,
                              parse_options options = {}) {
  if constexpr (native_validate_format<Format>) {
    const Format tag{};
    return detail::call_format_validate(tag, input, options);
  } else {
    engine::result<engine::document> parsed =
        engine::format::parse<Format>(input, options);
    if (!parsed) {
      return std::unexpected<engine::error>{std::move(parsed.error())};
    }
    return engine::result<void>{};
  }
}

// Boolean convenience wrapper over validate().
template <format_frontend Format>
bool is_valid(std::string_view input, parse_options options = {}) {
  return validate<Format>(input, options).has_value();
}

// Parse a sequence of documents through the optional format_parse_many hook.
// Returned errors are format-frontend errors in absolute input coordinates.
template <stream_format Format>
engine::result<std::size_t> parse_many(std::string_view input,
                                       document_sink& sink,
                                       parse_options options = {}) {
  const Format tag{};
  return detail::call_format_parse_many(tag, input, options, sink);
}

// Format name advertised by the ADL hook.
template <format_frontend Format>
constexpr std::string_view format_name() {
  return format_traits<Format>::name();
}

}  // namespace reflect::format
