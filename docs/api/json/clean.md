# `reflect.json.clean` API reference

Module: `reflect.json.clean` (`import reflect.json.clean;`). Namespace:
`reflect::json::clean`. Experimental project API.

Deterministic JSON cleanup and inspection utilities. Every function validates
strict RFC 8259 JSON and returns `engine::result<...>`. Malformed input returns
an error with `code`, byte `offset`, 1-based `line`/`column`, and a message.
Clean functions take no `parse_options`: they use the default `512` nesting
limit, reject trailing data, and always require strict UTF-8 validation. There
is intentionally no heuristic repair or lenient fix function; comments,
trailing commas, missing punctuation, and invalid escapes are rejected.

Top-level convenience aliases and wrappers in `reflect::json` are provided by
[`reflect.json.validate`](validate.md); `reflect::json::clean` remains the
authoritative implementation.

## Options and result types

```cpp
struct pretty_options {
  std::size_t indent = 2;
  bool sort_keys = false;
  bool trailing_newline = false;
};

struct canonical_options {
  engine::format::duplicate_keys duplicates =
      engine::format::duplicate_keys::last_wins;
  bool ascii_only = false;
};

struct prune_options {
  bool remove_nulls = true;
  bool remove_empty_arrays = true;
  bool remove_empty_objects = true;
};

enum class conflict_policy : std::uint8_t {
  prefer_left,
  prefer_right,
  reject,
};

struct merge_options {
  conflict_policy policy = conflict_policy::prefer_right;
  bool concat_arrays = false;
};

struct digest {
  std::uint64_t value = 0;
  std::string hex() const; // 16 lowercase zero-padded hex characters
  bool operator==(const digest&) const = default;
};
```

`pretty_options::indent` must not exceed `reflect::json::max_pretty_indent`
(65536); larger values return `out_of_range` with message
`indent exceeds maximum supported value` at offset 0, line 0, and column 0.
This validation runs before input parsing.

`canonical_options::ascii_only` is the canonical cleanup spelling for the
same output choice as `write_options::escape_non_ascii`. A future breaking
rename of `ascii_only` to `escape_non_ascii` is planned; when it happens,
migrate `.ascii_only = true` to `.escape_non_ascii = true`. The field is not
renamed in the current API.

## Functions

```cpp
engine::result<std::string> minify(std::string_view input);
engine::result<std::string> pretty(std::string_view input,
                                   const pretty_options& options = {});
engine::result<std::string> canonical(std::string_view input,
                                      const canonical_options& options = {});
engine::result<std::string> prune(std::string_view input,
                                  const prune_options& options = {});
engine::result<std::string> merge(std::string_view left,
                                  std::string_view right,
                                  const merge_options& options = {});
engine::result<digest> fingerprint(std::string_view input);
engine::result<std::string> shape(std::string_view input);
```

### `minify`

Validates with the scanner under default options and removes insignificant
whitespace (`0x20`, `\t`, `\n`, `\r`) outside strings. It is token-preserving:
all scalar and key lexemes, member/element order, duplicate keys, escapes, and
number spellings are kept exactly (`[ 1.0 , 1e+2 , -0 , 0.50 ]` becomes
`[1.0,1e+2,-0,0.50]`). Whitespace inside strings is preserved. Output has no
trailing newline. Number lexemes are not range-checked, so `1e999` is preserved
as a valid number token.

### `pretty`

Validates and reformats from the scanner tape, preserving all scalar and key
lexemes (escapes and number spellings are not normalized; duplicate members are
kept). Output format:

- Objects use `"key": value` with one space after the colon.
- Members/elements are separated by `,\n` and indented by `indent * depth`
  spaces; `indent = 0` emits newlines with no indentation.
- Empty objects are `{}`, empty arrays are `[]`; scalar roots are emitted as-is
  without leading or trailing whitespace.
- `sort_keys` sorts object members recursively by decoded key UTF-8 byte order
  (unsigned byte comparison) and is stable for duplicate keys.
- `trailing_newline` appends one `\n` (including after scalar roots).
- Number lexemes are not range-checked (`1e999` is preserved).

### `canonical`

Produces a deterministic canonical spelling (a project-defined
canonicalization, not a claim of RFC 8785 JCS conformance):

- No insignificant whitespace.
- Object keys are decoded, deduplicated according to `duplicates`, and sorted
  by unsigned UTF-8 byte order at every level. With `reject`, a duplicate key
  fails with `duplicate_key`, message `duplicate object key`, at the duplicate
  key's offset. With `last_wins` the last value survives; with `first_wins` the
  first value survives. Duplicate validation uses decoded keys.
- Strings are decoded and re-escaped minimally: `"`, `\`, `\b`, `\f`, `\n`,
  `\r`, `\t` use short escapes; other bytes below `0x20` use lowercase
  `\u00xx`; `/` is not escaped. Non-ASCII UTF-8 is emitted raw unless
  `ascii_only` is true, in which case code points are emitted as lowercase
  `\uXXXX`, with surrogate pairs above `U+FFFF`. The ASCII DEL byte `0x7f` is
  emitted raw in both modes.
- Numbers: an integer lexeme that fits `int64_t` is emitted as its exact
  decimal form (`-0` becomes `0`). Otherwise the value is parsed as a shortest
  round-trip `double` via `std::from_chars`/`std::to_chars`; negative zero
  normalizes to `0`, subnormal/underflow values below range become `0`, and
  overflow or non-finite results fail with `number_out_of_range`, message
  `number out of range`, at the number offset. All number tokens are validated
  before output, including numbers in duplicate members that deduplication
  later discards. Examples: `1.0` -> `1`, `1.50` -> `1.5`, `1e2` -> `100`,
  `1e-400` -> `0`.
- Canonical output is idempotent: `canonical(canonical(x)) == canonical(x)`.

### `prune`

Parses a DOM with default parse options, then recursively drops selected values
from arrays and objects: `null` when `remove_nulls`, empty arrays when
`remove_empty_arrays`, and empty objects when `remove_empty_objects`. This is
recursive: containers that become empty after pruning are themselves dropped
when enabled. Member/element order is preserved. The root is never dropped: an
array that becomes empty emits `[]`, an equivalent object emits `{}`, and a root
`null` emits `null`. Remaining scalars such as `0`, `false`, and `""` are kept.
Output is compact JSON via the DOM serializer, so strings and numbers are
normalized to DOM values (`\u00e9` becomes raw UTF-8, `1.50` becomes `1.5`,
`-0` becomes `0`). Input numbers are subject to DOM parser range rules
(overflow/underflow rejected).

### `merge`

Deep-merges two JSON documents parsed with default parse options:

- When both values are objects, keys from `left` keep their order and are
  merged in place: matching keys recurse, and keys only in `left` are copied.
  Keys only in `right` are appended in their original right-hand order.
- When both values are arrays and `concat_arrays` is true, the result is `left`
  followed by `right` (shallow concatenation of copied elements).
- Otherwise, deep-equal values keep the left value (object equality is member
  order independent; array equality is order sensitive). Different kinds
  (including integer vs floating) are conflicts, not equal values.
- Conflicts are resolved by `policy`: `prefer_left`, `prefer_right`, or
  `reject`. `reject` returns `error_code::conflict`, message `"merge conflict"`,
  and a pointer-like `path` assembled from object keys with `~0`/`~1` escaping
  (for example `/a/b` or `/a~1b`). A root-level conflict has an empty path.
  Reject errors have offset 0, line 0, and column 0 (no location).
- Output is compact JSON via the DOM serializer, so decoded strings and
  normalized numbers follow DOM rules. `merge(" null ", " null ")` emits `null`.

### `fingerprint`

Computes a non-cryptographic FNV-1a 64-bit content fingerprint over
`canonical(input)` with default canonical options (`duplicates = last_wins`,
`ascii_only = false`). Offset basis is `14695981039346656037`; prime is
`1099511628211`; each canonical byte is XORed then multiplied. `digest::hex()`
returns 16 lowercase zero-padded hex characters. The digest is invariant to
whitespace, object key order, escaped vs raw spellings, and equivalent number
spellings (`1.0` and `1` share a digest), and changes when content changes.
Invalid input or canonical number overflow returns the corresponding error. It
is not suitable for security or collision-resistant use.

### `shape`

Produces a deterministic structural summary as compact JSON:

- Scalar types are `null`, `boolean`, `integer`, `number` (floating), and
  `string`.
- Arrays merge their element shapes into `items`: `integer` + `number` widens
  to `number`; other kind mismatches become `mixed` (with no nested details);
  objects merge their fields; arrays merge their item shapes. An empty array
  emits only `{"type":"array"}` without `items`.
- Object fields are sorted by unsigned UTF-8 byte order. Field shapes are
  merged when objects merge. `required` lists keys present in every merged
  object; for a single object it lists all keys (also sorted byte-wise). If an
  object merges with a non-object or an array with a non-array, the result is
  `{"type":"mixed"}`.
- Output key order is fixed: `type` first, then `items` for arrays, or `fields`
  then `required` for objects. Output JSON strings use minimal decoding/escaping
  compatible with canonical string output with `ascii_only = false`.
- Malformed input or out-of-range DOM numbers fail with the underlying parse
  error. There is no guessing or repair.

Example: `shape(R"({"b":1,"a":"x"})")` returns
`{"type":"object","fields":{"a":{"type":"string"},"b":{"type":"integer"}},"required":["a","b"]}`.

## Error contract

- Structural/syntax errors originate from the scanner or parser and carry
  `code`, byte `offset`, `message`, and located 1-based `line`/`column`.
- `pretty` option validation returns `out_of_range`, message
  `indent exceeds maximum supported value`, offset 0, line 0, and column 0
  before reading the input.
- `canonical` number overflow/non-finite failures use `number_out_of_range`,
  message `number out of range`, at the offending number offset (located).
- `canonical` duplicate `reject` failures use `duplicate_key`, message
  `duplicate object key`, at the duplicate key offset (located).
- `merge` conflict failures use `conflict`, message `merge conflict`, path
  with escaped keys, offset 0, line 0, column 0.
- `fingerprint` and `shape` propagate canonical/parser errors unchanged.

## Ownership and thread safety

Every function returns new output strings/digests and shares no mutable state
between calls. All functions are reentrant and safe to call concurrently with
independent inputs. None of them throws on malformed input; allocation
failures can propagate as `std::bad_alloc`.
