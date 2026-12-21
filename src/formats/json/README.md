# JSON format

The JSON format is built on top of `reflect.engine` and `reflect.simd`.

| Module | Role |
| --- | --- |
| `reflect.json.scanner` | SIMD structural scan, mask/tape construction, UTF-8 checks, duplicate rejection, diagnostics |
| `reflect.json.clean` | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| `reflect.json.ondemand` | Lazy document/value view, key lookup, deferred decode, checked get/path |
| `reflect.json.lexer` | Scalar cursor, SWAR ASCII scanning, escapes, number grammar |
| `reflect.json.parser` | Recursive descent DOM parser, configurable options, located errors |
| `reflect.json.serializer` | Compact/pretty output, key sorting, ASCII escaping, buffer reuse |
| `reflect.json.reflect` | JSON aliases, checked DOM access, typed `parse<T>` and `stringify<T>` |
| `reflect.json` | Umbrella exporting scanner, clean, on-demand, parser, serializer, reflect |

The DOM parser is the eager path: it scans and materializes a flat engine
document for general access and typed conversion. The on-demand path keeps a
lazy view over the scanner output so selective key reads avoid decoding the
whole document; validation is still eager over the full input. Both paths
report structured `reflect::engine::error` values instead of throwing, with
codes, byte offsets, 1-based line/column, and pointer-like paths where
applicable (`/address/zip`, `/scores/1`, `~0`/`~1` escaped).

Public entry points live in `reflect.json`: `parse`, `parse<T>`, `stringify`,
and `stringify<T>`, plus aliases `document`, `value`, and `parse_options`.
`parse`, `parse<T>`, `ondemand::parse`, `ondemand::parse<T>`,
`ondemand::parse_owning`, `ondemand::document::parse`, and
`scanner::build` accept `parse_options`:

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
  `result<...>` with `code`, `offset`, `line`, and `column` on failure.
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

## Boundaries

The scanner imports the engine and SIMD layers; the on-demand module imports
the scanner and engine reflection; neither imports the parser or serializer.
`reflect.json.clean` sits above the scanner, parser, and serializer and is not
imported by them. The engine never imports JSON or mentions format syntax.
