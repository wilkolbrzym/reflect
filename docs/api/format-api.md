# Unified format API reference

Module: `reflect.format` (`import reflect.format;`). Namespace:
`reflect::format`. Exported by the `reflect` umbrella module. Experimental
project API.

`reflect.format` is the single public entry point for format-independent
parse, stringify, validation, typed conversion, and multi-document streaming.
It is built on the format frontend ADL contract in `reflect.engine.format` and
contains no format-specific syntax. The concrete format is always selected at
compile time by naming its tag type explicitly:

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
```

- `frontend` is `reflect::engine::format::format_frontend<Format>`.
- `parse`, `stringify`, `validate`, `parse_typed`, and `stringify_typed` are
  true for every format frontend. Generic validation always exists: it uses a
  native hook when present and otherwise parses and discards the document.
- `native_validate` is true when the optional
  `format_validate(const Tag&, std::string_view, parse_options)` hook is
  present with the exact `engine::result<void>` payload.
- `stream` is true when the optional `format_parse_many(...)` hook is present
  with the exact signature below, and is the constraint for generic
  `parse_many`.
- `ondemand` is true when the format declares the optional
  `constexpr bool format_supports_ondemand(const Tag&)` capability hook
  returning true. The declaration advertises a format-specific on-demand
  module; generic on-demand operations are not yet part of this facade.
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
- `stringify<Format>` calls the `format_stringify` ADL hook on a document.
- `stringify_typed<T, Format>` converts a C++ value with `engine::to_document`
  and then serializes it through the format. Conversion exceptions (for
  example an unlisted named enum value) are not caught here, matching
  `engine::format::stringify`.
- `validate<Format>` validates one input under the selected format. If
  `native_validate_format<Format>` holds, it calls the `format_validate` hook
  and returns its result unchanged. Otherwise it calls `parse<Format>` and
  discards the document, returning the same error. A successful validation
  returns `result<void>` with no payload. `is_valid<Format>` is the boolean
  wrapper over `validate<Format>`; it does not allocate a document when the
  format provides a native hook.
- `parse_many<Format>` is constrained by `stream_format<Format>`. It calls the
  `format_parse_many` hook and returns the number of documents delivered to
  the sink. A framing or value error is returned in absolute input coordinates;
  a sink error stops the stream and is returned unchanged.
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
    const Tag&, std::string_view, reflect::engine::format::parse_options,
    reflect::format::document_sink&);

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
- `format_parse_many` iterates `reflect::json::stream::parse_many` with the
  default whitespace-delimited framing and `parse_options` forwarded as
  `value_options`, materializes each framed value as an `engine::document`,
  and delivers it to the sink. Framing and value errors preserve absolute
  offsets and `/<document-index>` paths; this adapter does not expose the
  other JSON stream framing modes, which remain available through
  `reflect.json.stream`.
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
`is_valid`, and `format_name`; `native_validate`, `stream`, and `ondemand`
remain false. Format modules should not require the facade to be imported
except for the optional hook parameter types (`reflect::format::document_sink`
for `format_parse_many`).

## Lifetime, ownership, and thread safety

- `parse` and `parse_typed` return owning values; `document` is move-only and
  `parse_typed` rejects `std::string_view` members because the parsed document
  is temporary.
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
| `stream` | true | `format_parse_many` -> `stream::parse_many` (whitespace-delimited) |
| `ondemand` | true | `format_supports_ondemand` (format-specific module) |

## Verification

`tests/api/test_format_api.cpp` covers:

- compile-time trait values and concepts for JSON, a minimal in-test format
  with only mandatory hooks, and a non-format type;
- parse, stringify, option forwarding, and error parity against `reflect::json`;
- typed roundtrip and error parity against `reflect::json::parse<T>`;
- validation parity against `reflect::json::validate`, including native hook
  number-range behavior and parse-backed fallback validation;
- multi-document `parse_many` delivery, empty streams, framing error parity
  with `reflect.json.stream`, and sink error propagation.
