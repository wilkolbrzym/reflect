# `reflect.engine.format` API reference

Module: `reflect.engine.format` (`import reflect.engine.format;`). Namespace:
`reflect::engine::format`. Experimental project API.

This module defines the format-neutral parse options and the ADL-based format
frontend contract. It imports `reflect.engine` and
`reflect.engine.reflection`. Helper functions in `reflect::engine::format::detail`
are implementation details and not part of the public contract.

## Options and policies

### `duplicate_keys`

```cpp
enum class duplicate_keys : std::uint8_t {
  last_wins,
  first_wins,
  reject,
};
```

Policy for duplicate object keys:

- `last_wins` (default): the last value for a key wins; the key keeps its
  first position.
- `first_wins`: the first value and position are kept; later duplicates are
  discarded.
- `reject`: parsing fails with `error_code::duplicate_key` at the duplicate
  key.

### `parse_options`

```cpp
struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  duplicate_keys duplicates = duplicate_keys::last_wins;
};
```

- `max_depth`: container nesting limit. `0` permits no containers (scalar root
  only); `N` permits `N` levels of container nesting.
- `allow_trailing`: when true, bytes after the first complete JSON value are
  not validated; when false, trailing data fails with `trailing_data`.
- `validate_utf8`: when true, raw non-ASCII bytes in strings must be valid
  UTF-8. Escape and surrogate-pair validation always remains strict even when
  false.
- `duplicates`: duplicate-key policy.

### Depth clamping

```cpp
inline constexpr std::size_t hard_max_depth = 4096;
std::size_t effective_max_depth(const parse_options& options) noexcept;
```

`effective_max_depth` returns `min(options.max_depth, hard_max_depth)`.

- The scanner, DOM parser's option handling, on-demand parser, stream
  per-document options, and JSON builder clamp to `hard_max_depth` so a huge
  caller-supplied limit cannot exhaust the call stack.
- The recursive DOM parser additionally caps container nesting at `1024`
  regardless of a larger `max_depth`; input beyond that fails with
  `max_depth`.
- The scanner, scanner-backed on-demand `document::parse`/`parse`, stream,
  builder, and direct typed reader paths accept up to the clamped `4096`
  limit.
- `reflect.json.clean` takes no `parse_options` and uses the default `512`
  nesting limit and strict UTF-8 handling.

## Format frontend contract

A format frontend is a default-constructible tag type whose namespace supplies
three ADL customization points:

```cpp
std::string_view format_name(const Tag&);
reflect::engine::result<reflect::engine::document> format_parse(
    const Tag&, std::string_view, reflect::engine::format::parse_options);
std::string format_stringify(const Tag&,
                             const reflect::engine::document&);
```

The tag instance is passed explicitly to every hook, so a format can live in
its own namespace and module without specializing an engine template.

```cpp
template <class Format>
concept format_frontend =
    std::default_initializable<Format> &&
    requires(const Format& tag, std::string_view input, parse_options options,
             const document& doc) {
      { format_name(tag) } -> std::convertible_to<std::string_view>;
      { format_parse(tag, input, options) } -> std::same_as<result<document>>;
      { format_stringify(tag, doc) } -> std::convertible_to<std::string>;
    };

template <class Format>
inline constexpr bool is_format_frontend_v = format_frontend<Format>;
```

Format hooks must apply every parse option that has meaning for their syntax,
reject unsupported combinations explicitly, or document why an option does not
apply. In particular:

- Formats with object keys must fail with `duplicate_key` at the duplicate key
  when `duplicates == reject`, and resolve lookups with `last_wins` or
  `first_wins` otherwise.
- `validate_utf8` controls raw byte validation only; escape validation stays
  strict.
- `max_depth` is clamped through `effective_max_depth`/`hard_max_depth`.
- `allow_trailing` is honored where the format has analogous trailing
  structure.

## Generic adapters

```cpp
template <class Format>
  requires format_frontend<Format>
result<document> parse(std::string_view input, parse_options options = {});

template <class Format, class T>
  requires format_frontend<Format>
result<T> parse_typed(std::string_view input, parse_options options = {});

template <class Format>
  requires format_frontend<Format>
std::string stringify_document(const document& doc);

template <class Format, class T>
  requires format_frontend<Format>
std::string stringify(const T& value);

template <class Format>
  requires format_frontend<Format>
constexpr std::string_view format_name();
```

- `parse<Format>` constructs a default `Format` tag and invokes the
  `format_parse` ADL hook with the complete `parse_options` value unchanged.
- `parse_typed<Format, T>` first parses a document, then converts it with
  `engine::from_document<T>`. Parse errors keep their byte offset, code, and
  located line/column; conversion errors come from engine reflection with codes
  and paths. It `static_assert`s that `T` does not contain `std::string_view`
  members (including inherited members), because the parsed document is
  temporary. Use `from_document<T>` on a live document or store strings as
  `std::string`.
- `stringify_document<Format>` invokes `format_stringify` on the tag and
  document.
- `stringify<Format>` converts a C++ value with `engine::to_document` before
  calling `format_stringify`. Conversion exceptions from `to_document` (for
  example an enum value absent from its `reflect_enum` table) are not caught
  here; use `engine::try_to_document` or `json::try_stringify` when conversion
  failures must be returned as `result` errors.
- `format_name<Format>` invokes `format_name(tag)` at compile time when the
  hook is constexpr-evaluable; it returns `std::string_view`.

All parse failures are returned as `engine::error` values. Hooks should populate
`error::code` and any `error::path`; callers can use `engine::locate_error` and
`engine::format_error` for diagnostics.

## Thread safety and lifetime

The adapters are stateless; thread safety depends on the tag hooks. Tags
should be cheap, const, and stateless. Documents passed to `stringify_document`
are read-only and may be shared across threads.

## Unified public facade

`reflect.format` (`import reflect.format;`) builds the unified cross-format
public surface on top of this contract: `format_traits`, capability concepts,
format-neutral `stream_framing`/`stream_options`, generic
`parse`/`parse_typed`/`parse_ondemand`/`parse_ondemand_typed`/`stringify`/
`stringify_typed`/`validate`/`is_valid`/`parse_many`, and the optional
`format_validate`, `format_parse_many`, `format_ondemand_parse`,
`format_ondemand_parse_typed`, and `format_supports_ondemand` hooks. The three
mandatory hooks and all adapters in this module are unchanged. See
[format-api.md](../format-api.md) for the complete API and JSON adapter
contract.
