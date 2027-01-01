# BEVE format (experimental, 0.x)

BEVE is a binary encoding of JSON-compatible values. Reflect provides a
BEVE frontend on top of the format-agnostic engine:

- `reflect.beve.parser`: `parse` returning an `engine::document`
- `reflect.beve.serializer`: deterministic canonical `stringify`
- `reflect.beve.format`: `tag`, `frontend`, and the ADL hooks
  `format_name`, `format_parse`, `format_stringify`
- `reflect.beve`: umbrella exporting all three modules

The frontend is experimental project API (`0.x`). The wire contract below is
deterministic, but the public module surface and canonical encoding choices
may change without notice until the core API/ABI policy is frozen.

The wire format is compatible with the Glaze BEVE value encoding (Glaze
v9.1.0, MIT license). Reflect emits the self-describing subset listed below;
it does not implement every Glaze extension.

## Integration

```cpp
import reflect;

auto doc = reflect::format::parse<reflect::beve::tag>(bytes);
auto record = reflect::format::parse_typed<MyRecord, reflect::beve::tag>(bytes);
std::string out = reflect::format::stringify_typed<MyRecord, reflect::beve::tag>(value);
```

`reflect::engine::format::parse<reflect::beve::tag>`,
`parse_typed`, `stringify_document`, `stringify`, and `format_name` are also
available. `reflect::format::validate<reflect::beve::tag>` uses the parse
fallback because BEVE has no native `format_validate` hook. There are no
stream, on-demand, builder, clean, pointer, or patch modules for BEVE.

## Wire encoding

All multi-byte integers and floating-point payloads are little-endian.
Compressed integers encode the low two bits of the first byte as a width
selector (`0` = 1 byte, `1` = 2 bytes, `2` = 4 bytes, `3` = 8 bytes) and the
value is the little-endian word shifted right by two bits.

| Value | Encoding |
| --- | --- |
| null | `0x00` |
| boolean | `0x08` false, `0x18` true |
| float | `0x41` f32 + 4 bytes, `0x61` f64 + 8 bytes |
| signed integer | `0x09` i8, `0x29` i16, `0x49` i32, `0x69` i64 + payload |
| unsigned integer | `0x11` u8, `0x31` u16, `0x51` u32, `0x71` u64 + payload |
| string | `0x02`, compressed byte length, raw bytes |
| object | `0x03`, compressed member count, then key length, key bytes, value per member |
| generic array | `0x05`, compressed element count, then values |
| typed numeric array | `0x04 \| type << 3 \| width << 5`, compressed count, packed values |
| typed boolean array | `0x1C`, compressed count, LSB-first packed bits (padding bits zero) |
| typed string array | `0x3C`, compressed count, then length + bytes per string |
| aligned typed array | `0x5C`; parsed input is rejected as unsupported |

Object keys in the supported encoding are strings (tag `0x03`). Numeric-keyed
objects, extension tags (`0x06`, `0x0E`, `0x1E`), 128-bit and half-precision
numbers, and aligned typed arrays are rejected with `error_code::syntax`.

Unsigned integers up to `INT64_MAX` are stored as engine integers. Unsigned
values above `INT64_MAX` and the `INT64_MAX + 1` value cannot be represented
by the engine document integer storage, so the parser stores their exact
numeric value as a `double`, matching JSON parsing of integer lexemes outside
the int64 range.

### Canonical stringification

`format_stringify` emits one deterministic encoding for an engine document:

- null `0x00`; boolean `0x08`/`0x18`
- every engine integer as `0x69` (i64) plus 8 bytes
- every engine floating value as `0x61` (f64) plus 8 bytes, preserving the
  IEEE-754 bit pattern including `-0.0` and non-finite values
- strings as `0x02`, compressed length, raw bytes
- objects as `0x03`, compressed count, members in document order
- arrays as `0x05`, compressed count, elements in document order

Typed arrays are accepted on input for interoperability with Glaze encoders
but canonical document output always uses the generic array tag and fixed
i64/f64 scalar tags, because the engine document is type-erased. The
serializer does not validate UTF-8 or enforce parse limits; it writes document
bytes as stored.

## Parse options

The frontend implements the shared `reflect::engine::format::parse_options`
contract:

- `max_depth` (default 512, clamped through `effective_max_depth` to
  `hard_max_depth` = 4096): `max_depth == 0` rejects every document at offset
  0 with `error_code::max_depth`; containers deeper than the limit fail at the
  container tag offset. Scalars are allowed at the deepest permitted level.
- `validate_utf8` (default true): validates string payloads, object keys, and
  string typed-array elements on raw bytes (overlong forms, surrogates,
  truncated sequences, and code points above `U+10FFFF` are rejected with
  `error_code::invalid_utf8` at the start of the offending byte sequence).
  When false, raw bytes are stored unchanged.
- `duplicates` (default `last_wins`): object duplicate keys are resolved by
  `last_wins`, `first_wins`, or rejected with `error_code::duplicate_key` at
  the duplicate key length prefix. The first occurrence's position is kept.
- `allow_trailing` (default false): when false, bytes after the single root
  value fail with `error_code::trailing_data` at the first trailing byte; when
  true, trailing bytes are ignored.

## Error model

All failures are returned as `reflect::engine::error` values; parsing does not
throw for malformed input. Parsing calls `engine::locate_error` so `line` and
`column` are populated from the byte offset. Error codes and offsets:

- `unexpected_eof`: truncated or empty input; offset is `input.size()`,
  including when a declared count cannot fit in the remaining bytes.
- `syntax`: invalid tag, invalid boolean tag, unsupported wire feature,
  invalid boolean-array padding, or unsupported number/typed-array type.
- `out_of_range`: a compressed integer exceeds the 2^48 safety limit, or a
  string/key length exceeds the engine's 32-bit document length limit.
- `invalid_utf8`: invalid UTF-8 when `validate_utf8` is enabled.
- `max_depth`: depth limit exceeded.
- `trailing_data`: unconsumed bytes when `allow_trailing` is false.
- `duplicate_key`: duplicate object key when `duplicates == reject`.

Parse errors have no path. Temporary document conversion limits reported by
the engine builder surface as `out_of_range`. Typed conversion errors after a
successful parse come from the engine reflection layer with its usual codes
and paths.

## Tests

`tests/beve/test_beve.cpp` contains deterministic golden-byte, round-trip,
typed reflection, typed-array, malformed/truncation, option-forwarding, UTF-8,
duplicate-key, depth, trailing-data, diagnostics, and Glaze-produced golden
vector parity tests. `tests/fuzz/fuzz_beve.cpp` is the Clang libFuzzer target
covering parsing, option variants, DOM lookup, and serializer round-trips.
`benchmarks/glaze_suite` includes `beve_parse_medium`, `beve_stringify_medium`,
and `beve_roundtrip_medium` rows on identical Glaze-produced BEVE bytes with
equal semantic/output checksums between Glaze v9.1.0 and Reflect; these rows
are smoke-verified in `benchmarks/GLAZE_SUITE.md` and run in the paired
benchmark harness. Full Glaze BEVE variant-depth benchmarks and on-demand or
stream frontends are not applicable to this document frontend increment.
