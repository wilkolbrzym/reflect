# `reflect.json.validate` API reference

Module: `reflect.json.validate` (`import reflect.json.validate;`). Namespace:
`reflect::json`. Experimental project API.

This module provides validation entry points over the scanner and stream
frontends and exports convenience aliases/wrappers for the deterministic
`clean` toolkit.

## Validation functions

```cpp
engine::result<void> validate(
    std::string_view input,
    const engine::format::parse_options& options = {});

bool is_valid(std::string_view input,
              const engine::format::parse_options& options = {});

engine::result<std::size_t> validate_many(
    std::string_view input, const stream::stream_options& options = {});
engine::result<std::size_t> validate_many(
    std::string_view input, stream::stream_format format,
    const engine::format::parse_options& options = {});

bool is_valid_many(std::string_view input,
                   const stream::stream_options& options = {});
bool is_valid_many(std::string_view input, stream::stream_format format,
                   const engine::format::parse_options& options = {});

engine::result<void> validate_utf8(std::string_view input);
bool is_valid_utf8(std::string_view input);
```

- `validate(input, options)` validates one complete JSON text through the
  scanner grammar and validation rules. Inputs within the fast-path limits
  (at most 64 MiB, no `allow_trailing`, and no duplicate-key rejection) are
  accepted without building a structural tape; documents up to 512 bytes use a
  compact direct validator that avoids the thread-local stage buffers, and
  whitespace-only input reports the scanner end-of-input diagnostic directly.
  Any fast-path rejection falls back to
  `scanner::structural_index::build(input, options)` so diagnostics are exact.
  On failure the returned error carries the absolute byte `offset`,
  1-based located `line`/`column`, scanner diagnostic `message`, and `code`;
  `path` is empty. On success returns `result<void>` with no value.
- Because validation is scanner-based, number range is not checked: inputs such
  as `1e999999` are valid JSON grammar and validate successfully. Options are
  forwarded unchanged (depth clamped to `hard_max_depth`, trailing policy,
  UTF-8, duplicate reject).
- `is_valid` is a boolean wrapper over `validate` and shares its fast path;
  prefer `validate()` when the diagnostic is needed.
- `validate_many(input, options)` iterates stream framing directly through
  `stream::detail::frame_state` and the framing helpers
  (`try_frame_newline_line`, `try_frame_fast`, and `frame_next`), validating
  each document slice with `validate_detail::validate_impl`; the
  newline-delimited fast path uses the tiny/fast scanner validators with
  scanner fallback. It does not construct a `stream::parse_many` or
  `document_stream` and never invokes on-demand parsing. It returns the
  document count; empty/whitespace input returns 0. On the first error it
  returns the stream diagnostic: absolute in the stream input, located
  line/column, and path `/<document-index>...` for a malformed document or
  `/<next-document-index>` for a framing error, followed by any nested pointer
  segments. Format/value options are forwarded through `stream_options`.
- The `(input, format, options)` overloads construct `stream_options` from the
  format and per-document `parse_options`.
- `is_valid_many` is the boolean wrapper over `validate_many`.
- `validate_utf8(input)` validates raw bytes as strict RFC 3629 UTF-8 using the
  SIMD/SWAR kernel in `reflect.simd`. On failure the error carries the lead
  byte of the first ill-formed sequence as `offset`, located 1-based
  `line`/`column`, code `invalid_utf8`, and message `invalid UTF-8 sequence`.
  `is_valid_utf8` is its boolean wrapper. This is a standalone raw-byte check,
  independent of JSON syntax.
- `validate` and `is_valid` validate raw UTF-8 bytes in stage 1 when
  `validate_utf8` is enabled; escaped strings still run strict escape and
  surrogate validation. Any fast-path rejection falls back to the scanner so
  diagnostics and error precedence remain unchanged.

## Clean convenience aliases and wrappers

```cpp
using pretty_options = clean::pretty_options;
using canonical_options = clean::canonical_options;
using prune_options = clean::prune_options;
using merge_options = clean::merge_options;
using conflict_policy = clean::conflict_policy;
using digest = clean::digest;
```

These alias the types in `reflect::json::clean`; see
[clean.md](clean.md) for fields and contracts. The clean namespace remains the
authoritative implementation.

```cpp
engine::result<std::string> minify(std::string_view input);
engine::result<std::string> pretty(std::string_view input);
template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, pretty_options>
engine::result<std::string> pretty(std::string_view input,
                                   const Options& options);

engine::result<std::string> canonical(std::string_view input);
template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, canonical_options>
engine::result<std::string> canonical(std::string_view input,
                                      const Options& options);

engine::result<std::string> prune(std::string_view input);
template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, prune_options>
engine::result<std::string> prune(std::string_view input,
                                  const Options& options);

engine::result<std::string> merge(std::string_view left,
                                  std::string_view right);
template <class Options>
  requires std::same_as<std::remove_cvref_t<Options>, merge_options>
engine::result<std::string> merge(std::string_view left,
                                  std::string_view right,
                                  const Options& options);

engine::result<digest> fingerprint(std::string_view input);
engine::result<std::string> shape(std::string_view input);
```

- Every wrapper forwards to the corresponding `clean::` function with the same
  validation, output, and error contract.
- The options overloads accept exactly the aliased option type (after removing
  cv/ref). Default-overload calls use default options.

## Ownership and thread safety

All functions use local state and return new values; concurrent calls are
safe. Validation uses tape-free thread-local scratch storage for common
accepted inputs, while the small-document direct path needs no shared scratch;
`validate()` and `validate_many()` validate slices directly without building a
per-document structural tape on their fast paths. Scanner fallback paths build
the structural index for exact diagnostics as needed. Malformed input does not
throw; allocation failures can propagate as `std::bad_alloc`.
