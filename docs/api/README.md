# Reflect API reference

Reflect is experimental. Every Reflect-specific symbol documented here is
experimental project API and may change without notice. Standard library
types, C++ language mechanisms, RFC conventions, and benchmark-only tools are
not part of the Reflect API surface.

All library code under `src/` is consumed through C++26 named modules. The
umbrella module is `import reflect;`, which exports `reflect.simd`,
`reflect.engine`, `reflect.engine.reflection`, `reflect.engine.format`,
`reflect.format`, and `reflect.json`. A single format can also be imported directly, for example
`import reflect.json.scanner;` or `import reflect.json.ondemand;`.

## Contents

### Core

- [engine](core/engine.md): `reflect.engine` - flat arena document, `value`,
  `builder`, `kind`, `number_type`, `error_code`, `error`, `result`,
  diagnostics.
- [reflection](core/reflection.md): `reflect.engine.reflection` - ADL
  descriptors, `reflect_fields`/`reflect_bases`/`reflect_enum`, typed
  `to_document`/`from_document`/`from_value`, traits.
- [format](core/format.md): `reflect.engine.format` - `parse_options`,
  duplicate policy, depth clamping, format frontend contract and adapters.
- [unified format API](format-api.md): `reflect.format` - generic
  `parse`/`stringify`/`validate`/typed/on-demand/stream entry points,
  format-neutral stream framing options, compile-time `format_traits` and
  concepts, and the `reflect.json` adapter.
- [simd](core/simd.md): `reflect.simd` - ISA detection, dispatch and
  override, block masks, structural scans and integer parsing helpers.

### JSON

- [JSON overview and umbrella notes](json/README.md): module relationships,
  import rules, and the `reflect.json` umbrella.
- [scanner](json/scanner.md): `reflect.json.scanner` - strict validation,
  compact structural tape, string decode/validate helpers.
- [parser](json/parser.md): `reflect.json.parser` - DOM materialization and
  parse options.
- [lexer](json/lexer.md): `reflect.json.lexer` - low-level cursor and token
  kinds.
- [float format](json/float_format.md): `reflect.json.float_format` -
  deterministic shortest round-trip float/double formatting primitives used by
  the serializer.
- [serializer](json/serializer.md): `reflect.json.serializer` -
  `write_options`, DOM and typed serialization.
- [JSON reflection](json/reflect.md): `reflect.json.reflect` - JSON aliases,
  typed `parse<T>`, checked DOM access, parity helpers, pointer token helpers
  and lookup.
- [clean](json/clean.md): `reflect.json.clean` - deterministic minify, pretty,
  canonical, prune, merge, fingerprint, shape.
- [on-demand](json/ondemand.md): `reflect.json.ondemand` - lazy tape-backed
  document/value, owning document, checked access, pointer lookup, typed get.
- [lazy scan](json/lazy_scan.md): `reflect.json.lazy_scan` - experimental
  stage-1-only lazy open, incremental cursor events, and canonical fallback.
- [stream](json/stream.md): `reflect.json.stream` - multi-document streams,
  stream formats, owning and typed streams.
- [validate](json/validate.md): `reflect.json.validate` - `validate`,
  `is_valid`, `validate_many`, `is_valid_many`, top-level clean wrappers.
- [builder](json/builder.md): `reflect.json.builder` - fluent construction with
  `builder_options`, direct engine document emission, sticky misuse/conversion
  errors, and shared 32-bit storage limits.
- [I/O](json/io.md): `reflect.json.io` - binary-safe text and JSON file
  helpers.
- [patch](json/patch.md): `reflect.json.patch` - RFC 6902 `apply_patch` and
  deterministic `diff`/`diff_json`.
- [pointer](json/pointer.md): `reflect.json.pointer` - RFC 6901 token
  parse/format and `resolve`/`find`/`contains` DOM lookup.
- [DOM](json/dom.md): `reflect.json.dom` - padded input types and stateful DOM
  parser facade.

The module-level compatibility entry point is
[api-reference.md](../api-reference.md).

## Module map

| Module | Import | Documentation |
| --- | --- | --- |
| `reflect` | `import reflect;` | [umbrella](#module-map) |
| `reflect.simd` | `import reflect.simd;` | [core/simd.md](core/simd.md) |
| `reflect.engine` | `import reflect.engine;` | [core/engine.md](core/engine.md) |
| `reflect.engine.reflection` | `import reflect.engine.reflection;` | [core/reflection.md](core/reflection.md) |
| `reflect.engine.format` | `import reflect.engine.format;` | [core/format.md](core/format.md) |
| `reflect.format` | `import reflect.format;` | [format-api.md](format-api.md) |
| `reflect.sanitize` | `import reflect.sanitize;` | [sanitize.md](sanitize.md) |
| `reflect.sanitize.core` | `import reflect.sanitize.core;` | [sanitize.md](sanitize.md) |
| `reflect.sanitize.runtime` | `import reflect.sanitize.runtime;` | [sanitize.md](sanitize.md) |
| `reflect.sanitize.shadow` | `import reflect.sanitize.shadow;` | [sanitize.md](sanitize.md) |
| `reflect.json` | `import reflect.json;` | [json/README.md](json/README.md) |
| `reflect.json.scanner` | `import reflect.json.scanner;` | [json/scanner.md](json/scanner.md) |
| `reflect.json.clean` | `import reflect.json.clean;` | [json/clean.md](json/clean.md) |
| `reflect.json.ondemand` | `import reflect.json.ondemand;` | [json/ondemand.md](json/ondemand.md) |
| `reflect.json.lazy_scan` | `import reflect.json.lazy_scan;` | [json/lazy_scan.md](json/lazy_scan.md) |
| `reflect.json.lexer` | `import reflect.json.lexer;` | [json/lexer.md](json/lexer.md) |
| `reflect.json.parser` | `import reflect.json.parser;` | [json/parser.md](json/parser.md) |
| `reflect.json.float_format` | `import reflect.json.float_format;` | [json/float_format.md](json/float_format.md) |
| `reflect.json.serializer` | `import reflect.json.serializer;` | [json/serializer.md](json/serializer.md) |
| `reflect.json.reflect` | `import reflect.json.reflect;` | [json/reflect.md](json/reflect.md) |
| `reflect.json.builder` | `import reflect.json.builder;` | [json/builder.md](json/builder.md) |
| `reflect.json.io` | `import reflect.json.io;` | [json/io.md](json/io.md) |
| `reflect.json.patch` | `import reflect.json.patch;` | [json/patch.md](json/patch.md) |
| `reflect.json.pointer` | `import reflect.json.pointer;` | [json/pointer.md](json/pointer.md) |
| `reflect.json.dom` | `import reflect.json.dom;` | [json/dom.md](json/dom.md) |
| `reflect.json.stream` | `import reflect.json.stream;` | [json/stream.md](json/stream.md) |
| `reflect.json.validate` | `import reflect.json.validate;` | [json/validate.md](json/validate.md) |
| `reflect.json.format` | `import reflect.json.format;` | [format-api.md](format-api.md) |

`reflect.json.lexer` is a standalone partition module and is not exported by
the `reflect.json` umbrella.

## Classification

- **Experimental project API**: all Reflect names and behavior documented
  here, unless explicitly described as standard or external. Nullable/default
  behavior, error messages, and limits are part of the documented contract but
  remain experimental.
- **Derived conventions**: JSON syntax follows RFC 8259, JSON Pointer follows
  RFC 6901, JSON Patch follows RFC 6902, JSON text sequences follow the RFC
  7464 record-separator convention, UTF-8 follows RFC 3629, and the stream
  framing modes cover common NDJSON/JSON Lines conventions. The APIs are
  project code, not external dependencies.
- **Standard elements**: C++ standard library types and language mechanisms
  such as `std::expected`, `std::string_view`, `std::optional`,
  `std::filesystem::path`, `std::from_chars`, `std::to_chars`, structured
  bindings, designated initializers, concepts, and C++26 modules. FNV-1a is a
  public non-cryptographic hash algorithm used unchanged by `fingerprint`.
  Glaze, simdjson, Intel SDE, QEMU, CMake, Ninja, and CTest are benchmark or
  CI tools only and are not linked into the library.

## Shared conventions

### Errors and results

Almost every fallible API returns `reflect::engine::result<T>` (an alias for
`std::expected<T, reflect::engine::error>`). Malformed input and conversion
failures are values, never exceptions. Allocation failures can still
propagate as `std::bad_alloc`, except read allocation failures in
`reflect.json.io`, which are returned as `custom` errors. Documented
reflection conversion exceptions are serializing an enum value absent from its
`reflect_enum` table (`std::invalid_argument`) and serializing a value nested
beyond `engine::reflection_max_depth` (4096) (`std::length_error` with
`maximum nesting depth exceeded`) through `engine::to_document` or the
fallback serialization paths; `engine::try_to_document`,
`reflect::json::try_to_document`, and `reflect::json::try_stringify` return
the same failures as documented `result` errors with field/index paths.
Serializing with `write_options::pretty = true` and `indent` above
`reflect::json::max_pretty_indent` (65536) throws `std::invalid_argument` with
message `write_options::indent exceeds maximum supported value`; the DOM
`stringify_to` validates options before clearing `out`, `io::write_file` and
`builder::str` propagate the exception, and `clean::pretty` returns
`out_of_range` with message `indent exceeds maximum supported value` at zero
location before parsing. `reflect::json::validate_write_options` exposes the
same option check as `result<void>` before throwing serializers or file
writes; see [serializer](json/serializer.md).

`error` carries a byte `offset`, human-readable `message`, `error_code code`,
optional 1-based `line`/`column`, and pointer-like `path`. Path segments use
`~0` for `~` and `~1` for `/`. Parser, scanner, on-demand, stream, and clean
parse/serialization errors locate positions with `locate_error` when source
input is available; `engine::error::has_location()` reports whether `line` is
non-zero (`line == 0` is the unlocated sentinel, while `offset == 0` can be a
real location). Clean `pretty` option-validation errors have `offset == 0`,
`line == 0`, and `column == 0`, and errors produced from DOM nodes that do not
retain offsets have the same zero location with a populated `path`. `format_error(input,
error)` renders a diagnostic with a caret line; `format_error(error)` renders
the same header without a source snippet. `is_syntax_error(error_code)`
classifies the input-syntax and structure codes exactly; see
[core/engine.md](core/engine.md).

### Policy defaults

| Option / policy | Default | Notes |
| --- | --- | --- |
| `parse_options::max_depth` | `512` | Effective value clamped to `hard_max_depth = 4096`. |
| `parse_options::allow_trailing` | `false` | When true, trailing bytes after the first complete value are not validated. |
| `parse_options::validate_utf8` | `true` | Raw non-ASCII bytes in strings; escape and surrogate validation always remain strict. |
| `parse_options::duplicates` | `duplicate_keys::last_wins` | `first_wins` keeps the first value; `reject` fails with `duplicate_key`. |
| `builder_options::duplicates` | `duplicate_keys::reject` | Builder differs from parser default. |
| `builder_options::max_depth` | `512` | Counts open containers; clamped to `hard_max_depth`. `0` permits a scalar root only. |
| `write_options` | compact | `pretty=false`, `indent=2`, `sort_keys=false`, `escape_non_ascii=false`, `trailing_newline=false`; `pretty=true` requires `indent <= max_pretty_indent` (65536), otherwise throws `std::invalid_argument`. |
| `pretty_options` | `indent=2`, `sort_keys=false`, `trailing_newline=false` | Lexeme-preserving reformat; `indent <= max_pretty_indent` (65536), otherwise returns `out_of_range` at zero location. |
| `canonical_options` | `duplicates=last_wins`, `ascii_only=false` | Deterministic re-encoding; not RFC 8785 JCS. A future breaking rename to `escape_non_ascii` is planned; migrate `.ascii_only = true` to `.escape_non_ascii = true`. |
| `prune_options` | all removals `true` | `remove_nulls`, `remove_empty_arrays`, `remove_empty_objects`. |
| `merge_options` | `policy=prefer_right`, `concat_arrays=false` | Conflicts return `conflict` on `reject`. |
| `stream_options` | `whitespace_delimited`, default `value_options` | Framing mode and per-document parse options. |
| `engine::reflection_max_depth` | `4096` | Reflection conversion/serialization container bound; matches `hard_max_depth`. |
| `io::max_text_file_bytes` | `uint32_t` max (`4294967295`) | Default byte limit for `read_text_file`/`parse_file`; optional `max_bytes` can lower it. |

Depth limits: a value of `0` disallows containers at the root; a value of `N`
allows `N` levels of container nesting. The recursive DOM parser additionally
caps container nesting at `1024` regardless of a larger `max_depth`. The
scanner, on-demand reader, stream reader, and builder accept up to the clamped
`effective_max_depth` (at most `4096`). Reflection traversal bounds container
nesting at `engine::reflection_max_depth` (4096), independent of
`parse_options::max_depth`. The `clean` toolkit takes no `parse_options`: its
parser/scanner use the default `512` nesting limit and strict UTF-8 handling.

File reads through `reflect.json.io` accept regular files only and default to
`io::max_text_file_bytes` (`uint32_t` max), with an optional `max_bytes` limit;
see [io](json/io.md).

Trailing data, duplicate keys, and UTF-8 policy are applied consistently by
the scanner, DOM parser, on-demand parse, stream value parsing, and builder.
The `clean` functions always reject trailing data and never repair malformed
syntax. See each domain page for exact per-function behavior.

### Ownership, lifetimes, and reuse

- `engine::document` owns its node, element, member, and text arenas and is
  move-only. `engine::value` is a lightweight view; keys and strings are views
  into document storage and remain valid while the owning document is alive.
- `json::parse` returns an owning `engine::document`; `engine::from_document`
  and checked DOM getters return values copied from the document, except
  `std::string_view` members, which borrow the live document.
- `ondemand::document` borrows its input and owns the structural tape; the
  caller must keep the input alive and unmoved. Escaped strings are decoded
  into a per-document stable cache. `ondemand::owning_document` owns its
  input string and rebinds its internal document on move; reacquire views
  after moving an owning document.
- `stream::document_stream` borrows its input; `owning_document_stream` owns
  it. `stream_document` owns its per-document on-demand tape; string views
  refer into the stream input and stay valid while the document and input are
  alive. Documents yielded by an `owning_document_stream` share ownership of
  the stream's input storage, so they remain valid across stream moves,
  move-assignment overwrites of the owning stream, and destruction of the
  owning stream while the document is alive.
- `json::builder` emits values directly into an `engine::builder` document
  arena while container frames and temporary entry, element, and key-byte
  buffers track pending state; `build()` finishes and transfers the document
  and `str()` builds then serializes. Structural/scalar misuse and conversion
  failures latch an error; allocation and shared engine 32-bit storage-limit
  failures are caught and latched as sticky custom errors (`out of memory` or
  `storage limit exceeded`), and `str()` returns those errors without consuming
  staged state. Serializer option validation still throws
  `std::invalid_argument` for an oversized pretty indent. Successful
  `build()`/`str()` resets the builder for reuse; `clear()` discards state,
  including a latched error, while keeping options.
- `clean` and `validate` functions return new strings or counts and share no
  state between calls.

### Caller-owned lifetime preconditions

These preconditions are intentional parts of the contracts; the library does
not retain or extend the referenced storage.

- Borrowed input views must outlive the documents, handles, views, cursors,
  and returned `std::string_view` values that refer into them: `parse_borrowed*`,
  `ondemand::document`/`parse`, `lazy_document`, `stream::document_stream`/
  `parse_many`, `lexer::cursor`, and `format_ondemand_parse` hooks. Owning
  variants (`parse_owning`, `owning_document`, `owning_document_stream` and
  its yielded documents) retain their input storage. Previously returned raw
  `std::string_view` values from an `owning_document` must be reacquired after
  moving it because short-string storage may relocate; yielded
  `owning_document_stream` documents share input ownership with the stream.
- Padded input entry points (`*_padded`, `dom::padded_string_view::borrow`)
  require at least `64` readable bytes after the logical input size; the
  padding contents are ignored. Plain `std::string_view` entry points never
  read past `size()`.
- `engine::builder::bind_source_external` requires the caller to keep the
  external source alive and unmodified until the finished document is
  destroyed. Views into the builder's own text arena and additional distinct
  external sources are copied into the document text arena instead.
- `parse_into`/`parse_into_borrowed` require the input view not to reference
  storage owned by the output document being reused. Copy such views before
  slot reuse.
- Returned `std::string_view` values from documents, handles, reflection
  conversions, and stream results must not outlive the owning document and
  input; invalidated handles are safe to inspect, but previously returned raw
  views are not rewritten or invalidated atomically. `lazy_scan` views and
  cursors must not outlive their `lazy_document`; moves invalidate them
  deterministically. Callbacks during lazy iteration must not move or destroy
  the document.
- `error_location_cache` requires `reset()` after in-place mutation or
  rebinding of the same input buffer (including same-address, same-size
  mutations).
- Reflection `reflect_fields`/`reflect_bases` descriptor names must remain
  valid for the duration of each conversion call, and `reflect_enum` tables
  must remain stable for the process lifetime. `document_sink::consume` sees
  each parsed document only for the duration of that call.
- `json::stringify_to` accepts an `out` string that aliases reachable input
  strings/views by serializing through a temporary buffer; other output
  strings must not alias document storage that is mutated during the call.

### Thread safety

Read-only operations on an immutable engine document or structural tape are
safe from multiple threads when the underlying input remains alive and
unmodified. On-demand documents perform lazy escaped-string caching; see
[json/ondemand.md](json/ondemand.md) for its concurrency caveat. Each
`builder`, `lexer::cursor`, `ondemand::document`, `document_stream`, and
`structural_index` is an independent object and does not share mutable state
across instances; concurrent mutation of the same instance is not safe.
Document storage uses a process-wide pool with atomic synchronization, so
allocations from independent threads are safe. `reflect::simd` dispatch state
is process-wide and atomic, but `set_isa_override`/`clear_isa_override` change
global routing and are not isolated per thread.
`reflect_fields`/`reflect_bases`/`reflect_enum` hooks must be safe for
concurrent calls if user types are converted concurrently.
