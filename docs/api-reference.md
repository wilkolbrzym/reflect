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
| `reflect.engine` | `import reflect.engine;` | Compact arena document, `value`, `builder`, `error`, `kind`, `result` |
| `reflect.engine.reflection` | `import reflect.engine.reflection;` | ADL `field`, `to_document`, `from_document` |
| `reflect.engine.format` | `import reflect.engine.format;` | Generic format contract and adapters |
| `reflect.json.scanner` | `import reflect.json.scanner;` | SIMD structural pass, validation, compact token tape |
| `reflect.json.ondemand` | `import reflect.json.ondemand;` | Lazy zero-copy document/value, views, pointer lookup, typed parse |
| `reflect.json.lexer` | `import reflect.json.lexer;` | Low-level cursor/legacy lexer API |
| `reflect.json.parser` | `import reflect.json.parser;` | DOM parser entry point |
| `reflect.json.serializer` | `import reflect.json.serializer;` | Compact JSON serialization |
| `reflect.json.reflect` | `import reflect.json.reflect;` | Typed `parse<T>` / `stringify<T>` for JSON DOM |
| `reflect.json` | `import reflect.json;` | JSON umbrella |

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

- `[ORIGINAL-EXP]` `enum class kind : std::uint8_t { null_value, boolean, integer, floating, string, array, object };`
- `[ORIGINAL-EXP]` `struct error { std::size_t offset = 0; std::string message; };`
  Byte offset into the original input and a human-readable message.
- `[ORIGINAL-EXP]` `template <class T> using result = std::expected<T, error>;`
- `[ORIGINAL-EXP]` `class document` (move-only; node 0 is null):
  - `value root() const noexcept;`
  - `std::size_t node_count() const noexcept;`
  - `std::size_t capacity() const noexcept;`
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
    `std::string_view key_at(std::size_t index) const noexcept;`,
    `std::optional<value> find(std::string_view key) const noexcept;`.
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
- `[ORIGINAL-EXP]` Inheritance ADL customization point (optional):
  `auto reflect_bases(const T&) { return std::tuple{base<Base>{}, ...}; }`
  defined in the namespace of `T`, using
  `template <class Base> struct base { using type = Base; };`
  (`base_descriptor<Base>` is an alias). List every public base in
  base-clause order; only listed bases are traversed. Bases are visited
  depth first before the type's own fields, and each base type is visited
  once per root object so virtual and non-virtual diamonds serialize the
  shared base once through the first path. Non-listed (including non-public)
  bases and other non-virtual diamond subobjects are not part of the typed
  view.
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool has_reflect_bases_v;`
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool contains_string_view_v;`
  (also `has_string_view_members_v`) includes fields inherited from listed
  bases.
- `[ORIGINAL-EXP]` `template <class T> inline constexpr bool field_names_unique_v;`
  and `has_duplicate_field_names_v`. When `reflect_fields`/`reflect_bases` are
  `constexpr`-evaluable, duplicate field names across bases and the type are
  detected at compile time and rejected by a `static_assert` during typed
  serialization/parsing. With non-constexpr hooks, deserialization rejects
  duplicate declared names at runtime with `error_code::duplicate_key`.
- `[ORIGINAL-EXP]` `template <class T> document to_document(const T& input);`
- `[ORIGINAL-EXP]` `template <class T> result<T> from_document(const document& doc);`

Supported value types: `bool`, integral types (unsigned values above
`INT64_MAX` become `double`), floating point (non-finite values become `null`
on `to_document` and are rejected on `from_document`), `std::string`,
`std::string_view` (read as a view into the document), `std::vector<T>`,
`std::optional<T>`, and nested types with `reflect_fields` (optionally with
listed bases via `reflect_bases`). Errors preserve the messages
`missing field 'x'`, `field 'x': ...`, `expected ...`, `integer out of range`,
`number out of range`. The same inheritance traversal and field ordering apply
to DOM, on-demand, and `get<T>`/`get_path<T>` typed access.

## `reflect.engine.format` - original/experimental

- `[ORIGINAL-EXP]` `struct parse_options { std::size_t max_depth = 512; bool allow_trailing = false; bool validate_utf8 = true; };`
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

See `docs/format-guide.md` for a complete new-format walkthrough.

## `reflect.json.scanner` - original/experimental

- `[ORIGINAL-EXP]` `inline constexpr std::size_t max_depth = 512;`
- `[ORIGINAL-EXP]` `enum class token_kind : std::uint8_t { null_value, false_value, true_value, number, string, string_escaped, array, object };`
- `[ORIGINAL-EXP]` `struct token { std::uint32_t begin, end, subtree_end, count; token_kind kind; bool is_container() const noexcept; bool is_string() const noexcept; };`
- `[ORIGINAL-EXP]` `class structural_index` (move-only):
  - `static result<structural_index> build(std::string_view input);`
  - `const std::vector<token>& tokens() const noexcept;`
  - `const token& at(std::size_t index) const noexcept;`
  - `std::size_t size() const noexcept;`
  - `bool empty() const noexcept;`
- `[ORIGINAL-EXP]` `result<structural_index> build(std::string_view input);`
- `[ORIGINAL-EXP]` `result<structural_index> scan_only(std::string_view input);`
- `[ORIGINAL-EXP]` `bool decode_string(std::string_view raw_body, std::size_t content_offset, std::string& out, error& error);`
- `[ORIGINAL-EXP]` `bool validate_string(std::string_view raw_body, std::size_t content_offset, error& error);`

The scanner validates RFC 8259 syntax, escapes, surrogate pairs, UTF-8,
number grammar, nesting depth, and trailing data. It reads input without
requiring padding and keeps a compact preorder tape.

## `reflect.json.ondemand` - original/experimental

- `[ORIGINAL-EXP]` `class document` (move-only view over caller input + tape):
  - `static result<document> parse(std::string_view input);`
  - `void rebind_input(std::string_view input) noexcept;`
  - `std::string_view input() const noexcept;`
  - `std::size_t size() const noexcept; bool empty() const noexcept; bool valid() const noexcept;`
  - `value root() const noexcept;`
  - `value operator[](std::string_view key) const noexcept;`
  - `value operator[](std::size_t index) const noexcept;`
  - `value at(std::string_view json_pointer) const noexcept;`
  - `bool contains(std::string_view key) const noexcept;`
  - `kind type() const noexcept; std::string_view raw() const noexcept;`
  - `template <class T> result<T> get() const;`
  - `template <class T> result<T> to() const;`
  - `const scanner::structural_index& index() const noexcept;`
  - `std::size_t token_count() const noexcept;`
- `[ORIGINAL-EXP]` `class value` (copyable lazy view):
  - `valid()`, `failed()`, `offset()`, `type()`, `is_null/is_bool/is_int64/is_double/is_number/is_string/is_array/is_object`.
  - `as_bool()`, `as_int64()`, `as_double()`, `as_string()` (ergonomic
    unchecked conversions; strings decode into document scratch when escaped).
  - `get_string()`, `get_int64()`, `get_double()` returning `result<...>`.
  - `raw()`, `raw_string()`, `raw_json_token()`.
  - `size()`, `empty()`, `contains(key)`, `operator[](key)`,
    `operator[](index)`, `at(pointer)`, `key_at(index)`, `find(key)`.
  - `elements()` -> `array_view`, `members()` / `items()` -> `object_view`.
  - `template <class T> result<T> get() const;` and `to<T>()`.
- `[ORIGINAL-EXP]` `struct member_view { std::string_view key; value value; };`
  Supports structured bindings: `for (auto [key, val] : root.items())`.
- `[ORIGINAL-EXP]` `class array_view` (`begin`, `end`, `size`, `empty`).
- `[ORIGINAL-EXP]` `class object_view` (`begin`, `end`, `size`, `empty`).
- `[ORIGINAL-EXP]` `class owning_document` (move-only, owns a `std::string`):
  `input`, `size`, `empty`, `root`, `operator[]`, `at`, `contains`, `type`,
  `raw`, `get<T>`, `to<T>`, `as_document`.
- `[ORIGINAL-EXP]` `result<document> parse(std::string_view input);`
- `[ORIGINAL-EXP]` `result<owning_document> parse_owning(std::string input);`
- `[ORIGINAL-EXP]` `template <class T> result<T> parse(std::string_view input);`

On-demand validation is eager over the complete input; value conversion is
lazy. Unescaped strings are zero-copy views into the input. Escaped strings are
decoded into a per-document scratch deque with stable element addresses for
the document lifetime. JSON Pointer `at()` implements RFC 6901 (`~0` -> `~`,
`~1` -> `/`; array indices are decimal without leading zeros). Typed
`parse<T>` supports the same value categories as engine reflection.

## `reflect.json` DOM, lexer, serializer, typed reflection

- `[ORIGINAL-EXP]` `reflect::json::parse(std::string_view) -> engine::result<engine::document>;`
- `[ORIGINAL-EXP]` `reflect::json::parse<T>(std::string_view) -> engine::result<T>;`
- `[ORIGINAL-EXP]` `reflect::json::stringify(const engine::document&) -> std::string;`
- `[ORIGINAL-EXP]` `reflect::json::stringify(const engine::value&) -> std::string;`
- `[ORIGINAL-EXP]` `reflect::json::stringify<T>(const T&) -> std::string;`
- `[ORIGINAL-EXP]` `reflect::json::parser::parse(std::string_view) -> engine::result<engine::document>;`
- `[ORIGINAL-EXP]` `reflect::json::lexer::token_kind` and
  `reflect::json::lexer::cursor` (`input`, `pos`, `eof`, `peek`,
  `skip_whitespace`, `consume_literal`, `scan_string`, `scan_number`).
  This low-level cursor API is kept for compatibility and differential tests.

### JSON behavior and limits

- Strict RFC 8259 syntax; UTF-8 validation; surrogate pairs validated.
- Nesting depth limit: 512.
- Duplicate object keys: last value wins, first key position preserved.
- Integers: `int64_t` when possible, otherwise finite `double`.
- Non-finite doubles serialize as `null`.
- Serializer output is compact; UTF-8 bytes pass through unchanged.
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
  structured bindings, `std::expected`.
- `[STANDARD]` Specifications: JSON syntax and values follow RFC 8259;
  JSON Pointer follows RFC 6901; UTF-8 follows RFC 3629. Error messages and
  policy choices (last-value-wins, depth 512) are Reflect decisions.
- `[STANDARD]` SIMD/SWAR bit techniques used inside the custom kernels
  (comparison masks, zero-byte detection, nibble tables, PSHUFB/compare
  classification) are public implementation techniques implemented here from
  scratch; the kernels themselves are project-original experimental code.
- `[STANDARD]` Third-party tools used only for benchmarks and CI, never
  linked into the Reflect library: Glaze `v9.1.0`, simdjson `v5.5.0`, Intel
  SDE 10.17, QEMU user-mode, GitHub Actions runners, CMake, Ninja, CTest.
  Their APIs and results are documented in `benchmarks/COMPARISON.md`.
