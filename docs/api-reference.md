# API reference

Reflect is experimental. Every Reflect-specific symbol below is
**experimental / original project API** and may change without notice.
Standard C++ types, language mechanisms, RFC conventions, and third-party
tools are listed separately at the end as **non-original / standard** elements.

Legend:

- `[ORIGINAL-EXP]` - custom Reflect API, experimental.
- `[DERIVED]` - Reflect API or deterministic behavior whose semantics or
  naming follow an external specification or interface (for example RFC 6902
  JSON Patch, RFC 6901 JSON Pointer, RFC 7464 JSON text sequences, NDJSON, or
  simdjson-like accessor names). The implementation remains experimental
  project code, not an external dependency.
- `[STANDARD]` - standard library, C++ language mechanism, RFC convention, or
  external third-party tool; not invented by Reflect.

All library code under `src/` is imported through C++26 named modules.
Examples and test translation units are ordinary `.cpp` files that import those
modules. The umbrella module is `import reflect;`.

## Module map

| Module | Import path | Contents |
| --- | --- | --- |
| `reflect` | `import reflect;` | Umbrella: `reflect.simd`, `reflect.engine`, `reflect.engine.reflection`, `reflect.engine.format`, `reflect.json` |
| `reflect.simd` | `import reflect.simd;` | ISA detection, dispatch, override, block masks, scans, number parsing |
| `reflect.engine` | `import reflect.engine;` | Compact arena document, `value`, `builder`, `error_code`, `error`, `kind`, `number_type`, `result`, diagnostics, value classification/parity methods |
| `reflect.engine.reflection` | `import reflect.engine.reflection;` | ADL `field`, `base`, `enum_entry`, `reflect_fields`/`reflect_bases`/`reflect_enum`, `to_document`, `from_document`, `from_value` |
| `reflect.engine.format` | `import reflect.engine.format;` | Generic format contract, `parse_options`, `duplicate_keys`, depth clamp, adapters |
| `reflect.json.scanner` | `import reflect.json.scanner;` | SIMD structural pass, validation, compact token tape |
| `reflect.json.clean` | `import reflect.json.clean;` | Deterministic minify, pretty, canonical, prune, merge, fingerprint, shape |
| `reflect.json.ondemand` | `import reflect.json.ondemand;` | Lazy zero-copy document/value, parity helpers, views, pointer lookup, typed parse and get |
| `reflect.json.lexer` | `import reflect.json.lexer;` | Low-level cursor/legacy lexer API |
| `reflect.json.parser` | `import reflect.json.parser;` | DOM parser entry point |
| `reflect.json.serializer` | `import reflect.json.serializer;` | JSON serialization with `write_options` |
| `reflect.json.reflect` | `import reflect.json.reflect;` | JSON aliases, typed `parse<T>` / `stringify<T>`, checked DOM access and parity helpers |
| `reflect.json.builder` | `import reflect.json.builder;` | Fluent, exception-free JSON construction (`json::builder`) |
| `reflect.json.io` | `import reflect.json.io;` | Binary-safe text file and JSON file helpers |
| `reflect.json.patch` | `import reflect.json.patch;` | RFC 6902 `apply_patch` and deterministic `diff`/`diff_json` |
| `reflect.json.stream` | `import reflect.json.stream;` | Multi-document streams (`parse_many`, `parse_many_owning`, `parse_many_typed`) |
| `reflect.json.validate` | `import reflect.json.validate;` | `validate`, `is_valid`, `validate_many`, and top-level clean wrappers |
| `reflect.json` | `import reflect.json;` | JSON umbrella exporting scanner, clean, on-demand, stream, validate, parser, serializer, reflection, builder, io, patch |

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
- `[ORIGINAL-EXP]` `inline constexpr bool is_x86;` and `inline constexpr bool is_arm64;`
  Compile-time target-layer indicators.
- `[ORIGINAL-EXP]` `block_masks classify_block(const char* data) noexcept;`
  Classifies exactly 64 readable bytes.
- `[ORIGINAL-EXP]` `void classify_blocks(const char* data, std::size_t block_count, block_masks* out) noexcept;`
  Classifies `block_count` consecutive 64-byte blocks into `out`, resolving
  the active kernel once for the batch. No-op for zero blocks or null `out`.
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
- `[ORIGINAL-EXP]` `enum class number_type : std::uint8_t { signed_integer, unsigned_integer, floating_point };`
  DOM numeric storage classification. `signed_integer` means `kind::integer`
  (`int64_t` storage); `floating_point` means `kind::floating` (fractions,
  exponents, non-finite values, and integer lexemes outside `int64_t`, which
  the document model stores as `double`). `unsigned_integer` is reserved for
  API parity and is never reported by DOM `value::number_type()`.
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
  - Parity helpers: `bool is_scalar() const noexcept;` (true for null, bool,
    number, and string; false for arrays and objects; default/out-of-range
    handles are null and therefore scalar);
    `std::optional<number_type> number_type() const noexcept;` (nullopt for
    non-numbers; `get_number_type()` is an alias);
    `bool is_number_type(number_type) const noexcept;`;
    `bool is_negative() const noexcept;` (integers are negative when stored
    value `< 0`, so `-0` integer is not negative; floating values use
    `std::signbit`, so `-0.0` is negative; non-numbers return false).
    These names are project-original APIs with simdjson-like parity naming.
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
always the initial null node. The builder also exports low-level parser
support methods (`make_double_range`, `bind_source`, `make_string_range`,
`append_text`, `text_view`, element/member marks, direct push/make-since
helpers, and member read/patch accessors). They are used by the JSON parser and
are not part of the stable public construction API described above.

## `reflect.engine.reflection` - original/experimental

- `[ORIGINAL-EXP]` `template <class T> struct field { std::string_view name; T member; };`
- `[ORIGINAL-EXP]` `template <class E> struct enum_entry { E value; std::string_view name; };`
- `[ORIGINAL-EXP]` `template <class Base> struct base { using type = Base; };`
  and alias `base_descriptor<Base>`, used by the inheritance hook below.
- `[ORIGINAL-EXP]` ADL customization points defined in the namespace of `T`:
  `auto reflect_fields(const T&) { return std::tuple{field{...}, ...}; }`,
  `auto reflect_bases(const T&) { return std::tuple{base<Base>{}, ...}; }`
  (optional), and the optional enum table
  `auto reflect_enum(const E&) { return std::tuple{enum_entry<E>{...}, ...}; }`.
  List every public base in base-clause order; only listed bases are
  traversed. Bases are visited depth first before the type's own fields, and
  each base type is visited once per root object, so virtual and non-virtual
  diamonds serialize the shared base once through the first path. Non-listed
  (including non-public) bases and other non-virtual diamond subobjects are
  not part of the typed view.
- `[ORIGINAL-EXP]` `template <class T> document to_document(const T& input);`
- `[ORIGINAL-EXP]` `template <class T> result<T> from_document(const document& doc);`
- `[ORIGINAL-EXP]` `template <class T> result<T> from_value(const value& input);`
  Checked conversion from a DOM value view.
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool has_reflect_bases_v;`
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool contains_string_view_v;`
  and `has_string_view_members_v`, used by typed parse entry points to reject
  transient `string_view` members at compile time; inherited fields are
  included.
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool field_names_unique_v;`
  and `has_duplicate_field_names_v`. When `reflect_fields`/`reflect_bases` are
  `constexpr`-evaluable and `T` is default-constructible, duplicate field names
  across bases and the type are detected at compile time and rejected by a
  `static_assert` during typed serialization/parsing. With non-constexpr hooks,
  inherited DOM/on-demand parsing and `json::builder::value<T>` reject duplicate
  declared names at runtime with `error_code::duplicate_key`; direct
  `engine::to_document<T>`/`stringify<T>` have no error channel and require
  constexpr-inspectable hooks for a duplicate guarantee.

Supported value types: `bool`, integral types (unsigned values above
`INT64_MAX` become `double`; narrow/unsigned reads are range checked), floating
point (non-finite values become `null` on `to_document` and are rejected with
`number_out_of_range` on conversion), `std::string`, `std::string_view` (read as
a view into a live document), `std::vector<T>`, `std::array<T, N>`,
`std::pair<A, B>`, `std::tuple<Ts...>` (fixed-size sequences map to JSON arrays
of exact length; wrong length is `type_mismatch`),
`std::map<std::string|std::string_view, V>` and
`std::unordered_map<std::string|std::string_view, V>` (JSON objects; map order
is preserved and unordered maps are serialized sorted by key bytes so output
is deterministic), `std::optional<T>`, enums, and nested types with
`reflect_fields` (optionally with listed bases via `reflect_bases`). The same
inheritance traversal and field ordering apply to DOM, on-demand, `get<T>`, and
`get_path<T>` typed access and to `json::builder::value<T>`.

Enums without `reflect_enum` serialize and parse as their underlying integer
(including `bool`-underlying enums as JSON booleans). Enums with `reflect_enum`
serialize and parse only by listed string name; unknown names and non-string
inputs fail with `type_mismatch` (`unknown enum value '<x>'`, `expected enum
name`). An unlisted enum value passed to `to_document` throws
`std::invalid_argument` naming `reflect_enum`; `json::builder::value` catches
conversion exceptions and latches an error.

Conversion errors carry codes (`type_mismatch`, `missing_field`,
`out_of_range`, `number_out_of_range`, `custom`, and `duplicate_key` for
runtime duplicate inherited field names) and a path assembled from field
names, map/object keys, and vector/array indices, with `~0`/`~1` escaping.
Messages preserve `missing field 'x'`, `field 'x': ...`, `expected ...`,
`integer out of range`, and `number out of range`. Unknown object keys are
ignored.

Inheritance support is experimental (`[ORIGINAL-EXP]`, unmerged PR #19 and
port PR #34) and opt-in through `reflect_bases`; types without that hook keep
the flat `reflect_fields` behavior.

## `reflect.engine.format` - original/experimental

- `[ORIGINAL-EXP]` `enum class duplicate_keys : std::uint8_t { last_wins, first_wins, reject };`
  Policy for duplicate object keys. `last_wins` is the default and keeps the
  first key position; `first_wins` keeps the first value and position; `reject`
  fails the parse with `error_code::duplicate_key` at the duplicate key.
- `[ORIGINAL-EXP]` `struct parse_options { std::size_t max_depth = 512; bool allow_trailing = false; bool validate_utf8 = true; duplicate_keys duplicates = duplicate_keys::last_wins; };`
- `[ORIGINAL-EXP]` `inline constexpr std::size_t hard_max_depth = 4096;` and
  `std::size_t effective_max_depth(const parse_options&) noexcept;`
  Hard upper bound and clamp applied by scanner/DOM/on-demand frontends and
  `json::builder` so a caller-supplied huge `max_depth` cannot exhaust the
  call stack. A `max_depth` above 4096 behaves as 4096. The recursive DOM
  parser (including typed fallbacks that materialize a DOM) additionally caps
  container nesting at 1024 for stack safety and reports `max_depth` beyond
  that; the scanner-backed on-demand `document::parse`/`parse`, scanner,
  stream, builder, and direct typed reader paths accept up to 4096. The
  `clean` functions take no `parse_options` and use the default limit of 512
  nesting.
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
- `[ORIGINAL-EXP]` `bool decode_string(std::string_view raw_body, std::size_t content_offset, std::string& out, error& error, bool validate_utf8);`
  and overload without `validate_utf8` (defaults to `true`). Appends decoded
  text to `out` and rolls back on failure; `content_offset` makes error offsets
  absolute in the source input.
- `[ORIGINAL-EXP]` `bool validate_string(std::string_view raw_body, std::size_t content_offset, error& error, bool validate_utf8);`
  and overload without `validate_utf8` (defaults to `true`).

The scanner validates RFC 8259 syntax, escapes, surrogate pairs, raw UTF-8
when `validate_utf8` is true, number grammar, nesting depth (`max_depth`), and
trailing data when `allow_trailing` is false. With `duplicates == reject`, it
rejects duplicate decoded object keys with `duplicate_key` at the second key
token. With `validate_utf8 == false`, raw bytes in strings are not validated as
UTF-8, while `\u` escapes, surrogate pairs, and all other syntax checks still
run strictly. It reads input without requiring padding and keeps a compact
preorder tape. Errors carry `code`, `line`, and `column`.

## `reflect.json.ondemand` - original/experimental

The on-demand names follow a simdjson-like accessor style, but the API and
implementation are project-original experimental code.

- `[ORIGINAL-EXP]` `enum class number_type : std::uint8_t { signed_integer, unsigned_integer, floating_point };`
  Exact lexical range classification distinct from `engine::number_type`:
  `signed_integer` is an integer lexeme in `[-2^63, 2^63 - 1]`,
  `unsigned_integer` is an integer lexeme in `[2^63, 2^64 - 1]`, and
  `floating_point` is a lexeme with a fraction/exponent or an integer outside
  both 64-bit ranges. Legacy `is_int64()`/`is_double()` keep their historical
  behavior where integers above `INT64_MAX` count as double.
- `[ORIGINAL-EXP]` `class document` (move-only view over caller input + tape):
  - `static result<document> parse(std::string_view input, const format::parse_options& options = {});`
  - `void rebind_input(std::string_view input) noexcept;`
  - `std::string_view input() const noexcept;`
  - `std::size_t size() const noexcept; bool empty() const noexcept; bool valid() const noexcept;`
  - `value root() const noexcept;`
  - `value operator[](std::string_view key) const noexcept;`
  - `value operator[](const char (&key)[N]) const noexcept;`
  - `value operator[](std::size_t index) const noexcept;`
    and integral `operator[](I)` (excluding `bool` and `char`).
  - `value at(std::string_view json_pointer) const noexcept;` with alias
    `at_pointer(...)`.
  - `bool contains(std::string_view key) const noexcept;`
  - `kind type() const noexcept; std::string_view raw() const noexcept;`
  - Parity helpers: `std::optional<number_type> number_type() const noexcept;`,
    `get_number_type()`, `bool is_number_type(number_type) const noexcept;`,
    `bool is_integer() const noexcept;` (signed or unsigned integer in range),
    `bool is_scalar() const noexcept;`,
    `bool is_negative() const noexcept;` (leading `-` in the source lexeme, so
    `-0` and `-0.0` are negative on this tape view),
    `std::size_t count_elements() const noexcept;` (container arity; 0 for
    scalars including strings), `std::size_t current_depth() const noexcept;`
    (root is 0; O(tokens before the value)), and
    `const char* current_location() const noexcept;` (nullptr for invalid).
  - Checked scalar accessors on the root: `get_string()`, `get_bool()`,
    `get_int64()`, `get_int32()`, `get_int16()`, `get_int8()`,
    `get_uint64()`, `get_uint32()`, `get_uint16()`, `get_uint8()`,
    `get_double()`. Container/raw accessors (`get_array()`, `get_object()`,
    `get_raw_json_string()`) and order-insensitive `find_field`/
    `find_field_unordered` aliases are exposed by `document`, `value`, and
    `owning_document`; they mirror the corresponding root/value calls.
  - `template <class T> result<T> get() const;`
  - `template <class T> result<T> get(std::string_view key) const;`
  - `template <class T, std::size_t N> result<T> get(const char (&key)[N]) const;`
  - `template <class T> result<T> get_path(std::string_view pointer) const;`
  - `template <class T> result<T> to() const;` alias of `get<T>()`.
  - `format::duplicate_keys duplicate_policy() const noexcept;`
  - `const scanner::structural_index& index() const noexcept;`
  - `std::size_t token_count() const noexcept;`
  - `std::string to_debug_string() const;`
- `[ORIGINAL-EXP]` `class value` (copyable lazy view):
  - `valid()`, `failed()`, `offset()`, `source()`, `current_location()`,
    `type()`, `is_null/is_bool/is_int64/is_double/is_number/is_string/is_array/is_object`.
  - Parity helpers: `is_scalar()`, `number_type()`, `get_number_type()`,
    `is_number_type(number_type)`, `is_integer()`, `is_negative()`,
    `count_elements()` (alias of `size()`), `current_depth()`.
  - `as_bool()`, `as_int64()`, `as_double()`, `as_string()` (ergonomic
    unchecked conversions; strings decode into document scratch when escaped),
    `as_array()`, `as_object()`.
  - Checked scalars: `get_string()`, `get_bool()`, `get_int64()`,
    `get_int32()`, `get_int16()`, `get_int8()`, `get_uint64()`,
    `get_uint32()`, `get_uint16()`, `get_uint8()`, `get_double()`,
    `get_raw_json_string()`, `get_array()`, `get_object()` returning
    `result<...>`. Narrow integer getters range check and fail with
    `out_of_range`; `get_uint*` reject negatives/fractions with `type_mismatch`
    and overflow with `out_of_range`; `get_double()` fails with
    `number_out_of_range` for non-finite results.
  - `raw()`, `raw_json()` (alias), `raw_string()` (bytes between the quotes,
    escapes intact), `raw_json_token()` (alias of `raw()`).
  - `to_debug_string()` renders `<invalid>`, literal text, or
    `<array count=N>`/`<object count=N>`.
  - `size()`, `empty()` (container arity; 0 for scalars including strings),
    `contains(key)`, `operator[](key)`, `operator[](index)`, integral
    `operator[](I)` (excluding `bool` and `char`), `at(pointer)`,
    `at_pointer(pointer)`, `key_at(index)`, `find(key)`, `find_field(key)`,
    `find_field_unordered(key)` (all order-insensitive and policy-aware).
  - `elements()` -> `array_view`, `members()` / `items()` -> `object_view`.
  - `template <class T> result<T> get() const;`
  - `template <class T> result<T> get(std::string_view key) const;`
  - `template <class T> result<T> get_path(std::string_view pointer) const;`
  - `template <class T> result<T> to() const;` alias of `get<T>()`.
- `[ORIGINAL-EXP]` `class raw_json_string` returned by
  `get_raw_json_string()`: `valid()`, `is_escaped()`, `empty()`, `size()`,
  `raw()` (escapes intact), `value()` (decoded, document-stable),
  `unescape()` (alias of `value()`), and equality with `std::string_view`.
- `[ORIGINAL-EXP]` `struct member_view { std::string_view key; value value; };`
  Supports structured bindings: `for (auto [key, val] : root.items())`.
- `[ORIGINAL-EXP]` `class array_view` (`begin`, `end`, `size`,
  `count_elements`, `empty`).
- `[ORIGINAL-EXP]` `class object_view` (`begin`, `end`, `size`,
  `count_elements`, `empty`).
- `[ORIGINAL-EXP]` `class owning_document` (move-only, owns a `std::string`):
  `input`, `size`, `empty`, `root`, `operator[]` (key, index, integral),
  `at`, `at_pointer`, `contains`, `find_field`, `find_field_unordered`, `type`,
  `raw`, `raw_json`, `to_debug_string`, parity helpers (`number_type`,
  `get_number_type`, `is_number_type`, `is_scalar`, `is_integer`,
  `is_negative`, `count_elements`, `current_depth`, `current_location`),
  checked scalar accessors (`get_string`, `get_bool`, `get_int64`/`get_int32`/
  `get_int16`/`get_int8`, `get_uint64`/`get_uint32`/`get_uint16`/`get_uint8`,
  `get_double`, `get_raw_json_string`, `get_array`, `get_object`),
  `get<T>()`, `get<T>(key)`, `get_path<T>(pointer)`, `to<T>()`, and
  `as_document`.
- `[ORIGINAL-EXP]` `result<document> parse(std::string_view input, const format::parse_options& options = {});`
- `[ORIGINAL-EXP]` `result<owning_document> parse_owning(std::string input);`
  and `result<owning_document> parse_owning(std::string input, const format::parse_options& options);`
  (the one-argument overload uses default options).
- `[ORIGINAL-EXP]` `template <class T> result<T> parse(std::string_view input, const format::parse_options& options = {});`

On-demand validation is eager over the complete input (subject to
`parse_options`); value conversion is lazy. `parse_options` is forwarded to the
scanner, so `max_depth` (clamped to `hard_max_depth`; subject to the recursive
DOM parser's additional 1024 nesting cap), `allow_trailing`, `validate_utf8`,
and duplicate-key policy are forwarded to DOM, on-demand, scanner, and owning
parses. Duplicate lookups follow the configured policy:
`last_wins` returns the last occurrence, `first_wins` returns the first, and
`reject` makes the parse fail with `duplicate_key`. Object iteration still
visits duplicate members in source order.

Unescaped strings are zero-copy views into the input. Escaped strings are
decoded into a per-document scratch deque with stable element addresses for
the document lifetime. Failed lookups are invalid handles: `type()` reports
`null_value` for compatibility while `is_null()` stays false, `is_scalar()` is
false, and checked getters return typed errors. JSON Pointer `at()` implements
RFC 6901 (`~0` -> `~`, `~1` -> `/`; array indices are decimal without leading
zeros) and returns a failed/null value on error. Checked `get<T>()`,
`get<T>(key)`, and `get_path<T>(pointer)` return `result<T>` diagnostics with
codes and pointer paths; failures include `type_mismatch`, `missing_key`,
`missing_field`, `out_of_range`, `invalid_pointer`, and `number_out_of_range`.
When the source input is available, offsets are located with `locate_error`,
yielding line and column. Typed `parse<T>` supports the same value categories
as engine reflection (`bool`, integrals, floating point, strings, optional,
vector, fixed-size array/pair/tuple, string-keyed map/unordered_map, enums with
`reflect_enum` or underlying integer, and `reflect_fields` structs, with
optional listed bases via `reflect_bases`).
`parse<T>` and `ondemand::parse<T>` reject `string_view` members at compile
time; a compatibility `ondemand::parse<std::string_view>` handles a top-level
unescaped string view only (escaped strings fail). `to<T>()` remains a
compatibility alias of `get<T>()`.

## `reflect.json.clean` - original/experimental

Deterministic JSON cleanup and inspection utilities. Every function validates
strict RFC 8259 JSON and returns `engine::result<...>`; malformed input returns
an error with `code`, byte `offset`, `line`, and `column`. Values are produced
from DOM or scanner data, so outputs are deterministic and independent of
formatting where the contract says so.

There is intentionally **no heuristic repair or lenient fix function**. Reflect
does not guess missing commas, quotes, brackets, or values, and does not strip
comments or trailing commas. Clean functions accept no `parse_options` and
always run strict UTF-8 validation; `parse_options::validate_utf8 = false`
applies to parse/scanner APIs only and never repairs malformed escapes or
structure.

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
- `[ORIGINAL-EXP]` `reflect::json::to_document<T>`, `from_document<T>`,
  `from_value<T>` convenience wrappers delegating to `engine` reflection.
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
    require a leading `/` otherwise (message `"pointer must start with '/'"`),
    decode `~0`/`~1`, pre-validate all `~` escapes across the pointer before
    traversal (invalid escapes report `invalid_pointer` before missing-key/index
    checks; on-demand pointer APIs apply the same pre-validation), reject leading-zero
    array indices, and report `invalid_pointer`, `missing_key`, `out_of_range`,
    or `type_mismatch` with the pointer string in `path`.
- `[ORIGINAL-EXP]` DOM parity helpers in `reflect::json` (project-original,
  simdjson-like accessor naming; all return `result` with `type_mismatch` and
  an empty path on mismatch, or the checked value):
  - `result<engine::value> get_array(const engine::value&);`
  - `result<engine::value> get_object(const engine::value&);`
  - `result<bool> get_bool(const engine::value&);` (requires boolean)
  - `result<std::int64_t> get_int64(const engine::value&);` (requires
    `kind::integer`; integers stored as double are `type_mismatch`)
  - `result<double> get_double(const engine::value&);` (accepts any number,
    integer or floating, and returns its double value; non-finite values in
    low-level documents built through `engine::builder` fail with
    `number_out_of_range`, `"number out of range"`)
  - `result<std::string_view> get_string(const engine::value&);` (view into
    live document storage)
  - `std::size_t count_elements(const engine::value&) noexcept;`
    and `count_elements(const engine::document&) noexcept;` (array/object
    arity; 0 for scalars including strings).
  Each checked getter also has a `(const engine::document&)` overload that
  forwards to the document root.
  Messages are `"expected array"`, `"expected object"`, `"expected boolean"`,
  `"expected integer"`, `"expected number"`, and `"expected string"`.
  Handles from missing keys/out-of-range indices are null, so container
  helpers report `type_mismatch` on them. `get<T>()` remains the
  reflection-aware conversion helper; these helpers are for common scalar and
  container checks.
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
- Default nesting depth limit: 512, configurable through `parse_options`;
  effective limits are clamped to `engine::format::hard_max_depth` (4096).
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
- All project errors are values (`std::expected`); malformed input never
  throws. The documented exception is serializing an enum value absent from its
  `reflect_enum` table through `engine::to_document`/`json::stringify`, which
  throws `std::invalid_argument`; `json::builder::value` catches conversion
  exceptions and latches an error value.
- Document text storage and builder offsets use 32-bit offsets; scanner,
  parser, and on-demand inputs larger than `uint32_t` byte offsets are rejected
  with `error_code::custom` and message `"input too large"`.

## `reflect.json.builder` - original/experimental

Fluent, exception-free JSON construction. All values are staged in explicit
frames and compiled to an `engine::document` only by `build()` or `str()`.

- `[ORIGINAL-EXP]` `struct builder_options { engine::format::duplicate_keys duplicates = engine::format::duplicate_keys::reject; std::size_t max_depth = 512; };`
  Note the default duplicate policy is `reject` (unlike `parse_options`,
  whose default is `last_wins`). `max_depth` counts open containers and is
  clamped by `engine::format::hard_max_depth`.
- `[ORIGINAL-EXP]` `class builder`:
  - `explicit builder(builder_options options = {});` move-only.
  - `builder& begin_object(); builder& end_object();`
  - `builder& begin_array(); builder& end_array();`
  - `builder& key(std::string_view name);`
  - `builder& null(); boolean(bool); integer(std::int64_t); number(double); string(std::string_view);`
  - `template <class T> builder& value(const T&);` inserts a scalar, string,
    pointer/array-of-char string, `nullptr`, `optional`, `vector`,
    `std::array`, `std::pair`, `std::tuple`, string-keyed map/unordered_map,
    enum (numeric or `reflect_enum` names), or `reflect_fields` struct
    (optionally with listed bases via `reflect_bases`).
  - `builder& value(const engine::value&);` and
    `builder& value(const engine::document&);` copy an existing DOM subtree.
  - `engine::result<engine::document> build();`
  - `engine::result<std::string> str(const write_options& options = {});`
    (`build()` followed by deterministic serialization).
  - `void clear() noexcept;`
  - `bool ok() const; bool failed() const; const engine::error& error() const;`
    `bool empty() const; bool complete() const; std::size_t depth() const;`
    `const builder_options& options() const;`

The first structural/scalar misuse latches an error and all later chained
operations become no-ops. Misuse covers keys outside objects, values without a
key, closing the wrong container, duplicate keys per `duplicates`
(`duplicate_key`), depth beyond `max_depth` (`max_depth`), non-finite numbers
(`number_out_of_range`), a second root value (`trailing_data`), unlisted named
enum values (`type_mismatch`), and unsupported conversion exceptions
(`type_mismatch` for `std::invalid_argument`, `custom` otherwise). `build()`
and `str()` consume the completed value and reset the builder; incomplete-input
errors (`syntax`) do not latch and can be recovered by finishing or clearing.
Insertion order and key/string bytes are preserved.

## `reflect.json.io` - original/experimental

File helpers over the DOM parser/serializer. All filesystem failures are
returned as values, never exceptions.

- `[ORIGINAL-EXP]` aliases in `reflect::json::io`: `parse_options`, `write_options`,
  `owning_document = engine::document`.
- `[ORIGINAL-EXP]` `result<std::string> read_text_file(const std::filesystem::path&);`
  Reads exact binary bytes with no newline translation or trimming.
- `[ORIGINAL-EXP]` `result<void> write_text_file(const std::filesystem::path&, std::string_view);`
  Truncates and writes exact bytes in binary mode.
- `[ORIGINAL-EXP]` `result<owning_document> parse_file(const std::filesystem::path&, const parse_options& = {});`
  Reads, then parses with the given options; JSON errors are exactly parser
  errors and parse-option failures.
- `[ORIGINAL-EXP]` `result<void> write_file(const std::filesystem::path&, const engine::document&, const write_options& = {});`
  and `write_file(path, const engine::value&, const write_options& = {})`;
  serialize then write exact bytes.

Filesystem failures (empty path, missing file, directory where a file is
required, open/read/write/flush/close failure, content too large for the stream
size type) use `error_code::custom` with a descriptive message and zero
location. Parsing/writing JSON uses the normal error model.

## `reflect.json.patch` - original/experimental, RFC-derived

Deterministic JSON Patch (RFC 6902) and JSON Pointer (RFC 6901) support.
Operation grammar, pointer syntax, and `apply_patch` semantics are
`[DERIVED]` from RFC 6902/RFC 6901; the API surface, error contract, and the
`diff` algorithm are project-original `[ORIGINAL-EXP]` work.

- `[ORIGINAL-EXP]` namespace `reflect::json::patch`, with
  `using parse_options = engine::format::parse_options;`.
- `[ORIGINAL-EXP]` `result<engine::document> apply_patch(const engine::document& target_doc, const engine::document& patch_doc);`
- `[ORIGINAL-EXP]` `result<engine::document> apply_patch(const engine::document& target_doc, std::string_view patch_json, const parse_options& options = {});`
- `[ORIGINAL-EXP]` `result<engine::document> apply_patch(std::string_view target_json, std::string_view patch_json, const parse_options& options = {});`
- `[ORIGINAL-EXP]` `result<engine::document> diff(const engine::document& left, const engine::document& right);`
- `[ORIGINAL-EXP]` `result<engine::document> diff_json(std::string_view left_json, std::string_view right_json, const parse_options& options = {});`

### `apply_patch` contract

Operations run in array order on a deep copy; the caller's target is never
modified and any failure returns an error with no partial document. Supported
operations are `add`, `remove`, `replace`, `move`, `copy`, and `test`.

Pointer rules (RFC 6901): `""` is the whole document; otherwise the pointer
must start with `/`, segments are split on `/`, `~1` decodes to `/`, and `~0`
decodes to `~`. Array indices are `"0"` or a nonzero digit followed by digits
(leading zeros are invalid). `-` appends only for `add` and is a literal object
key when the parent is an object. Array `add` accepts indices `0..size` and
inserts; array `remove`/`replace`/`test` require an existing index. Object
`add` replaces an existing member in place or appends a new member. `add` at
`""` and `replace` at `""` replace the whole document; `remove` at `""` fails
with `invalid_pointer`. `move` is remove followed by add; source and
destination pointers are compared by decoded token sequence; a move whose
destination is a proper child of the source fails with `conflict`; a move to
the same decoded location is a validated no-op. `copy` clones the source value
before adding it. `test` uses the deep equality below.

Deep equality (shared by `test` and `diff`): null equals null; booleans compare
by value; numbers compare by exact mathematical value (`1 == 1.0`,
`-0.0 == 0.0`, integer/double comparisons are exact); strings compare
byte-wise; arrays compare by length and element order; objects compare by key
set and equal member values regardless of member order. Duplicate object keys
in low-level documents are canonicalized before patching/diffing: the last
value for a key wins at the key's first position (matching the default
`last_wins` parse policy).

### Patch error contract

Parse failures from textual overloads carry the parser's byte offset and
1-based line/column. Semantic operation failures leave `offset`, `line`, and
`column` at 0 because the document model does not retain token offsets.
Validation order per operation: operation object, `op` presence/type, `path`
presence/type, recognized op name, required `value`/`from` presence/type,
pointer syntax for `path` then `from`, then execution.

| `code` | `message` | `path` |
| --- | --- | --- |
| `type_mismatch` | `patch must be an array` | `""` |
| `type_mismatch` | `operation must be an object` | `/<index>` |
| `missing_key` | `missing op`, `missing path`, `missing value`, `missing from` | `/<index>` |
| `type_mismatch` | `op must be a string`, `path must be a string`, `from must be a string` | `/<index>` |
| `syntax` | `unknown patch operation '<op>'` | `/<index>` |
| `invalid_pointer` | `pointer must start with '/'`, `invalid pointer escape`, `invalid array index in pointer`, `cannot remove document root` | pointer |
| `missing_key` | `missing key '<key>'` | pointer |
| `out_of_range` | `array index out of range` | pointer |
| `type_mismatch` | `pointer step into scalar value` | pointer |
| `conflict` | `test failed: values are not equal` | target pointer |
| `conflict` | `move destination is inside source` | destination pointer |

### `diff` contract

`diff(left, right)` produces a deterministic RFC 6902 patch containing only
`add`, `remove`, and `replace` operations such that applying it to `left`
yields a document semantically equal to `right` under the equality above. The
`result` wrapper matches `apply_patch`; for valid in-memory documents `diff`
cannot fail. Rules:

- Equal values emit nothing.
- Both objects: walk `left` members in order; keys absent from `right` emit
  `remove`, common keys recurse; then walk `right` members in order and emit
  `add` for keys absent from `left`. Member order differences alone emit
  nothing.
- Both arrays: recurse on the common prefix in ascending index order; extra
  `left` elements emit `remove` in descending index order; extra `right`
  elements emit `add` with path `-` in ascending order.
- Otherwise emit `replace` with the `right` value.

Operation objects list members in the order `op`, `path`, `value` (or `op`,
`path` for `remove`). Path tokens escape `~` as `~0` and `/` as `~1`. Output
depends only on input values, with no ordering heuristics. `diff_json` parses
both inputs with the same `parse_options` and propagates the first parse error
(`left` first, then `right`); textual `apply_patch` parses target first, then
patch.

## `reflect.json.stream` - original/experimental, RFC-derived formats

Streaming frontend for consecutive JSON texts. Stream framing conventions are
`[DERIVED]` from common conventions (NDJSON/JSON Lines, RFC 7464 JSON text
sequences); the module API is `[ORIGINAL-EXP]`.

- `[ORIGINAL-EXP]` `enum class stream_format : std::uint8_t { whitespace_delimited, newline_delimited, comma_delimited, comma_delimited_array, json_sequence };`
  - `whitespace_delimited` (default): values separated by at least one JSON
    whitespace byte (`0x20`, `0x09`, `0x0A`, `0x0D`); covers NDJSON/JSON
    Lines.
  - `newline_delimited`: one JSON text per line; blank lines skipped; a
    document may not contain a raw LF; only space/tab/CR may follow a document
    before LF or end of input.
  - `comma_delimited`: one comma between values with optional JSON whitespace;
    trailing and repeated commas are rejected.
  - `comma_delimited_array`: a single JSON array whose elements are yielded as
    documents; trailing commas and trailing content after `]` are rejected.
  - `json_sequence`: RFC 7464 style; each JSON text must be preceded by record
    separator `0x1E` and optional JSON whitespace; whitespace (including LF) is
    skipped between records.
- `[ORIGINAL-EXP]` `struct stream_options { stream_format format = stream_format::whitespace_delimited; engine::format::parse_options value_options{}; };`
- `[ORIGINAL-EXP]` `class stream_document` (move-only):
  `valid()`, `operator bool()`, `index()` (zero-based document position),
  `offset()` (absolute byte offset in stream input), `absolute_offset(relative)`,
  `source()` (exact document byte slice), `document()` (underlying on-demand
  document), `root()`, `type()`, `get<T>()`, `get<T>(key)`,
  `get_path<T>(pointer)`, `to<T>()`. String views refer into stream input and
  stay valid while the document and input are alive. Errors from checked
  accessors are rebased to absolute stream offsets and prefixed with the
  document index in `path`.
- `[ORIGINAL-EXP]` `class document_stream` (move-only, single-pass input
  iterator, range-for friendly):
  `document_stream(input, options = {})`, `next() ->
  result<optional<stream_document>>`, `begin()`, `end()`, `at_end()`,
  `failed()`, `error()` (pointer or nullptr), `options()`, `input()`,
  `position()`, `rebind_input(std::string_view)`. `next()` returns success with
  `nullopt` at clean end; an error is latched and ends the stream. Range-for
  stops at the first error and exposes it through `failed()`/`error()`.
- `[ORIGINAL-EXP]` `class owning_document_stream`: owns the input string in
  move-stable heap storage; `input`, `size`, `empty`, `stream`, `begin`, `end`,
  `next`, `at_end`, `failed`, `error`, `options`.
- `[ORIGINAL-EXP]` `document_stream parse_many(std::string_view, const stream_options& = {});`
  and `parse_many(std::string_view, stream_format, const engine::format::parse_options& = {});`
- `[ORIGINAL-EXP]` `owning_document_stream parse_many_owning(std::string, const stream_options& = {});`
  and overload taking `(std::string, stream_format, parse_options)`.
- `[ORIGINAL-EXP]` `template <class T> result<std::vector<T>> parse_many_typed(std::string_view input, const stream_options& = {});`
  and overload taking `(input, stream_format, parse_options)`. Compile-time
  rejects `T` containing `string_view` members because sliced documents are
  temporary.
- `[ORIGINAL-EXP]` top-level aliases in `reflect::json`: `document_stream`,
  `owning_document_stream`, `parse_many`, `parse_many_owning`,
  `parse_many_typed`, `stream_document`, `stream_format`, `stream_options`.

Errors: framing errors use path `/<next-document-index>`; document parse and
typed errors use path `/<document-index>...`, are offset-rebased to the full
stream input, and are located with 1-based line/column. `stream_options::
value_options` (including depth, trailing, UTF-8, duplicate policy) is forwarded
to each document's on-demand parse. The caller must keep borrowed input alive
and unmoved; `rebind_input`/`rebind_source` support relocating backing storage.

## `reflect.json.validate` - original/experimental

- `[ORIGINAL-EXP]` `result<void> validate(std::string_view input, const engine::format::parse_options& options = {});`
  Validates one complete JSON text through the scanner; failure carries the
  absolute byte offset, 1-based line/column, and scanner diagnostic.
- `[ORIGINAL-EXP]` `bool is_valid(std::string_view input, const engine::format::parse_options& options = {});`
  Boolean convenience wrapper (still allocates the structural tape; prefer
  `validate()` when the diagnostic is needed).
- `[ORIGINAL-EXP]` `result<std::size_t> validate_many(std::string_view input, const stream_options& options = {});`
  and overload `(input, stream_format, parse_options)`. Returns the document
  count; the first error is absolute in stream input with path
  `/<document-index>...` or `/<next-document-index>` for framing errors.
- `[ORIGINAL-EXP]` `bool is_valid_many(std::string_view, const stream_options& = {});`
  and overload `(input, stream_format, parse_options)`.
- `[ORIGINAL-EXP]` convenience aliases in `reflect::json`:
  `pretty_options`, `canonical_options`, `prune_options`, `merge_options`,
  `conflict_policy`, `digest` (all alias the `clean` types).
- `[ORIGINAL-EXP]` top-level convenience wrappers in `reflect::json` for
  `minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`, and
  `shape`, with the same contracts as `reflect.json.clean`. The `clean`
  namespace remains authoritative.

## Non-original / standard elements

These are not Reflect-invented APIs or are external tools/components:

- `[STANDARD]` C++ standard library used at API boundaries and internals:
  `std::expected` (error results), `std::string_view`, `std::string`,
  `std::vector`, `std::array`, `std::pair`, `std::tuple`, `std::map`,
  `std::unordered_map`, `std::optional`, `std::filesystem::path`,
  `std::from_chars`, `std::to_chars`, `std::chrono::steady_clock`,
  `std::mutex`/atomics, `std::is_*` type traits, and concepts.
- `[STANDARD]` C++ language mechanisms: C++26 named modules, ADL
  customization points (`reflect_fields`, `reflect_bases`, format hooks),
  `std::tuple`
  structured bindings, `std::expected`, designated initializers for options.
- `[STANDARD]` Specifications and algorithms: JSON syntax and values follow
  RFC 8259; JSON Pointer follows RFC 6901; JSON Patch follows RFC 6902;
  JSON text sequences follow the RFC 7464 record-separator convention; UTF-8
  follows RFC 3629. NDJSON/JSON Lines and simdjson-like accessor naming are
  conventions, not Reflect inventions. FNV-1a is a public non-cryptographic
  hash algorithm (its published offset basis and prime are used unchanged).
  Error messages, duplicate-key policies, the canonical spelling, pruning
  rules, merge rules, `diff` output ordering, and shape output are Reflect
  decisions.
- `[STANDARD]` SIMD/SWAR bit techniques used inside the custom kernels
  (comparison masks, zero-byte detection, nibble tables, PSHUFB/compare
  classification) are public implementation techniques implemented here from
  scratch; the kernels themselves are project-original experimental code.
- `[STANDARD]` Third-party tools used only for benchmarks and CI, never
  linked into the Reflect library: Glaze `v9.1.0`, simdjson `v5.5.0`, Intel
  SDE 10.17, QEMU user-mode, GitHub Actions runners, CMake, Ninja, CTest.
  Their APIs and results are documented in `benchmarks/COMPARISON.md`.
