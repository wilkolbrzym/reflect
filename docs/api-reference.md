# API reference

Reflect is experimental. Every Reflect-specific symbol below is
**experimental / original project API** and may change without notice.
Standard C++ types, language mechanisms, RFC conventions, and third-party
tools are listed separately at the end as **non-original / standard** elements.

Legend:

- `[ORIGINAL-EXP]` - custom Reflect API, experimental.
- `[STANDARD]` - standard library, C++ language mechanism, RFC convention, or
  external third-party tool; not invented by Reflect.

All project code is imported through C++26 named modules. The umbrella module
is `import reflect;`.

## Module map

| Module | Import path | Contents |
| --- | --- | --- |
| `reflect` | `import reflect;` | Umbrella: `reflect.simd`, `reflect.engine`, `reflect.engine.reflection`, `reflect.engine.format`, `reflect.json` |
| `reflect.simd` | `import reflect.simd;` | ISA detection, dispatch, override, block masks, scans, number parsing |
| `reflect.engine` | `import reflect.engine;` | Compact arena document, `value`, `builder`, `error_code`, `error`, `kind`, `result`, diagnostics |
| `reflect.engine.reflection` | `import reflect.engine.reflection;` | ADL `field`, `to_document`, `from_document`, `from_value` |
| `reflect.engine.format` | `import reflect.engine.format;` | Generic format contract, `parse_options`, `duplicate_keys`, adapters |
| `reflect.json.scanner` | `import reflect.json.scanner;` | SIMD structural pass, validation, compact token tape |
| `reflect.json.clean` | `import reflect.json.clean;` | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| `reflect.json.ondemand` | `import reflect.json.ondemand;` | Lazy zero-copy document/value, views, pointer lookup, typed parse and get |
| `reflect.json.lexer` | `import reflect.json.lexer;` | Low-level cursor/legacy lexer API |
| `reflect.json.parser` | `import reflect.json.parser;` | DOM parser entry point |
| `reflect.json.serializer` | `import reflect.json.serializer;` | JSON serialization with `write_options` |
| `reflect.json.reflect` | `import reflect.json.reflect;` | JSON aliases, typed `parse<T>` / `stringify<T>`, checked DOM access |
| `reflect.json` | `import reflect.json;` | JSON umbrella exporting scanner, clean, on-demand, parser, serializer, reflection |

## `reflect.simd` - original/experimental

- `[ORIGINAL-EXP]` `enum class isa : std::uint8_t { swar, sse2, sse42, avx2, avx512, neon };`
  Runtime ISA identifiers.
- `[ORIGINAL-EXP]` `struct block_masks { std::uint64_t whitespace, structural, quote, backslash, control, non_ascii, digits; };`
  Bit `i` corresponds to byte `i` of a 64-byte block. Bits beyond a short tail
  are zero.
- `[ORIGINAL-EXP]` `std::string_view isa_name(isa) noexcept;`
- `[ORIGINAL-EXP]` `bool parse_isa_name(std::string_view, isa&) noexcept;`
  Accepts `swar`, `sse2`, `sse42`/`sse4.2`, `avx2`, `avx512`/`avx512bw`, `neon`.
- `[ORIGINAL-EXP]` `isa best_isa() noexcept;`
  Best supported ISA on the current CPU.
- `[ORIGINAL-EXP]` `bool is_isa_supported(isa) noexcept;`
- `[ORIGINAL-EXP]` `isa active_isa() noexcept;`
  Explicit override, else `REFLECT_ISA` environment variable, else `best_isa()`.
- `[ORIGINAL-EXP]` `bool set_isa_override(isa) noexcept;`
  Forces a supported ISA; returns false and leaves state unchanged otherwise.
- `[ORIGINAL-EXP]` `void clear_isa_override() noexcept;`
- `[ORIGINAL-EXP]` `block_masks classify_block(const char* data) noexcept;`
  Classifies exactly 64 readable bytes.
- `[ORIGINAL-EXP]` `block_masks classify_tail(const char* data, std::size_t size) noexcept;`
  Safe for `0..64` bytes; masks tail padding out.
- `[ORIGINAL-EXP]` `std::size_t scan_plain_run(std::string_view text, std::size_t pos) noexcept;`
  First byte that is not a plain unescaped ASCII string byte (quote,
  backslash, control `< 0x20`, or `>= 0x80`).
- `[ORIGINAL-EXP]` `std::size_t skip_whitespace(std::string_view text, std::size_t pos) noexcept;`
  Skips JSON whitespace `0x20`, `\t`, `\n`, `\r`.
- `[ORIGINAL-EXP]` `bool parse_u64_digits(const char* data, std::size_t size, std::uint64_t& out) noexcept;`
  Parses `1..19` ASCII digits (no sign, no leading-zero rule).
- `[ORIGINAL-EXP]` `bool parse_i64_fast(const char* data, std::size_t size, std::int64_t& out) noexcept;`
  Parses an optional `-` plus digits with `int64_t` range checking.
- `[ORIGINAL-EXP]` `block_masks classify_block_reference(const char* data) noexcept;`
  Scalar reference classifier exported for differential tests.
- `[ORIGINAL-EXP]` Internal partition kernels:
  `classify_block_swar/sse2/sse42/avx2/avx512/neon`. These are implementation
  details of the dispatch table, not a stable public API.

Compiler notes: on GCC x86 ISA partitions are compiled with per-source flags
(`-msse4.2`, `-mavx2`, `-mavx512f -mavx512bw`); on Clang they use function
target attributes. NEON is compiled when targeting AArch64. The AVX-512 path
requires AVX-512F + AVX-512BW; the SSE2 path is the x86-64 baseline.

## `reflect.engine` - original/experimental

### Error model and diagnostics

- `[ORIGINAL-EXP]` `enum class kind : std::uint8_t { null_value, boolean, integer, floating, string, array, object };`
- `[ORIGINAL-EXP]` `enum class error_code : std::uint16_t` with values:
  `syntax`, `unexpected_eof`, `invalid_literal`, `invalid_string`,
  `invalid_escape`, `invalid_utf8`, `invalid_number`, `number_out_of_range`,
  `max_depth`, `trailing_data`, `type_mismatch`, `missing_key`,
  `missing_field`, `unknown_field`, `duplicate_key`, `out_of_range`,
  `invalid_pointer`, `conflict`, `custom`.
  `unknown_field` is reserved for schema extensions; current reflection ignores
  unknown object fields. `custom` is used for non-syntax failures such as an
  input larger than 32-bit offsets; format frontends may use it for other
  custom failures.
- `[ORIGINAL-EXP]` `std::string_view error_code_name(error_code) noexcept;`
  Returns the enumerator name; unknown numeric values return `"custom"`.
- `[ORIGINAL-EXP]` `struct error`:
  - `std::size_t offset = 0;` byte offset in the original input.
  - `std::string message;` human-readable diagnostic.
  - `error_code code = error_code::syntax;`
  - `std::uint32_t line = 0;` 1-based line, 0 until located.
  - `std::uint32_t column = 0;` 1-based byte column, 0 until located.
  - `std::string path;` pointer-like field/index path using `~0` for `~` and
    `~1` for `/`, for example `/address/zip` or `/scores/1`.
  - Constructors: `error()`; backward-compatible `error(std::size_t offset,
    std::string message)`; and `error(offset, message, error_code code,
    std::uint32_t line = 0, std::uint32_t column = 0,
    std::string path = {})`.
- `[ORIGINAL-EXP]` `void locate_error(std::string_view input, error& value) noexcept;`
  Fills `line` and `column` from `offset` when `line == 0`. Offsets beyond the
  input are clamped to `input.size()`. Existing nonzero line information is
  preserved. Columns count bytes from the line start, not Unicode code points;
  only `\n` starts a new line. Callers that have the source input call this on
  the error path, so parser, scanner, on-demand, and clean failures carry
  1-based line/column information.
- `[ORIGINAL-EXP]` `std::string format_error(std::string_view input, const error& value);`
  Renders a diagnostic: `line L, column C (byte B): message` when line is known,
  otherwise `byte B: message`; appends ` at <path>` when `path` is nonempty;
  then appends the source line and a caret under the failing byte when the line
  is nonempty. It is format-neutral and never throws.
- `[ORIGINAL-EXP]` `template <class T> using result = std::expected<T, error>;`

Errors carry `code` and `path` across all layers:

- Scanner, DOM parser, lexer, on-demand parse, and all `clean` functions return
  syntax/structure codes such as `unexpected_eof`, `invalid_literal`,
  `invalid_string`, `invalid_escape`, `invalid_utf8`, `invalid_number`,
  `number_out_of_range`, `max_depth`, `trailing_data`, and `duplicate_key`.
- Reflection and checked access use `type_mismatch`, `missing_key`,
  `missing_field`, `out_of_range`, `number_out_of_range`, `invalid_pointer`,
  and `conflict`. Paths are prefixed with each object key or array index.
- DOM `get`/`get_path` and engine `from_value` conversion errors are created
  from DOM nodes that do not retain source offsets: they have `offset == 0`,
  `line == 0`, `column == 0`, and a populated `path`. `format_error` then
  renders the byte-0 fallback plus the path and caret.

### Document, value, and builder

- `[ORIGINAL-EXP]` `class document` (move-only; node 0 is null):
  - `value root() const noexcept;`
  - `std::size_t node_count() const noexcept;`
  - `std::size_t capacity() const noexcept;`
  - `std::size_t size() const noexcept;` root value size.
  - `bool empty() const noexcept;` true when root value size is zero.
  - `kind type() const noexcept;` root kind.
  - `bool contains(std::string_view key) const noexcept;` root object key test.
  - `value operator[](std::string_view key) const noexcept;` root key lookup.
  - `value operator[](std::size_t index) const noexcept;` root element/member
    by position.
  - Integral `operator[](I)` overload (excluding `bool` and `char`) so `v[0]`
    selects the positional overload unambiguously; negative signed values are
    converted to `size_t` and therefore miss.
- `[ORIGINAL-EXP]` `class value` (lightweight view into a document):
  - Type checks: `kind type() const noexcept;`, `is_null`, `is_bool`,
    `is_int64`, `is_double`, `is_number`, `is_string`, `is_array`, `is_object`.
  - Unchecked conversions: `bool as_bool`, `std::int64_t as_int64`,
    `double as_double`, `std::string_view as_string`; wrong types return zero
    or empty.
  - Structure: `std::size_t size() const noexcept;`, `bool empty() const noexcept;`,
    `bool contains(std::string_view) const noexcept;`,
    `value operator[](std::string_view key) const noexcept;`,
    `value operator[](std::size_t index) const noexcept;`,
    integral `operator[](I)` (excluding `bool` and `char`),
    `std::string_view key_at(std::size_t index) const noexcept;`,
    `std::optional<value> find(std::string_view key) const noexcept;`.
    `size()` is the array/object element count or string byte length; scalars
    have size 0. `operator[](std::size_t)` reads an array element or an object
    member by position. Missing keys, wrong kinds, and out-of-range indices
    return the null view.
  - Strings/keys are views into document-owned storage while the document is
    alive.
- `[ORIGINAL-EXP]` `class builder` (bottom-up construction):
  - `builder();`
  - `std::uint32_t make_null();`
  - `std::uint32_t make_bool(bool);`
  - `std::uint32_t make_int64(std::int64_t);`
  - `std::uint32_t make_double(double);`
  - `std::uint32_t make_string(std::string_view);`
  - `struct object_entry { std::string_view key; std::uint32_t value; };`
  - `void reserve(std::size_t nodes, std::size_t text_bytes = 0, std::size_t elements = 0, std::size_t members = 0);`
  - `std::uint32_t make_array(std::vector<std::uint32_t>);`
  - `std::uint32_t make_array_from(const std::uint32_t* elements, std::size_t count);`
  - `std::uint32_t make_object(std::vector<object_entry>);`
  - `std::uint32_t make_object_from(const object_entry* members, std::size_t count);`
  - `document finish(std::uint32_t root_index);`

Document nodes are compact (16 bytes or less); `document` owns its node,
element, member, and text arenas. Builder indices are 0-based; node 0 is
always the initial null node.

## `reflect.engine.reflection` - original/experimental

- `[ORIGINAL-EXP]` `template <class T> struct field { std::string_view name; T member; };`
- `[ORIGINAL-EXP]` ADL customization point:
  `auto reflect_fields(const T&) { return std::tuple{field{...}, ...}; }`
  defined in the namespace of `T`.
- `[ORIGINAL-EXP]` `template <class T> document to_document(const T& input);`
- `[ORIGINAL-EXP]` `template <class T> result<T> from_document(const document& doc);`
- `[ORIGINAL-EXP]` `template <class T> result<T> from_value(const value& input);`
  Checked conversion from a DOM value view.

Supported value types: `bool`, integral types (unsigned values above
`INT64_MAX` become `double`; narrow/unsigned reads are range checked), floating
point (non-finite values become `null` on `to_document` and are rejected with
`number_out_of_range` on conversion), `std::string`, `std::string_view` (read as
a view into the document), `std::vector<T>`, `std::optional<T>`, and nested
types with `reflect_fields`. Conversion errors carry codes
(`type_mismatch`, `missing_field`, `out_of_range`, `number_out_of_range`,
`custom`) and a path assembled from field names and vector indices, with
`~0`/`~1` escaping. Messages preserve `missing field 'x'`, `field 'x': ...`,
`expected ...`, `integer out of range`, and `number out of range`. Unknown
object keys are ignored.

## `reflect.engine.format` - original/experimental

- `[ORIGINAL-EXP]` `enum class duplicate_keys : std::uint8_t { last_wins, first_wins, reject };`
  Policy for duplicate object keys. `last_wins` is the default and keeps the
  first key position; `first_wins` keeps the first value and position; `reject`
  fails the parse with `error_code::duplicate_key` at the duplicate key.
- `[ORIGINAL-EXP]` `struct parse_options { std::size_t max_depth = 512; bool allow_trailing = false; bool validate_utf8 = true; duplicate_keys duplicates = duplicate_keys::last_wins; };`
- `[ORIGINAL-EXP]` `template <class Format> concept format_frontend;`
  Requires a default-constructible tag with ADL hooks:
  - `std::string_view format_name(const Tag&);`
  - `result<document> format_parse(const Tag&, std::string_view, parse_options);`
  - `std::string format_stringify(const Tag&, const document&);`
- `[ORIGINAL-EXP]` `template <class Format> inline constexpr bool is_format_frontend_v;`
- `[ORIGINAL-EXP]` `template <class Format> result<document> parse(std::string_view, parse_options = {});`
- `[ORIGINAL-EXP]` `template <class Format, class T> result<T> parse_typed(std::string_view, parse_options = {});`
- `[ORIGINAL-EXP]` `template <class Format> std::string stringify_document(const document&);`
- `[ORIGINAL-EXP]` `template <class Format, class T> std::string stringify(const T&);`
- `[ORIGINAL-EXP]` `template <class Format> constexpr std::string_view format_name();`

The adapter forwards the complete `parse_options` value unchanged. Formats
that support duplicate-key policy apply it consistently and must fail with
`duplicate_key` when `duplicates == reject`; see `docs/format-guide.md`.

## `reflect.json.scanner` - original/experimental

- `[ORIGINAL-EXP]` `inline constexpr std::size_t max_depth = 512;`
- `[ORIGINAL-EXP]` `enum class token_kind : std::uint8_t { null_value, false_value, true_value, number, string, string_escaped, array, object };`
- `[ORIGINAL-EXP]` `struct token { std::uint32_t begin, end, subtree_end, count; token_kind kind; bool is_container() const noexcept; bool is_string() const noexcept; };`
- `[ORIGINAL-EXP]` `class structural_index` (move-only):
  - `static result<structural_index> build(std::string_view input, const format::parse_options& options = {});`
  - `const std::vector<token>& tokens() const noexcept;`
  - `const token& at(std::size_t index) const noexcept;`
  - `std::size_t size() const noexcept;`
  - `bool empty() const noexcept;`
- `[ORIGINAL-EXP]` `result<structural_index> build(std::string_view input, const format::parse_options& options = {});`
- `[ORIGINAL-EXP]` `result<structural_index> scan_only(std::string_view input);`
- `[ORIGINAL-EXP]` `bool decode_string(std::string_view raw_body, std::size_t content_offset, std::string& out, error& error);`
- `[ORIGINAL-EXP]` `bool validate_string(std::string_view raw_body, std::size_t content_offset, error& error);`

The scanner validates RFC 8259 syntax, escapes, surrogate pairs, raw UTF-8
when `validate_utf8` is true, number grammar, nesting depth (`max_depth`), and
trailing data when `allow_trailing` is false. With `duplicates == reject`, it
rejects duplicate decoded object keys with `duplicate_key` at the second key
token. With `validate_utf8 == false`, raw bytes in strings are not validated as
UTF-8, while `\u` escapes, surrogate pairs, and all other syntax checks still
run strictly. It reads input without requiring padding and keeps a compact
preorder tape. Errors carry `code`, `line`, and `column`.

## `reflect.json.ondemand` - original/experimental

- `[ORIGINAL-EXP]` `class document` (move-only view over caller input + tape):
  - `static result<document> parse(std::string_view input, const format::parse_options& options = {});`
  - `void rebind_input(std::string_view input) noexcept;`
  - `std::string_view input() const noexcept;`
  - `std::size_t size() const noexcept; bool empty() const noexcept; bool valid() const noexcept;`
  - `value root() const noexcept;`
  - `value operator[](std::string_view key) const noexcept;`
  - `value operator[](std::size_t index) const noexcept;`
    and integral `operator[](I)` (excluding `bool` and `char`).
  - `value at(std::string_view json_pointer) const noexcept;`
  - `bool contains(std::string_view key) const noexcept;`
  - `kind type() const noexcept; std::string_view raw() const noexcept;`
  - `template <class T> result<T> get() const;`
  - `template <class T> result<T> get(std::string_view key) const;`
  - `template <class T> result<T> get_path(std::string_view pointer) const;`
  - `template <class T> result<T> to() const;` alias of `get<T>()`.
  - `format::duplicate_keys duplicate_policy() const noexcept;`
  - `const scanner::structural_index& index() const noexcept;`
  - `std::size_t token_count() const noexcept;`
- `[ORIGINAL-EXP]` `class value` (copyable lazy view):
  - `valid()`, `failed()`, `offset()`, `source()`, `type()`, `is_null/is_bool/is_int64/is_double/is_number/is_string/is_array/is_object`.
  - `as_bool()`, `as_int64()`, `as_double()`, `as_string()` (ergonomic
    unchecked conversions; strings decode into document scratch when escaped).
  - `get_string()`, `get_int64()`, `get_double()` returning `result<...>`.
  - `raw()`, `raw_string()`, `raw_json_token()`.
  - `size()`, `empty()`, `contains(key)`, `operator[](key)`,
    `operator[](index)`, integral `operator[](I)` (excluding `bool` and
    `char`), `at(pointer)`, `key_at(index)`, `find(key)`.
  - `elements()` -> `array_view`, `members()` / `items()` -> `object_view`.
  - `template <class T> result<T> get() const;`
  - `template <class T> result<T> get(std::string_view key) const;`
  - `template <class T> result<T> get_path(std::string_view pointer) const;`
  - `template <class T> result<T> to() const;` alias of `get<T>()`.
- `[ORIGINAL-EXP]` `struct member_view { std::string_view key; value value; };`
  Supports structured bindings: `for (auto [key, val] : root.items())`.
- `[ORIGINAL-EXP]` `class array_view` (`begin`, `end`, `size`, `empty`).
- `[ORIGINAL-EXP]` `class object_view` (`begin`, `end`, `size`, `empty`).
- `[ORIGINAL-EXP]` `class owning_document` (move-only, owns a `std::string`):
  `input`, `size`, `empty`, `root`, `operator[]` (key, index, integral),
  `at`, `contains`, `raw`, `get<T>()`, `get<T>(key)`, `get_path<T>(pointer)`,
  `to<T>()`, `as_document`.
- `[ORIGINAL-EXP]` `result<document> parse(std::string_view input, const format::parse_options& options = {});`
- `[ORIGINAL-EXP]` `result<owning_document> parse_owning(std::string input, const format::parse_options& options = {});`
- `[ORIGINAL-EXP]` `template <class T> result<T> parse(std::string_view input, const format::parse_options& options = {});`

On-demand validation is eager over the complete input (subject to
`parse_options`); value conversion is lazy. `parse_options` is forwarded to the
scanner, so `max_depth`, `allow_trailing`, `validate_utf8`, and duplicate-key
policy apply identically to DOM, on-demand, scanner, and owning parses.
Duplicate lookups follow the configured policy: `last_wins` returns the last
occurrence, `first_wins` returns the first, and `reject` makes the parse fail
with `duplicate_key`. Object iteration still visits duplicate members in
source order.

Unescaped strings are zero-copy views into the input. Escaped strings are
decoded into a per-document scratch deque with stable element addresses for
the document lifetime. JSON Pointer `at()` implements RFC 6901 (`~0` -> `~`,
`~1` -> `/`; array indices are decimal without leading zeros) and returns a
failed/null value on error. Checked `get<T>()`, `get<T>(key)`, and
`get_path<T>(pointer)` return `result<T>` diagnostics with codes and pointer
paths; failures include `type_mismatch`, `missing_key`, `missing_field`,
`out_of_range`, `invalid_pointer`, and `number_out_of_range`. When the source
input is available, offsets are located with `locate_error`, yielding line and
column. Typed `parse<T>` supports the same value categories as engine
reflection. `to<T>()` remains a compatibility alias of `get<T>()`.

## `reflect.json.clean` - original/experimental

Deterministic JSON cleanup and inspection utilities. Every function validates
strict RFC 8259 JSON and returns `engine::result<...>`; malformed input returns
an error with `code`, byte `offset`, `line`, and `column`. Values are produced
from DOM or scanner data, so outputs are deterministic and independent of
formatting where the contract says so.

There is intentionally **no heuristic repair or lenient fix function**. Reflect
does not guess missing commas, quotes, brackets, or values, and does not strip
comments or trailing commas. `parse_options::validate_utf8 = false` disables
raw UTF-8 validation only; it does not repair malformed escapes or structure.

### `minify`

```cpp
engine::result<std::string> minify(std::string_view input);
```

Validates strict JSON with default options, then removes insignificant
whitespace (`0x20`, `\t`, `\n`, `\r`) outside strings. It is token-preserving:
all scalar and key lexemes, member/element order, duplicate keys, escapes, and
number spellings are kept exactly (`[ 1.0 , 1e+2 , -0 , 0.50 ]` becomes
`[1.0,1e+2,-0,0.50]`). The output has no trailing newline. Whitespace inside
strings is preserved.

### `pretty`

```cpp
struct pretty_options {
  std::size_t indent = 2;
  bool sort_keys = false;
  bool trailing_newline = false;
};

engine::result<std::string> pretty(
    std::string_view input, const pretty_options& options = {});
```

Validates and reformats from the scanner tape, preserving all scalar and key
lexemes (escapes and number spellings are not normalized; duplicate members are
kept). Objects use `"key": value` with one space after the colon; members and
elements are separated by `,\n` and indented by `indent * depth` spaces. Empty
objects are `{}`, empty arrays are `[]`; scalar roots are emitted as-is.
`sort_keys` sorts object members recursively by decoded key UTF-8 byte order
(unsigned byte comparison) and is stable for duplicate keys. `trailing_newline`
appends one `\n`.

### `canonical`

```cpp
struct canonical_options {
  engine::format::duplicate_keys duplicates =
      engine::format::duplicate_keys::last_wins;
  bool ascii_only = false;
};

engine::result<std::string> canonical(
    std::string_view input, const canonical_options& options = {});
```

Produces a deterministic canonical spelling:

- No insignificant whitespace.
- Object keys are decoded, deduplicated according to `duplicates`, and sorted
  by unsigned UTF-8 byte order at every level. With `reject`, a duplicate key
  fails with `duplicate_key` at the duplicate key's offset. With `last_wins`
  the last value survives; with `first_wins` the first value survives.
- Strings are decoded and re-escaped minimally: `"`, `\`, `\b`, `\f`, `\n`,
  `\r`, `\t` use short escapes; other bytes below `0x20` use lowercase
  `\u00xx`. Non-ASCII UTF-8 is emitted raw unless `ascii_only` is true, in which
  case it is emitted as lowercase `\uXXXX`, with surrogate pairs for code
  points above `U+FFFF`.
- Numbers: an integer lexeme that fits `int64_t` is emitted as its exact
  decimal form (so `-0` becomes `0`). Otherwise the value is parsed as a
  shortest round-trip `double` via `std::from_chars`/`std::to_chars`; `-0`
  normalizes to `0`, subnormal/underflow values below range become `0`, and
  overflow or non-finite results fail with `number_out_of_range` at the number
  offset. Thus `1.0` becomes `1`, `1.50` becomes `1.5`, `1e2` becomes `100`.
- Canonical output is idempotent: `canonical(canonical(x)) == canonical(x)`.

This form is a project-defined deterministic canonicalization, not a claim of
RFC 8785 JCS conformance.

### `prune`

```cpp
struct prune_options {
  bool remove_nulls = true;
  bool remove_empty_arrays = true;
  bool remove_empty_objects = true;
};

engine::result<std::string> prune(
    std::string_view input, const prune_options& options = {});
```

Parses a DOM (default parse options), then recursively drops selected values
from arrays and objects: `null` when `remove_nulls`, empty arrays when
`remove_empty_arrays`, and empty objects when `remove_empty_objects`. This is
recursive: containers that become empty after pruning are themselves dropped
when enabled. Member/element order is preserved. The root is never dropped: an
array that becomes empty emits `[]`, the equivalent object emits `{}`, and a
root `null` emits `null`. Remaining scalars such as `0`, `false`, and `""` are
kept. Output is compact JSON via the DOM serializer, so strings and numbers are
normalized to DOM values (`\u00e9` becomes raw UTF-8, `1.50` becomes `1.5`).

### `merge`

```cpp
enum class conflict_policy : std::uint8_t {
  prefer_left,
  prefer_right,
  reject,
};

struct merge_options {
  conflict_policy policy = conflict_policy::prefer_right;
  bool concat_arrays = false;
};

engine::result<std::string> merge(
    std::string_view left, std::string_view right,
    const merge_options& options = {});
```

Deep-merges two JSON documents parsed with default parse options:

- When both values are objects, keys from `left` keep their order and are
  merged in place: matching keys recurse, and keys only in `left` are copied.
  Keys only in `right` are appended in their original right-hand order.
- When both values are arrays and `concat_arrays` is true, the result is
  `left` followed by `right` (shallow concatenation of copied elements).
- Otherwise, deep-equal values keep the left value (object equality is member
  order independent; array equality is order sensitive). Different kinds
  (including integer vs floating) are conflicts, not equal values.
- Conflicts are resolved by `policy`: `prefer_left`, `prefer_right`, or
  `reject`. `reject` returns `error_code::conflict`, message
  `"merge conflict"`, and a pointer-like `path` assembled from object keys with
  `~0`/`~1` escaping (for example `/a/b` or `/a~1b`). A root-level conflict has
  an empty path. Reject errors have offset 0 and no line/column location.
- Output is compact JSON via the DOM serializer, so decoded strings and
  normalized numbers follow DOM rules. `merge(" null ", " null ")` emits `null`.

### `fingerprint`

```cpp
struct digest {
  std::uint64_t value = 0;
  std::string hex() const;  // 16 lowercase zero-padded hex characters
  bool operator==(const digest&) const = default;
};

engine::result<digest> fingerprint(std::string_view input);
```

Computes a non-cryptographic FNV-1a 64-bit content fingerprint over
`canonical(input)` with default canonical options (`duplicates = last_wins`,
`ascii_only = false`). Offset basis is `14695981039346656037`, prime is
`1099511628211`; each canonical byte is XORed then multiplied. It is invariant
to whitespace, object key order, escaped vs raw spellings, and equivalent
number spellings (`1.0` and `1` share a digest), and changes when content
changes. Invalid input or canonical number overflow returns the corresponding
error. It is not suitable for security or collision-resistant use.

### `shape`

```cpp
engine::result<std::string> shape(std::string_view input);
```

Produces a deterministic structural summary as compact JSON:

- Scalar types are `null`, `boolean`, `integer`, `number` (floating), and
  `string`.
- Array items are merged across all elements: `integer` + `number` widens to
  `number`; other kind mismatches become `mixed`; objects merge their fields;
  arrays merge their item shapes. An empty array emits only
  `{"type":"array"}` without `items`.
- Object fields are sorted by unsigned UTF-8 byte order. Field shapes are
  merged when objects merge. `required` lists keys present in every merged
  object; for a single object it lists all keys (also sorted byte-wise).
- Output key order is fixed: `type` first, then `items` for arrays, or `fields`
  then `required` for objects. Output JSON strings use minimal decoding/escaping
  compatible with canonical string output.
- There is no guessing or repair: malformed input fails with the underlying
  parse error.

Example: `shape(R"({"b":1,"a":"x"})")` returns
`{"type":"object","fields":{"a":{"type":"string"},"b":{"type":"integer"}},"required":["a","b"]}`.

## `reflect.json` DOM, lexer, serializer, typed reflection

- `[ORIGINAL-EXP]` Aliases in `reflect::json`:
  `using document = engine::document;`, `using value = engine::value;`,
  `using parse_options = engine::format::parse_options;`.
- `[ORIGINAL-EXP]` `reflect::json::parse(std::string_view) -> engine::result<engine::document>;`
- `[ORIGINAL-EXP]` `reflect::json::parse(std::string_view, const parse_options&) -> engine::result<engine::document>;`
- `[ORIGINAL-EXP]` `reflect::json::parse<T>(std::string_view) -> engine::result<T>;`
- `[ORIGINAL-EXP]` `reflect::json::parse<T>(std::string_view, const parse_options&) -> engine::result<T>;`
- `[ORIGINAL-EXP]` `reflect::json::parser::parse(std::string_view, const parse_options& = {}) -> engine::result<engine::document>;`
- `[ORIGINAL-EXP]` Checked DOM access:
  - `get<T>(const engine::document&) -> engine::result<T>;`
  - `get<T>(const engine::value&) -> engine::result<T>;`
  - `get<T>(const engine::document&, std::string_view key) -> engine::result<T>;`
  - `get<T>(const engine::value&, std::string_view key) -> engine::result<T>;`
  - `find_path(const engine::document&, std::string_view pointer) -> engine::result<engine::value>;`
  - `find_path(const engine::value&, std::string_view pointer) -> engine::result<engine::value>;`
  - `get_path<T>(const engine::document&, std::string_view pointer) -> engine::result<T>;`
  - `get_path<T>(const engine::value&, std::string_view pointer) -> engine::result<T>;`
    `get<T>(doc, key)` reports `type_mismatch` when the root is not an object
    and `missing_key` when absent, with path `"/" + escaped key`; conversion
    failures are prefixed with that path. Pointer helpers accept `""` as root,
    require a leading `/` otherwise, decode `~0`/`~1`, reject leading-zero
    array indices, and report `invalid_pointer`, `missing_key`, `out_of_range`,
    or `type_mismatch` with the pointer string in `path`.
- `[ORIGINAL-EXP]` `struct write_options { bool pretty = false; std::size_t indent = 2; bool sort_keys = false; bool escape_non_ascii = false; bool trailing_newline = false; };`
- `[ORIGINAL-EXP]` `std::string stringify(const engine::document&, const write_options& = {});`
- `[ORIGINAL-EXP]` `std::string stringify(const engine::value&, const write_options& = {});`
- `[ORIGINAL-EXP]` `void stringify_to(std::string& out, const engine::document&, const write_options& = {});`
- `[ORIGINAL-EXP]` `void stringify_to(std::string& out, const engine::value&, const write_options& = {});`
- `[ORIGINAL-EXP]` `template <class T> std::string stringify(const T&, const write_options& = {});`
- `[ORIGINAL-EXP]` `template <class T> void stringify_to(std::string& out, const T&, const write_options& = {});`
  `stringify_to` clears the target string and reuses its capacity. The
  serializer works from DOM values using `std::to_chars` for numbers; it does
  not preserve original lexical spellings (use `clean::pretty` or `clean::minify`
  for lexeme-preserving formatting). `sort_keys` sorts object keys recursively
  by decoded UTF-8 byte order. `escape_non_ascii` emits `\uXXXX` for non-ASCII
  code points with surrogate pairs above `U+FFFF`, and escapes invalid bytes as
  `\u00XX`. Non-finite doubles serialize as `null`.
- `[ORIGINAL-EXP]` `reflect::json::lexer::token_kind` and
  `reflect::json::lexer::cursor` (`input`, `pos`, `eof`, `peek`,
  `skip_whitespace`, `consume_literal`, `scan_string`, `scan_number`).
  This low-level cursor API is kept for compatibility and differential tests;
  its errors are classified into `error_code` values.

### JSON behavior and limits

- Strict RFC 8259 syntax by default; UTF-8 validation and surrogate pairs are
  validated unless `validate_utf8` is explicitly disabled (raw bytes only;
  escapes still validate).
- Default nesting depth limit: 512, configurable through `parse_options`.
- Duplicate object keys follow `parse_options::duplicates`: default
  `last_wins` (last value wins, first key position preserved), `first_wins`,
  or `reject` (`duplicate_key`). DOM, scanner, and on-demand lookups all honor
  the configured policy consistently.
- Trailing data is rejected by default (`trailing_data`) unless
  `allow_trailing = true`.
- Integers: `int64_t` when possible, otherwise finite `double`.
- Non-finite doubles serialize as `null`.
- Serializer defaults to compact output with UTF-8 bytes passed through; see
  `write_options` for pretty printing, key sorting, ASCII escaping, and
  trailing newlines.
- All project errors are values (`std::expected`); malformed input never throws.
- Document text storage and builder offsets use 32-bit offsets; parser input
  larger than `uint32_t` byte offsets is rejected by the scanner.

## Non-original / standard elements

These are not Reflect-invented APIs or are external tools/components:

- `[STANDARD]` C++ standard library used at API boundaries and internals:
  `std::expected` (error results), `std::string_view`, `std::string`,
  `std::vector`, `std::optional`, `std::tuple`, `std::from_chars`,
  `std::to_chars`, `std::chrono::steady_clock`, `std::mutex`/atomics,
  `std::is_*` type traits, and concepts.
- `[STANDARD]` C++ language mechanisms: C++26 named modules, ADL
  customization points (`reflect_fields`, format hooks), `std::tuple`
  structured bindings, `std::expected`, designated initializers for options.
- `[STANDARD]` Specifications and algorithms: JSON syntax and values follow
  RFC 8259; JSON Pointer follows RFC 6901; UTF-8 follows RFC 3629. FNV-1a is a
  public non-cryptographic hash algorithm (its published offset basis and prime
  are used unchanged). Error messages, duplicate-key policies, the canonical
  spelling, pruning rules, merge rules, and shape output are Reflect decisions.
- `[STANDARD]` SIMD/SWAR bit techniques used inside the custom kernels
  (comparison masks, zero-byte detection, nibble tables, PSHUFB/compare
  classification) are public implementation techniques implemented here from
  scratch; the kernels themselves are project-original experimental code.
- `[STANDARD]` Third-party tools used only for benchmarks and CI, never
  linked into the Reflect library: Glaze `v9.1.0`, simdjson `v5.5.0`, Intel
  SDE 10.17, QEMU user-mode, GitHub Actions runners, CMake, Ninja, CTest.
  Their APIs and results are documented in `benchmarks/COMPARISON.md`.
