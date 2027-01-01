# JSON format

The JSON format is built on top of `reflect.engine` and `reflect.simd`.

| Module | Role |
| --- | --- |
| `reflect.json.scanner` | SIMD structural scan, mask/tape construction, UTF-8 checks, duplicate rejection, diagnostics |
| `reflect.json.clean` | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| `reflect.json.ondemand` | Lazy document/value view, parity helpers, key/pointer lookup, deferred decode, checked get/path |
| `reflect.json.lazy_scan` | Experimental stage-1-only lazy scan, incremental event cursor, canonical fallback |
| `reflect.json.lexer` | Scalar cursor, SWAR ASCII scanning, escapes, number grammar |
| `reflect.json.parser` | Recursive descent DOM parser, configurable options, located errors |
| `reflect.json.float_format` | Shortest round-trip float/double formatting primitives |
| `reflect.json.serializer` | Compact/pretty output, key sorting, ASCII escaping, buffer reuse |
| `reflect.json.reflect` | JSON aliases, checked DOM access, parity helpers, typed `parse<T>` and `stringify<T>` |
| `reflect.json.builder` | Fluent `json::builder` emitting directly into engine document storage with temporary frame/key staging, sticky errors, reflection `value<T>`, and shared 32-bit storage limits |
| `reflect.json.io` | Binary-safe text file helpers, `parse_file`, `write_file` |
| `reflect.json.patch` | RFC 6902 `apply_patch`, deterministic `diff`/`diff_json` |
| `reflect.json.pointer` | RFC 6901 token parse/format, `resolve`/`find`/`contains` lookup, and `set` |
| `reflect.json.dom` | Padded input types and stateful DOM parser facade |
| `reflect.json.format` | JSON format adapter tags and parse/stringify/validate/stream hooks |
| `reflect.json.stream` | Multi-document streams (`parse_many`, owning, typed) over on-demand/scanner |
| `reflect.json.validate` | `validate`, `is_valid`, `validate_many`, `is_valid_many`, top-level clean wrappers |
| `reflect.json` | Umbrella exporting scanner, clean, on-demand, lazy scan, stream, validate, parser, float_format, serializer, reflect, builder, io, patch, pointer, dom, format adapter |

The DOM parser is the eager path: it scans and materializes a flat engine
document for general access and typed conversion. The on-demand path keeps a
lazy view over the scanner output so selective key reads avoid decoding the
whole document; validation is still eager over the full input. Both paths
report structured `reflect::engine::error` values instead of throwing, with
codes, byte offsets, 1-based line/column, and pointer-like paths where
applicable (`/address/zip`, `/scores/1`, `~0`/`~1` escaped).

Public entry points live in `reflect.json`: `parse`, `parse<T>`, `stringify`,
and `stringify<T>`, plus aliases `document`, `value`, `parse_options`, DOM
parity helpers, DOM padded input aliases (`padded_string`,
`padded_string_view`), the format adapter surface (`tag`, `frontend`, and
format hooks), stream/validate aliases, and clean wrappers.
`parse`, `parse<T>`, `ondemand::parse`, `ondemand::parse<T>`,
`ondemand::document::parse` (and the two-argument `ondemand::parse_owning`
overload; one-argument `parse_owning` uses defaults), and `scanner::build`
accept `parse_options`:

- `max_depth = 512`
- `allow_trailing = false`
- `validate_utf8 = true` (raw bytes only; `\u` escapes still validate)
- `duplicates = duplicate_keys::last_wins` (`first_wins` and `reject` also
  supported; `reject` fails with `duplicate_key` at the duplicate key)

DOM and on-demand lookups resolve duplicates consistently per policy; on-demand
iteration still visits members in source order. The serializer accepts
`write_options` (`pretty`, `indent`, `sort_keys`, `escape_non_ascii`,
`trailing_newline`); `stringify_to` clears and reuses an output buffer. DOM
serialization works from values and normalizes numbers/strings, while
`clean::pretty` and `clean::minify` preserve token lexemes from the scanner.

## Clean toolkit policy

`reflect.json.clean` is deterministic and strict:

- Every function validates strict RFC 8259 JSON with default options (except
  `canonical`, whose duplicate policy is configurable) and returns
  `result<...>` with `code`, `offset`, `line`, and `column` on failure
  (semantic merge conflicts report offset/line/column 0 and carry their
  conflict path and code). Clean functions accept no `parse_options`: they use
  the default 512 nesting limit and always require valid UTF-8; malformed
  escapes are never repaired.
- `minify` and `pretty` preserve scalar/key lexemes, member order, duplicates,
  escapes, and number spellings.
- `canonical` sorts decoded keys by unsigned UTF-8 bytes, deduplicates per
  policy, minimally re-escapes strings (or ASCII-escapes with `ascii_only`),
  and normalizes numbers (exact int64 or shortest round-trip double;
  overflow/non-finite is `number_out_of_range`).
- `prune` recursively removes nulls and empty arrays/objects while preserving
  order; the root is never dropped. Output is compact DOM serialization.
- `merge` deep-merges objects, concatenates arrays when `concat_arrays` is
  set, keeps deep-equal values, and resolves conflicts by
  `prefer_left`/`prefer_right`/`reject` (`conflict` code, `"merge conflict"`,
  escaped path; root conflict path is empty).
- `fingerprint` is FNV-1a 64-bit over default canonical output (offset basis
  `14695981039346656037`, prime `1099511628211`), non-cryptographic, exposed as
  `digest{value, hex()}`.
- `shape` emits a deterministic compact JSON summary: scalar types
  `null`/`boolean`/`integer`/`number`/`string`, merged array `items`
  (integer + number -> number, incompatible kinds -> mixed), sorted object
  `fields`, and `required` keys present in every merged object.
- There is intentionally no heuristic repair or lenient fixing function.

## Parity helpers and typed on-demand access

`reflect::json::get_array`, `get_object`, `get_bool`, `get_int64`, `get_double`,
`get_string`, and `count_elements` provide checked DOM access mirroring the
on-demand names and delegate to the `engine::value`/`engine::document` member
getters (which also provide `get_int32/16/8`, `get_uint64/32/16/8`, and root
`is_*`/`as_*` forwarding on `document`); failures return `type_mismatch` with
an empty path. Generic `get<T>()`/`get_path<T>()` remain free functions in this
module because `reflect.engine` does not import `reflect.engine.reflection`.
DOM nodes do not retain per-node source lexeme slices, so there is no `raw`
equivalent in the DOM layer; on-demand
`document`/`value`/`owning_document` expose `number_type` (with
`unsigned_integer` for `2^63..2^64-1`), `is_scalar`, `is_integer`,
`is_negative`, `count_elements`, `current_depth`, `current_location`, scalar
getters (`get_int8/16/32/64`, `get_uint8/16/32/64`, `get_bool`, `get_double`,
`get_string`), `find_field`/`find_field_unordered` aliases, and
`to_debug_string`; `document`, `value`, and `owning_document` also expose
`get_raw_json_string`, `get_array`, and `get_object` (plus `document`'s root
container/raw accessors mirroring `root()`). `owning_document` forwards
`valid()`, `token_count()`, `duplicate_policy()`, `index()`, and the
character-array `find_field`/`find_field_unordered` overloads. `raw_string()`
returns bytes between quotes with escapes intact; `raw()` returns the full
token slice.

## Patch, streams, validation, builder, and I/O

- `reflect.json.patch` implements RFC 6902 operations (`add`, `remove`,
  `replace`, `move`, `copy`, `test`) over RFC 6901 pointers and deterministic
  `diff`/`diff_json`. Operations run in order on a deep copy; semantic errors
  have zero location and operation/pointer paths, while textual parse errors
  keep parser offsets and line/column.
- `reflect.json.stream` frames consecutive JSON texts as
  `whitespace_delimited` (default; NDJSON), `newline_delimited`,
  `comma_delimited`, `comma_delimited_array`, or RFC 7464-style
  `json_sequence`. `parse_many` borrows input; `parse_many_owning` owns it;
  `parse_many_typed<T>` collects typed values and rejects `string_view`
  members at compile time. Diagnostics are rebased to the full stream with
  `/<document-index>...` paths (framing errors use `/<next-document-index>`).
- `reflect.json.validate` provides `validate`/`is_valid` and
  `validate_many`/`is_valid_many`, and re-exports clean option types plus
  top-level clean wrappers in `reflect::json`.
- `reflect.json.builder` provides fluent construction with
  `builder_options` (`duplicates = reject` by default, `max_depth = 512`
  clamped to 4096), sticky first-error latching, insertion-order preservation,
  and reflection-backed `value<T>`.
- `reflect.json.io` provides binary-safe `read_text_file`/`write_text_file`,
  `parse_file` with parser error parity, and `write_file` for documents/values;
  filesystem failures use `error_code::custom`.

## Boundaries

The scanner imports the engine, format options, SIMD, and sanitize
core/runtime (witness builds); the on-demand module imports the engine, format
options, engine reflection, scanner, pointer, SIMD, and sanitize runtime
(witness builds); neither imports the parser or serializer.
`reflect.json.lexer` imports the engine and SIMD layers and is not re-exported
by the `reflect.json` umbrella. `reflect.json.parser` imports the engine,
format options, lexer, SIMD, and sanitize core/runtime (witness builds).
`reflect.json.serializer` imports the engine, engine reflection, SIMD,
`reflect.json.float_format`, and sanitize runtime (witness builds).
`reflect.json.reflect` imports the engine, format
options, engine reflection, on-demand, and parser, and re-exports the
serializer. `reflect.json.clean` sits above the scanner, parser, and serializer,
imports SIMD, and is not imported by them. `reflect.json.patch` imports the
engine, format options, parser, and sanitize core/runtime (witness builds);
`reflect.json.stream` imports engine, format, engine reflection, on-demand,
SIMD, and sanitize core/runtime (witness builds); `validate` imports engine,
format options, SIMD, clean, scanner, and stream; `builder` imports engine,
format options, engine reflection, and serializer; `io` imports engine, format
options, parser, and serializer; `reflect.json.pointer` imports engine only;
`reflect.json.dom` imports engine, format options, parser, stream, and validate;
`reflect.json.lazy_scan` imports engine, format options, on-demand, scanner,
and SIMD; `reflect.json.float_format` has no Reflect module imports and is
imported by the serializer; `reflect.json.format` imports engine, format
contract, `reflect.format`, on-demand, parser, serializer, stream, and
validate. The engine never imports JSON or mentions format syntax. RFC
6902/6901, RFC 7464, NDJSON, and simdjson-like accessor names are external
conventions; Reflect-specific error messages, deterministic diff ordering, and
canonical/clean output are project decisions.
