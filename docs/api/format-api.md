# Unified format API reference

Module: `reflect.format` (`import reflect.format;`). Namespace:
`reflect::format`. Exported by the `reflect` umbrella module. Experimental
project API.

`reflect.format` is the single public entry point for format-independent
parse, stringify, validation, typed conversion, lazy on-demand parsing, and
multi-document streaming with explicit framing options. It is built on the
format frontend ADL contract in `reflect.engine.format` and contains no
format-specific syntax. The concrete format is always selected at compile time
by naming its tag type explicitly:

```cpp
result<document> doc = reflect::format::parse<reflect::json::tag>(input);
std::string text =
    reflect::format::stringify<reflect::json::tag>(*doc);
```

There is no content sniffing, file-extension dispatch, or runtime format
selection. A call site that needs a different format names a different tag
type (for example `reflect::json::tag` today and `reflect::<name>::tag` for a
future format). A format opt-in is purely the existence of the ADL hooks
described below, so no engine template specialization is required.

## Unified types and options

`reflect::format` re-exports the shared contract types from
`reflect.engine.format`:

```cpp
using parse_options = engine::format::parse_options;
using duplicate_keys = engine::format::duplicate_keys;
inline constexpr std::size_t hard_max_depth = engine::format::hard_max_depth;
using engine::format::effective_max_depth;
using engine::format::format_frontend;
using engine::format::is_format_frontend_v;
```

`parse_options`, `duplicate_keys`, depth clamping, and the error/result model
are unchanged; see [core/format.md](core/format.md) and
[core/engine.md](core/engine.md). Every generic entry point forwards
`parse_options` unchanged to the format frontend.

The format-neutral stream framing contract is defined in `reflect.format`:

```cpp
enum class stream_framing : std::uint8_t {
  whitespace_delimited,
  newline_delimited,
  comma_delimited,
  comma_delimited_array,
  record_sequence,
};

struct stream_options {
  stream_framing framing = stream_framing::whitespace_delimited;
  parse_options value_options{};
};
```

`whitespace_delimited` separates documents with space, tab, LF, or CR;
`newline_delimited` yields one document per line and skips blank lines;
`comma_delimited` separates documents with single commas;
`comma_delimited_array` yields the elements of one array as documents; and
`record_sequence` is the RFC 7464-style `0x1E` record-separator sequence.
`value_options` is applied to each framed document. A format maps the modes it
supports to its native framer and rejects unsupported or unknown modes
deterministically; the facade introduces no heuristics or content sniffing.

`document` and `result<T>` are `reflect::engine::document` and
`reflect::engine::result<T>`. Parse and conversion failures are returned as
`reflect::engine::error` values and never thrown.

## Capabilities and concepts

```cpp
template <class Format>
struct format_traits {
  using tag_type = Format;
  static constexpr bool frontend;
  static constexpr bool parse;
  static constexpr bool stringify;
  static constexpr bool validate;
  static constexpr bool parse_typed;
  static constexpr bool stringify_typed;
  static constexpr bool native_validate;
  static constexpr bool stream;
  static constexpr bool ondemand;
  static constexpr std::string_view name();
};

template <class Format> concept native_validate_format;
template <class Format> concept stream_format;
template <class Format> concept ondemand_format;
template <class T, class Format> concept ondemand_typed_format;

template <class Document> concept ondemand_document;

template <class Format>
  requires ondemand_format<Format>
using ondemand_document_t = /* format_ondemand_parse result document */;
```

- `frontend` is `reflect::engine::format::format_frontend<Format>`.
- `parse`, `stringify`, `validate`, `parse_typed`, and `stringify_typed` are
  true for every format frontend. Generic validation always exists: it uses a
  native hook when present and otherwise parses and discards the document.
- `native_validate` is true when the optional
  `format_validate(const Tag&, std::string_view, parse_options)` hook is
  present with the exact `engine::result<void>` payload.
- `stream` is true when the optional `format_parse_many(...)` hook is present
  with the `reflect::format::stream_options` signature below, and is the
  constraint for generic `parse_many`.
- `ondemand` is true when the format declares
  `constexpr bool format_supports_ondemand(const Tag&)` returning true and
  provides the `format_ondemand_parse` hook returning
  `engine::result<Document>` where `Document` satisfies `ondemand_document`.
  The declaration alone is not enough: the hook must be callable.
- `ondemand_document<Document>` requires a move-constructible lazy document
  with `valid() -> bool`, `input() -> string_view`, and
  `type() -> engine::kind`. `ondemand_document_t<Format>` names the concrete
  document type produced by the format hook.
- `ondemand_typed_format<T, Format>` additionally requires the optional
  `format_ondemand_parse_typed<T>` hook returning `engine::result<T>`.
- `name()` calls the ADL `format_name` hook. It is constexpr-evaluable when
  that hook is constexpr (as it is for `reflect::json::tag`) and returns empty
  for a type that is not a format frontend.

Capabilities are derived at compile time from ADL hook lookup and the
capability declaration. There is no runtime probing. A type that is not a
format frontend has `frontend == false` and all capability flags false;
`format_traits` does not hard-error when queried for such a type.

## Generic entry points

```cpp
template <format_frontend Format>
engine::result<engine::document> parse(
    std::string_view input, parse_options options = {});

template <class T, format_frontend Format>
engine::result<T> parse_typed(
    std::string_view input, parse_options options = {});

template <ondemand_format Format>
engine::result<ondemand_document_t<Format>> parse_ondemand(
    std::string_view input, parse_options options = {});

template <class T, ondemand_typed_format<T> Format>
engine::result<T> parse_ondemand_typed(
    std::string_view input, parse_options options = {});

template <format_frontend Format>
std::string stringify(const engine::document& document);

template <class T, format_frontend Format>
std::string stringify_typed(const T& value);

template <format_frontend Format>
engine::result<void> validate(
    std::string_view input, parse_options options = {});

template <format_frontend Format>
bool is_valid(std::string_view input, parse_options options = {});

template <stream_format Format>
engine::result<std::size_t> parse_many(
    std::string_view input, document_sink& sink,
    const stream_options& options);

template <stream_format Format>
engine::result<std::size_t> parse_many(
    std::string_view input, document_sink& sink,
    parse_options options = {});

template <format_frontend Format>
constexpr std::string_view format_name();
```

- `parse<Format>` constructs a default `Format` tag and calls the
  `format_parse` ADL hook with the complete `parse_options` value. Errors keep
  the frontend's `offset`, `code`, `line`, `column`, `path`, and `message`.
- `parse_typed<T, Format>` parses a document and converts it with
  `engine::from_document<T>`. Parse errors keep their byte location; conversion
  errors carry the reflection layer's code and path. The `static_assert` that
  rejects `std::string_view` members (including inherited members) matches
  `reflect::engine::format::parse_typed`.
- `parse_ondemand<Format>` calls `format_ondemand_parse` and returns the
  format's lazy document type unchanged. Errors, offsets, line/column, paths,
  and the document's input-borrowing lifetime contract are the hook's. The
  returned document exposes format-specific lazy accessors in its own module;
  the facade requires only `ondemand_document`.
- `parse_ondemand_typed<T, Format>` calls the optional
  `format_ondemand_parse_typed<T>` hook and returns its result unchanged.
  Formats that do not provide the typed hook fail the
  `ondemand_typed_format<T, Format>` constraint at compile time.
- `stringify<Format>` calls the `format_stringify` ADL hook on a document.
- `stringify_typed<T, Format>` converts a C++ value with `engine::to_document`
  and then serializes it through the format. Conversion exceptions (for
  example an unlisted named enum value) are not caught here, matching
  `engine::format::stringify`; use `engine::try_to_document` for the fallible
  conversion path.
- `validate<Format>` validates one input under the selected format. If
  `native_validate_format<Format>` holds, it calls the `format_validate` hook
  and returns its result unchanged. Otherwise it calls `parse<Format>` and
  discards the document, returning the same error. A successful validation
  returns `result<void>` with no payload. `is_valid<Format>` is the boolean
  wrapper over `validate<Format>`; it does not allocate a document when the
  format provides a native hook.
- `parse_many<Format>` is constrained by `stream_format<Format>` and calls the
  `format_parse_many` hook. The `stream_options` overload forwards the
  requested framing mode and `value_options` unchanged; the `parse_options`
  overload preserves the historical default by selecting
  `stream_framing::whitespace_delimited` and forwarding the options as
  `value_options`. Both return the number of documents delivered to the sink.
  A framing or value error is returned in absolute input coordinates; a sink
  error stops the stream and is returned unchanged.
- `format_name<Format>()` returns the format name from the ADL hook.

`format_name<Format>()` and `format_traits<Format>::name()` are template
functions; for a non-constexpr `format_name` hook they are still callable at
runtime, they just cannot be used in a constant expression.

## `document_sink`

```cpp
class document_sink {
 public:
  document_sink() = default;
  document_sink(const document_sink&) = delete;
  document_sink& operator=(const document_sink&) = delete;
  virtual ~document_sink() = default;
  virtual engine::result<void> consume(const engine::document& document) = 0;
};
```

The sink receives each parsed document in stream order while the document is
alive. Returning an error from `consume` stops `parse_many` and propagates that
error to the caller. Sinks are synchronous; `parse_many` does not retain the
sink or any document after returning.

## Format opt-in and JSON adapter

A format opts into the unified facade by providing the three mandatory hooks
from the frontend contract in its own namespace:

```cpp
std::string_view format_name(const Tag&);
reflect::engine::result<reflect::engine::document> format_parse(
    const Tag&, std::string_view, reflect::engine::format::parse_options);
std::string format_stringify(
    const Tag&, const reflect::engine::document&);
```

To expose additional capabilities, the format's namespace provides the
optional hooks with these exact signatures:

```cpp
reflect::engine::result<void> format_validate(
    const Tag&, std::string_view, reflect::engine::format::parse_options);

reflect::engine::result<std::size_t> format_parse_many(
    const Tag&, std::string_view,
    const reflect::format::stream_options&,
    reflect::format::document_sink&);

reflect::engine::result<Document> format_ondemand_parse(
    const Tag&, std::string_view,
    reflect::engine::format::parse_options);
// Document satisfies reflect::format::ondemand_document.

template <class T>
reflect::engine::result<T> format_ondemand_parse_typed(
    const Tag&, std::string_view,
    reflect::engine::format::parse_options);

constexpr bool format_supports_ondemand(const Tag&) noexcept;
```

`reflect.json.format` (`src/formats/json/format.cppm`) provides the JSON
adapter. It defines `reflect::json::tag` and the inline constexpr value
`reflect::json::frontend`, and implements all hooks above:

- `format_parse` delegates to `reflect::json::parser::parse`, so
  `validate<json::tag>` and `parse<json::tag>` use the same options and error
  contract as the existing JSON APIs.
- `format_stringify` delegates to `reflect::json::stringify(document)`.
- `format_validate` delegates to `reflect::json::validate`, preserving the
  scanner-based validation contract (including the fact that it does not
  reject out-of-range numeric exponents that the DOM parser rejects).
- `format_ondemand_parse` delegates to `reflect::json::ondemand::parse`;
  `parse_ondemand<json::tag>` therefore returns
  `reflect::json::ondemand::document` with identical validation, error,
  offset, line/column, duplicate-policy, and input-borrowing semantics.
  `format_ondemand_parse_typed<T>` delegates to
  `reflect::json::ondemand::parse<T>`, preserving direct typed reads, checked
  conversion errors, the `string_view` compatibility specialization, and
  `string_view`-member rejection. The existing `reflect.json.ondemand` APIs
  are unchanged.
- `format_parse_many` maps every generic `stream_framing` value to the
  corresponding `reflect::json::stream::stream_format`:
  `whitespace_delimited`, `newline_delimited`, `comma_delimited`,
  `comma_delimited_array`, and `record_sequence` -> `json_sequence`. It
  forwards `value_options`, materializes each framed value as an
  `engine::document`, and delivers it to the sink. Framing and value errors
  keep `reflect.json.stream`'s absolute offsets and `/<document-index>` paths;
  sink errors propagate unchanged. A `stream_framing` value outside the enum
  fails deterministically with `error_code::custom`, message
  `"unknown stream framing"`, offset `0`, located line/column, and path `"/0"`.
- `format_supports_ondemand` returns true because `reflect.json.ondemand`
  provides format-specific on-demand access.

JSON-specific modules (`scanner`, `clean`, `ondemand`, `stream`, `validate`,
`builder`, `io`, `patch`, `reflect`) remain unchanged and authoritative for
their own entry points. The unified facade is additive and does not replace
them.

Future formats follow the same pattern under `src/formats/<name>/`: define a
default-constructible tag in `reflect::<name>`, provide the mandatory hooks,
and add only the optional hooks that match their supported capabilities. A
format that provides only the mandatory hooks automatically gets `parse`,
`parse_typed`, `stringify`, `stringify_typed`, parse-backed `validate`/
`is_valid`, and `format_name`; `native_validate`, `stream`, `ondemand`, and
`ondemand_typed` remain false. A format opting into `parse_many` maps each
supported `stream_framing` mode explicitly and rejects unsupported or unknown
modes; a format opting into on-demand access declares
`format_supports_ondemand` true and provides `format_ondemand_parse` (plus
`format_ondemand_parse_typed<T>` for typed access). Format modules should not
require the facade to be imported except for the optional hook parameter types
(`reflect::format::document_sink`, `reflect::format::stream_options`, and
`reflect::format::stream_framing`).

## Lifetime, ownership, and thread safety

- `parse` and `parse_typed` return owning values; `document` is move-only and
  `parse_typed` rejects `std::string_view` members because the parsed document
  is temporary.
- `parse_ondemand` returns the format's lazy document, which borrows the caller
  input; keep the input alive and unmoved for the document's lifetime, as
  documented by the format's on-demand API. `parse_ondemand_typed<T>` returns
  an owning `T` except where the format explicitly documents a borrowed
  result such as JSON's top-level `std::string_view` specialization; the JSON
  adapter preserves those existing lifetime rules unchanged.
- `stringify` and `stringify_typed` do not retain references to their inputs.
- `parse_many` delivers each `const engine::document&` to `consume` for the
  duration of that call; a sink that needs to keep a document must copy values
  into its own storage or convert them before returning.
- The facade is stateless. Thread safety is determined by the format hooks;
  tag types are expected to be cheap, stateless, and const. Multiple threads
  may call generic entry points concurrently with immutable inputs and
  independent sinks.

## JSON capability summary

| Capability | JSON value | Source |
| --- | --- | --- |
| `frontend` | true | `reflect.json.format` |
| `parse` | true | `format_parse` -> `parser::parse` |
| `stringify` | true | `format_stringify` -> `json::stringify` |
| `validate` | true | parse-backed or `format_validate` |
| `native_validate` | true | `format_validate` -> `json::validate` |
| `parse_typed` / `stringify_typed` | true | generic engine conversion |
| `stream` | true | `format_parse_many` -> `stream::parse_many` (all five framing modes) |
| `ondemand` | true | `format_ondemand_parse` -> `ondemand::parse` |
| `ondemand_typed` | true | `format_ondemand_parse_typed<T>` -> `ondemand::parse<T>` |

## Verification

`tests/api/test_format_api.cpp` covers:

- compile-time trait values and concepts for JSON, minimal in-test formats
  with only mandatory hooks, on-demand declaration/hook combinations, stream
  hook signatures, and a non-format type;
- parse, stringify, option forwarding, and error parity against `reflect::json`;
- typed roundtrip and error parity against `reflect::json::parse<T>`;
- validation parity against `reflect::json::validate`, including native hook
  number-range behavior and parse-backed fallback validation;
- multi-document `parse_many` delivery, empty streams, framing error parity
  with `reflect.json.stream`, and sink error propagation;
- on-demand document and typed parse parity against `reflect.json.ondemand`,
  option forwarding, error parity, borrowed-input lifetime, zero-copy
  `string_view` behavior, and a second in-test format adapter;
- every JSON stream framing mode through `stream_options`, option forwarding,
  default whitespace compatibility, malformed framing and value error parity
  with `reflect.json.stream`, unknown-framing rejection, and sink error
  propagation with non-default framing.
