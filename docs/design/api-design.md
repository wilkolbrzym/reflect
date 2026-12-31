# Reflect public API design

> [!NOTE]
> This is the original design proposal, kept for design rationale. Unless a
> section is explicitly marked as implemented, its signatures, snippets, and
> semantics are historical sketches, not the current public API. Proposed items
> such as an engine-level `padded_input` type, `verify()`, `at_path`, DOM
> `as_object`/`as_array` result views, `value::get<T>()` on DOM values,
> streaming `engine::builder` methods, `unknown_keys`/`missing_keys` policies,
> and the section 5 `parse_options` sketch are not part of the implemented API.
> Implemented alternatives live in `reflect.json.dom` (`padded_string` and
> `padded_string_view` with `copy`, `take`, and `borrow`, plus borrowed parse
> entry points) and `reflect.engine` DOM iteration views (`value::elements()`,
> `members()`, and `items()`). Use `docs/api-reference.md` and the exported
> modules as the authoritative reference; the status section below records the
> main differences.

Proposed scope: on-demand JSON, DOM, reflection, modules, migration. The
proposal assumed C++26 named modules, no project headers, standard library
only, and errors as values.

## Implementation status (2026-12-23)

This document remains the original design proposal and is kept for history.
The current implementation covers a broad slice of it; where this proposal and
the current API reference differ, the API reference and source are
authoritative.

Implemented:

- Error model: `error_code` enum with `syntax`, `unexpected_eof`,
  `invalid_literal`, `invalid_string`, `invalid_escape`, `invalid_utf8`,
  `invalid_number`, `number_out_of_range`, `max_depth`, `trailing_data`,
  `type_mismatch`, `missing_key`, `missing_field`, `unknown_field`,
  `duplicate_key`, `out_of_range`, `invalid_pointer`, `conflict`, `custom`
  (`conflict` was added after the proposal sketch); `error_code_name`;
  `error` fields `offset`, `message`, `code`, `line` (1-based), `column`
  (1-based byte column), `path`; backward-compatible `error{offset, message}`
  plus full constructor; `locate_error`; `format_error` with path and caret.
  Parser, scanner, lexer, on-demand, DOM reflection, clean, stream, patch
  parsing, and JSON Patch semantic failures populate codes; paths use RFC
  6901-style `~0`/`~1` escaping and appear as field/index paths such as
  `/address/zip`, `/scores/1`, `/<doc-index>/...`, or operation paths.
- Options and duplicate policy: `reflect.engine.format::duplicate_keys`
  (`last_wins` default, `first_wins`, `reject`), `parse_options` with
  `max_depth = 512`, `allow_trailing = false`, `validate_utf8 = true`, and
  `duplicates = last_wins`, plus `hard_max_depth = 4096` and
  `effective_max_depth`. Accepted by JSON DOM `parse`/`parse<T>`, on-demand
  `parse`/`parse<T>`/`parse_owning`/`document::parse`, `scanner::build`,
  stream options, and JSON Patch textual overloads. DOM and on-demand lookups
  resolve duplicates consistently; `reject` fails with `duplicate_key`.
  `validate_utf8 = false` disables raw byte validation only, and
  `allow_trailing` is honored. `json::builder` has `builder_options` with
  `duplicates = reject` by default and its own `max_depth`.
- Ergonomic access and parity helpers: `document` `size`/`empty`/`type`/
  `contains`/`operator[]`; integral positional `operator[]` on engine and
  on-demand document/value and owning document; `reflect::json` aliases
  `document`, `value`, `parse_options`; checked DOM `get<T>`, `get<T>(key)`,
  `find_path`, `get_path<T>`; DOM parity helpers `get_array`, `get_object`,
  `get_bool`, `get_int64`, `get_double`, `get_string`, `count_elements`;
  `engine::number_type` and DOM `value::is_scalar`/`number_type`/
  `get_number_type`/`is_number_type`/`is_negative`; on-demand
  `ondemand::number_type`, `is_scalar`/`is_integer`/`is_negative`/
  `count_elements`/`current_depth`/`current_location`, checked scalar getters
  `get_int8/16/32/64` and `get_uint8/16/32/64`, `get_bool`, `get_double`,
  `get_string`, `get_raw_json_string`, `get_array`, `get_object`, and
  `get<T>`/`get<T>(key)`/`get_path<T>` with codes and paths; `to<T>` remains
  an alias; `engine::from_value<T>`.
- Reflection breadth: `std::array<T, N>`, `std::pair<A, B>`, and
  `std::tuple<Ts...>` map to exact-length arrays; string-keyed
  `std::map`/`std::unordered_map` map to objects (unordered maps serialize
  sorted by key bytes); enums use underlying integers by default or listed
  string names through an ADL `reflect_enum` hook returning
  `engine::enum_entry<E>` descriptors. `contains_string_view_v`/
  `has_string_view_members_v` support compile-time rejection of transient
  `string_view` members in typed parse.
- Builder: `reflect.json.builder` provides the fluent `json::builder`
  (`begin_object`/`begin_array`/`key`/scalar builders/`value<T>`/
  `value(engine::value|document)`/`build`/`str`/`clear` and state
  inspection), which emits directly into `engine::builder` document storage
  with temporary frame/key staging, latches misuse and conversion errors, and
  shares engine builder 32-bit storage limits (allocation and limit failures
  are caught and latched as sticky custom errors; `str()` returns them without
  consuming staged state), plus engine `builder` bottom-up
  construction and `engine::to_document`/`from_document`/`from_value`.
- Additional JSON modules: `reflect.json.io` (binary-safe text file helpers,
  `parse_file`, `write_file`), `reflect.json.stream` (`parse_many`,
  `parse_many_owning`, `parse_many_typed`, five framing formats),
  `reflect.json.validate` (`validate`, `is_valid`, `validate_many`,
  `is_valid_many`, top-level clean wrappers), and `reflect.json.patch`
  (RFC 6902 `apply_patch`, deterministic `diff`/`diff_json`).
- Serializer: `write_options` (`pretty`, `indent`, `sort_keys`,
  `escape_non_ascii`, `trailing_newline`), `stringify` for document/value/T,
  `stringify_to` clearing and reusing a target buffer, recursive decoded-byte
  key sorting, `\uXXXX`/surrogate escaping, and invalid-byte `\u00XX` escaping.
  With `pretty = true`, `indent` must not exceed `max_pretty_indent` (65536);
  larger values throw `std::invalid_argument` with message
  `write_options::indent exceeds maximum supported value`, and the DOM
  `stringify_to` validates options before clearing the target buffer.
- `reflect.json.clean` (not in the original proposal): deterministic
  `minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`, and
  `shape` over validated strict JSON, exported by `reflect.json`; top-level
  convenience wrappers are also exported by `reflect.json.validate`.
- Tests: `api.*`, `clean.*`, `patch.*`, `dom_api.*`, `stability.*`, `final.*`,
  `stream.*`, `validate.*`, `builder.*`, and `io.*` suites exercise the above.

Not implemented in this slice, or intentionally different from the proposal:

- `verify()`, `at_path` naming (`at`/`at_pointer` exist for unchecked lookup),
  and a streaming `engine::builder::finish()` overload remain proposals. The
  fluent streaming-style builder exists as `reflect::json::builder` with
  `build()`, not as an engine method. `document::source()` and DOM
  `value::source()` are not exposed; on-demand `value::source()` exists. DOM
  conversion errors retain only code/path, not source offsets.
- The proposed engine-level `padded_input` type and DOM `as_object`/`as_array`
  result views are implemented under different names: `reflect.json.dom`
  provides `padded_string` (`copy`, `take`, padding) and `padded_string_view`
  (`borrow`), `dom::parser::parse_borrowed` and `parse_into_borrowed` for
  borrowed parses, and `reflect.engine` provides iteration views via
  `value::elements()`, `members()`, and `items()` returning `array_view`,
  `object_view`, and `member_view`. DOM also keeps parity helpers and `value`
  indexing; on-demand exposes `get_array`/`get_object` and `as_array`/
  `as_object`.
- On-demand validation is eager over the complete input, not root-only/lazy;
  `parse<T>` uses the direct typed reader with fallback to on-demand/DOM paths
  rather than a single schema-only pass. Owning DOM strings remain arena-copied
  rather than zero-copy views into input (on-demand unescaped strings are
  zero-copy; borrowed DOM parses expose unescaped strings, keys, and raw
  floating-point tokens as views into the caller's padded buffer). DOM lookup
  is linear, not an O(1) object index.
- Allocator customization from P4 is not part of the current API. Engine DOM
  storage and builder output use the fixed bounded process-wide
  `detail::pooled_allocator`; callers shape large documents with deterministic
  capacity hints and reuse (`builder::reserve`, `adopt`, `parse_into`/
  `parse_into_borrowed`, borrowed parses, and `stringify_to`) rather than a
  custom allocator. Guarantees, limits, rationale, and future extension
  constraints are in [allocator-contract.md](allocator-contract.md).
- Reflection field policies (`field_policy`, `type_options`, `reflect_options`),
  unknown-field rejection, missing-key defaults, automatic P2996 reflection,
  and integral/enum map keys remain unimplemented. `unknown_field` is reserved
  but currently unemitted. Inheritance/diamond support is implemented as an
  experimental opt-in feature through the ADL
  `reflect_bases`/`engine::base<Base>` descriptors described above. `std::array`/`pair`/`tuple`/string-keyed `map`/`unordered_map` and
  numeric/named enum conversions are implemented as described above.
- `get<std::optional<T>>` treats explicit JSON `null` as `nullopt`, but a
  missing key is still `missing_key` (not `nullopt`) in DOM and on-demand
  checked access.
- `write_options` uses `std::size_t indent` and has no `indent_char`. With
  `pretty = true`, `indent` is bounded by `max_pretty_indent` (65536) and larger
  values throw `std::invalid_argument`; `clean::pretty_options::indent` shares
  the bound and returns `out_of_range` at zero location.
- Section 5's JSON `parse_options` sketch and its `reject_duplicate_keys`
  "first occurrence wins" default are superseded by the shared
  `reflect.engine.format::parse_options` with a `duplicates` enum whose default
  is `last_wins`; unknown/missing-key policies are not implemented.
- `reflect.engine.scan` / `reflect.engine.ondemand` generic engine modules are
  not split out; JSON keeps its scanner/on-demand modules and SIMD layer.
- No heuristic JSON repair, tolerant parser, or lenient fixing function is
  implemented. `clean` operations are deterministic transforms over strictly
  validated JSON; `validate_utf8 = false` only turns off raw UTF-8 validation.
- Named enum serialization through `engine::to_document` throws
  `std::invalid_argument` for values absent from `reflect_enum`;
  the additive `engine::try_to_document` / `json::try_to_document` /
  `json::try_stringify` helpers return `type_mismatch` with message
  `enum value is not listed in reflect_enum` instead, and
  `json::builder::value` catches conversion exceptions and latches an error.
  The throwing signatures remain unchanged for API compatibility.

## 1. Design rules

- C++26 named modules, no headers, standard library only. One error type
  `reflect::engine::error`; fallible calls return
  `reflect::engine::result<T>` (`std::expected<T, error>`).
- Two first-class JSON doors: `reflect::json::ondemand` (lazy decoding, no DOM
  materialization) and `reflect::json` DOM (`parse`, `document`, `stringify`).
  `parse<T>` was proposed as an on-demand-only path; the implemented `parse<T>`
  first tries a direct typed reader over the on-demand tape and falls back to
  on-demand/DOM paths for diagnostics, so it is not guaranteed to avoid DOM
  materialization.
- Format owns syntax/path syntax; engine owns storage, input ownership, errors, ISA
  scanning, reflection, generic traversal. Views stay valid while document (and
  borrowed input) lives. On-demand strings are zero-copy when unescaped and
  scratch-backed when escaped; owning DOM strings are arena-copied, while
  `reflect.json.dom` borrowed parses expose unescaped strings, keys, and raw
  floating tokens as views into the caller's padded buffer.

## 2. Error model

```cpp
export namespace reflect::engine {
enum class error_code : std::uint16_t {
  syntax, unexpected_eof, invalid_literal, invalid_string, invalid_escape, invalid_utf8,
  invalid_number, number_out_of_range, max_depth, trailing_data, type_mismatch,
  missing_key, missing_field, unknown_field, duplicate_key, out_of_range,
  invalid_pointer, custom }; // format modules may append via code::custom + message
struct error {
  std::size_t offset = 0;   // byte offset in original input
  std::string message;
  error_code code = error_code::syntax;
  std::uint32_t line = 0;   // 1-based, computed on error path only
  std::uint32_t column = 0; // 1-based, 0 if unknown
  std::string path;         // JSON Pointer when known, e.g. "/users/3/age"
};
template <class T> using result = std::expected<T, error>;
}
```

`error{offset, "message"}` still compiles. `path` is filled by path lookups and typed
parse and uses RFC 6901 escaping (`~0`, `~1`).

## 3. On-demand JSON API

### 3.1 Input ownership

Proposed design sketch (historical; the engine-level type was not implemented.
The on-demand API takes a `std::string_view` without padding and validates the
complete input eagerly. Padded input and borrowed parse support are implemented
separately in `reflect.json.dom` as `padded_string`/`padded_string_view` with
`dom::parser::parse_borrowed` and `parse_into_borrowed`):

```cpp
export namespace reflect::engine {
class padded_input {
 public:
  padded_input() = default;
  padded_input(padded_input&&) noexcept = default;
  padded_input& operator=(padded_input&&) noexcept = default;
  static padded_input copy(std::string_view bytes); // one allocation + padding
  static padded_input take(std::string bytes);      // reuses/moves buffer if possible
  const char* data() const noexcept; // data()[size()..size()+63] readable
  std::size_t size() const noexcept; // logical size, excludes padding
  std::string_view view() const noexcept;
};
}
```

`padded_input` was proposed to guarantee 64 readable bytes past `size()` so
block scanners could load a full SIMD block without tail masking.
`reflect.json.dom` now provides that 64-byte padding guarantee through
`padded_string` and `padded_string_view`; the general scanner still uses
bounded loads for unpadded `std::string_view` input, and owning `parse`/
`parse_owning` copies input as needed.

### 3.2 Documents and cursors

The implemented subset below is abridged; see `docs/api-reference.md` for the
complete surface. Proposed on-demand `at_path` and `verify()` members and a
padded `document::parse` overload were not added: on-demand `parse` takes
`std::string_view` and validates the complete input eagerly, pointer lookup is
`at`/`at_pointer`/`get_path`, and `parse_owning` owns input. Padded input and
borrow support live in `reflect.json.dom` (`padded_string`/`padded_string_view`
and `parse_borrowed`).

```cpp
export namespace reflect::json::ondemand {
class document {
 public:
  static reflect::engine::result<document> parse(
      std::string_view bytes,
      const reflect::engine::format::parse_options& options = {});
  value root() const noexcept;
  value operator[](std::string_view key) const noexcept; // root object lookup
  value operator[](std::size_t index) const noexcept;
  value at(std::string_view pointer) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  bool contains(std::string_view key) const noexcept;
  template <class T> reflect::engine::result<T> get() const;
  template <class T>
  reflect::engine::result<T> get(std::string_view key) const;
  template <class T>
  reflect::engine::result<T> get_path(std::string_view pointer) const;
  // move-only; borrows input and owns only the structural tape and decode cache
};

class value {
 public:
  bool valid() const noexcept;
  bool failed() const noexcept;
  reflect::engine::kind type() const noexcept; // peeks the tape token
  bool is_null() const noexcept; bool is_bool() const noexcept;
  bool is_number() const noexcept; bool is_string() const noexcept;
  bool is_array() const noexcept; bool is_object() const noexcept;
  value operator[](std::string_view key) const noexcept;
  value operator[](std::size_t index) const noexcept;
  bool contains(std::string_view key) const noexcept;
  array_view as_array() const noexcept;   // unchecked view
  object_view as_object() const noexcept; // unchecked view
  reflect::engine::result<array_view> get_array() const noexcept;
  reflect::engine::result<object_view> get_object() const noexcept;
  template <class T> reflect::engine::result<T> get() const;
  template <class T>
  reflect::engine::result<T> get(std::string_view key) const;
  reflect::engine::result<std::string_view> get_string() const;
  std::string_view raw_string() const noexcept; // escapes intact
  value at(std::string_view pointer) const noexcept;
  value at_pointer(std::string_view pointer) const noexcept;
  template <class T>
  reflect::engine::result<T> get_path(std::string_view pointer) const;
};

struct member_view { std::string_view key; value value; }; // structured binding
// array_view/object_view: begin/end, size/count_elements/empty.
// Iteration is forward-only; views are lightweight and do not consume the doc.

reflect::engine::result<document> parse(
    std::string_view bytes,
    const reflect::engine::format::parse_options& options = {});
reflect::engine::result<owning_document> parse_owning(
    std::string input,
    const reflect::engine::format::parse_options& options = {});
}
```

Semantics:

- `value` is an error-aware lazy handle over the structural tape: a failed
  unchecked step returns an invalid handle (`valid()`/`failed()`), and checked
  `get<T>()`/`get<T>(key)`/`get_path<T>()` return `result<T>`. Because `parse`
  returns `result<document>`, `(*doc)["a"]["b"].get<int>()` chains through the
  dereferenced document and lazy values.
- `value` is stateless/restartable: lookups scan from its start and do not
  invalidate other views. Array iteration is forward-only; `operator[](index)`
  and `at` restart, O(n).
- `parse` validates the complete input and builds the compact structural tape
  eagerly; value decoding/conversion is lazy. There is no `verify()` and no
  root-only parse path. `parse<T>` validates the whole input.
- Unchecked `operator[]`/`at` on a missing key or out-of-range index yields an
  invalid handle. Checked `get<T>(key)` reports `missing_key` (a missing key is
  not `nullopt`); `get<std::optional<T>>()` maps an explicit JSON `null` to
  `nullopt`, and wrong kind reports `type_mismatch`.
- JSON Pointer (RFC 6901): `""` is root, `~0` is `~`, `~1` is `/`, array tokens
  are decimal without leading zeros. All `~` escapes are pre-validated across
  the pointer before traversal, so a malformed escape reports
  `invalid_pointer` even if an earlier segment is missing; a non-empty pointer
  not starting with `/` reports `"pointer must start with '/'"`. Checked
  `get_path<T>` puts the pointer in `error.path` and returns
  `invalid_pointer`, `missing_key`, `out_of_range`, or `type_mismatch`.
- `parse` borrows the caller's input, which must outlive the document;
  `parse_owning` moves input into move-stable owned storage.

### 3.3 Strings and keys

- Unescaped strings: `get_string()` / `get<std::string_view>()` is an input view,
  O(length), no allocation. Escaped strings decode on demand into per-document
  cached storage stable for the document lifetime. Views may contain embedded
  NULs from `\u0000`; length is explicit.
- `raw_string()` returns raw bytes between quotes (O(n) quote scan); `get<std::string>()`
  copies. Object keys use the same rules; `operator[](string_view)` compares decoded
  keys with a fast path for unescaped stored keys; reflection matches keys once.

### 3.4 Typed extraction

`get<T>()` (on-demand and DOM) supports bool, range-checked integrals, floats,
`std::string`, `std::string_view`, `std::optional<T>`, `std::vector<T>`,
`std::array<T, N>`, `std::pair<A, B>`, `std::tuple<Ts...>`, string-keyed
`std::map`/`std::unordered_map`, enums, and reflectable structs. `string_view`
members are allowed in `value::get<T>()` because the document outlives the view;
`parse<T>` entry points reject them at compile time.

## 4. DOM API

The proposal originally described a zero-copy DOM with views and a streaming
`engine::builder`. The implemented DOM is the arena-backed `reflect.engine`
document. It exposes iteration views (`value::elements()` returning
`array_view`; `value::members()`/`items()` returning `object_view` with
`member_view` entries) but no `as_object`/`as_array` result views, no
`value::get<T>()` member, no `document::source()`, and no streaming
`engine::builder` methods. Checked access and parity helpers live in
`reflect::json` free functions; the fluent, streaming-style builder is
`reflect::json::builder`. Owning `parse` copies strings into the document
arena; `reflect.json.dom::parser::parse_borrowed`/`parse_into_borrowed` return
documents whose unescaped strings, keys, and raw floating-point tokens
reference the caller's padded buffer under an explicit lifetime contract. See
`docs/api-reference.md` for exact signatures.

```cpp
export namespace reflect::json {
inline constexpr std::size_t max_pretty_indent = 65536U;
struct write_options {
  bool pretty = false;
  std::size_t indent = 2;
  bool sort_keys = false;        // canonical key order on output
  bool escape_non_ascii = false; // \uXXXX output
  bool trailing_newline = false;
};
std::string stringify(const engine::document&, const write_options& = {});
std::string stringify(const engine::value&, const write_options& = {});
void stringify_to(std::string& out, const engine::document&,
                  const write_options& = {});
void stringify_to(std::string& out, const engine::value&,
                  const write_options& = {});
template <class T> engine::result<T> get(const engine::document&);
template <class T> engine::result<T> get(const engine::value&);
template <class T> engine::result<T> get(const engine::document&,
                                         std::string_view key);
template <class T> engine::result<T> get(const engine::value&,
                                         std::string_view key);
template <class T> engine::result<T> get_path(const engine::document&,
                                              std::string_view pointer);
template <class T> engine::result<T> get_path(const engine::value&,
                                              std::string_view pointer);
engine::result<engine::value> find_path(const engine::document&,
                                        std::string_view pointer);
engine::result<engine::value> find_path(const engine::value&,
                                        std::string_view pointer);
}
```

- Owning parsed DOM stores strings and keys in a document-owned arena; views
  stay valid while the document lives. `dom::parser::parse_borrowed` and
  `parse_into_borrowed` instead expose unescaped strings, keys, and raw
  floating-point tokens as views into the caller's padded buffer (keep it alive
  and unmodified while the document lives); escaped text is still decoded into
  document-owned storage. Object lookup is linear; the proposed O(1) object
  index was not implemented.
- Document and builder allocation is not customizable: node, element, member,
  and text arenas use the fixed bounded process-wide pool, while capacity reuse
  is controlled through `builder::reserve`, `adopt`, `parse_into*`, and
  borrowed parses. See [allocator-contract.md](allocator-contract.md).
- Checked `get<T>`/`get_path<T>`/`find_path` are JSON-layer free functions that
  convert through `engine::from_value<T>`; parity helpers
  (`get_array`/`get_object`/`get_bool`/`get_int64`/`get_double`/`get_string`/
  `count_elements`) are also free functions in `reflect::json`.
- DOM iteration is provided by `value::elements()`/`members()`/`items()` with
  `array_view`/`object_view`/`member_view`; the proposed `as_object`/`as_array`
  result views and streaming `engine::builder` methods (`begin_object`/
  `begin_array`/`value`/`finish()`) were not implemented under those names.
  Streaming construction is provided by `reflect.json.builder`, and on-demand
  also exposes its own views.

## 5. Reflection and typed API

Historical proposal note: the field policies, `type_options`/`reflect_options`,
`unknown_keys`/`missing_keys` policies, and the original `parse_options` sketch
with unknown/missing-key fields were not implemented. The implemented stable
reflection layer is ADL `reflect_fields` plus optional `reflect_enum`; P2996
automatic reflection is not implemented. Current options are
`reflect::engine::format::parse_options`.

ADL `reflect_fields(const T&)` stays and works across module boundaries on GCC 16
and Clang 23. The implemented descriptor types are:

```cpp
export namespace reflect::engine {
template <class M> struct field {
  std::string_view name;
  M member;
};
template <class E> struct enum_entry { E value; std::string_view name; };
}
// Optional ADL hook, discovered like reflect_fields:
// auto reflect_enum(E) -> tuple/array of reflect::engine::enum_entry<E>
```

Field rules in the implemented reflection layer: a missing required field is
`missing_field`; an optional field may be absent or `null` and becomes
`nullopt`; unknown object keys are ignored (`unknown_field` is reserved).
Proposed `field_policy` defaults/skip, `type_options`, `reflect_options`, and
unknown-key rejection were not implemented. Enums without `reflect_enum` use
their underlying integer (including boolean underlying types); enums with it
emit and accept only listed string names, with unknown names/non-strings
failing with `type_mismatch`. An unlisted enum value passed to
`engine::to_document` throws `std::invalid_argument`;
`engine::try_to_document` returns `type_mismatch` instead.

The implemented shared options type is:

```cpp
export namespace reflect::engine::format {
enum class duplicate_keys : std::uint8_t { last_wins, first_wins, reject };
struct parse_options {
  std::size_t max_depth = 512;
  bool allow_trailing = false;
  bool validate_utf8 = true;
  duplicate_keys duplicates = duplicate_keys::last_wins;
};
}
```

The original proposal's JSON `parse_options` (with `unknown_keys`,
`missing_keys`, and `reject_duplicate_keys` defaulting to "first occurrence
wins") was superseded by the shared options above. `max_depth` is clamped to
`hard_max_depth` (4096). The implemented typed entry points are
`reflect::json::parse<T>` (direct typed reader with fallback to on-demand/DOM
paths) and `ondemand::parse<T>`/`value::get<T>()`; they accept the shared
options and report codes plus paths.

- `parse<T>` is not guaranteed to be a single DOM-free pass: the implemented
  direct reader tries the on-demand tape first and falls back to DOM/on-demand
  conversion for diagnostics. `doc.get<T>()` and `value.get<T>()` share the
  reflection layer. Diagnostics carry byte offsets where available and JSON
  Pointer field paths (`/users/2/age`).
- Containers: `std::vector`, `std::array`, `std::pair`, `std::tuple`,
  `std::optional`, string/string_view-keyed `std::map`/`std::unordered_map`,
  enums, and reflectable structs; fixed-size sequences and tuples map to
  exact-length arrays. Integral/enum map keys from the proposal were not
  implemented.
- `parse<T>` and `ondemand::parse<T>` reject `std::string_view` members at
  compile time (returned `T` cannot own input); use `std::string` or
  `value.get<U>()` with a live on-demand document.
- Templates stay shallow: one constrained `read_value<T>`/`write_value<T>`, tag-based
  container branches, concepts `is_reflectable_v<T>`/`is_serializable_v<T>` for clear
  `static_assert` diagnostics.

## 6. Module layout and extensibility

The proposed generic `reflect.engine.scan` and `reflect.engine.ondemand` split
was not implemented. The implemented module layout is listed in
`docs/architecture.md`: `reflect.simd`; `reflect.engine`,
`reflect.engine.reflection`, `reflect.engine.format`; the unified facade
`reflect.format`; and the format-owned `reflect.json.*` modules (`scanner`,
`clean`, `ondemand`, `lazy_scan`, `stream`, `validate`, `lexer`, `parser`,
`float_format`, `serializer`, `reflect`, `builder`, `io`, `patch`, `pointer`,
`dom`, and `format`), exported by `reflect.json` (except `lexer`) and the
top-level `reflect` umbrella. The sketches below remain design rationale for a
future generic format layer.

Pseudo-code of the proposed scan interface (not current API; ISA scanning is
implemented in `reflect.simd`):

```cpp
export namespace reflect::engine::scan {
enum class isa : std::uint8_t { portable, sse2, avx2, avx512bw, neon };
isa best_isa() noexcept;
struct mask { std::uint64_t bits = 0; bool in_string = false; bool escaped = false; };
mask scan_structural(const char* p, std::size_t n, bool in_string, bool escaped) noexcept;
std::size_t skip_ws(const char* p, const char* end) noexcept;
std::size_t scan_string(const char* p, const char* end, bool& has_escape) noexcept;
engine::result<std::size_t> validate_utf8(const char* p, std::size_t n) noexcept;
template <class Fn> decltype(auto) with_best_isa(Fn&& fn); // fn(std::integral_constant<isa, I>{})
}
```

The proposal had `reflect.engine.ondemand` own cursor state, scratch, sticky
errors, and typed reader hooks while formats supply a policy. In the
implemented branch, JSON owns its scanner/on-demand modules and typed reader
directly, and `reflect.simd` provides runtime ISA dispatch without a separate
engine scan module.

## 7. Migration

Historical migration plan; where this table and the status section differ, the
status section and `docs/api-reference.md` describe the implemented branch.

| Existing API | Status | Notes |
| --- | --- | --- |
| `engine::error{offset, message}` | Kept | Appended `code`, `line`, `column`, `path` defaults |
| DOM `json::parse(string_view)` | Kept | Returns `result<document>`; owning DOM strings are arena-copied; borrowed zero-copy parsing is `reflect.json.dom::parser::parse_borrowed`; lazy mode is `ondemand::parse` |
| `doc->root()`, `root["key"]`, `as_string()` | Kept | Views stay valid while the document lives (DOM arena; on-demand input) |
| `operator[]` missing key, `as_*` | Kept | Null view / unchecked values; `find`, DOM `reflect::json::get<T>`, and pointer helpers return errors |
| `builder::make_*`, `finish(index)` | Kept | Engine builder unchanged; fluent construction is `reflect::json::builder` with `build()`/`str()` |
| `stringify(doc/value)`, `json::stringify<T>(v)` | Kept | Added `write_options` and `stringify_to` |
| ADL `reflect_fields` | Kept | Optional third policy argument was proposed, not implemented; `reflect_enum`/`enum_entry` added |
| `json::parse<T>(text)` | Kept | Direct typed reader with DOM/on-demand fallback; adds `path`/`code`; optional `parse_options` |
| `parse<T>` with `string_view` field | Compile-time error | Lifetime bug removed; use `std::string` or `value.get<U>()` |
| `reflect.json` umbrella | Extended | Also exports scanner, clean, on-demand, lazy_scan, stream, validate, parser, float_format, serializer, reflect, builder, io, patch, pointer, dom, and format adapter modules |
| `engine::document`, `engine::value` | Kept | Same names; added parity methods, DOM iteration views (`elements()`/`members()`/`items()`), and JSON-layer checked/parity helpers (no `value::get<T>`) |

## 8. Usage gallery

All snippets assume `import reflect;`.

1. Literal lookup, zero-copy string, checked int:
```cpp
auto doc = reflect::json::ondemand::parse(text);
if (!doc) return report(doc.error());
auto name = (*doc)["name"].get<std::string_view>();
auto age  = (*doc)["age"].get<int>();
if (!name || !age) return report(name ? age.error() : name.error());
std::println("{} is {}", *name, *age);
```

2. Runtime key, chained lookup, optional field:
```cpp
auto user = (*doc)["users"][0];
auto email = user.get<std::optional<std::string_view>>("email");
// JSON null gives nullopt; a missing key is missing_key (not nullopt); type errors stay errors
```

3. JSON Pointer with full diagnostic:
```cpp
auto id = doc->get_path<std::int64_t>("/users/2/id");
if (!id) std::println(stderr, "{}:{} byte {} path {}: {}", id.error().line,
    id.error().column, id.error().offset, id.error().path, id.error().message);
```

4. Streaming a large array without materializing it:
```cpp
if (auto events = (*doc)["events"].get_array()) {
  for (auto e : *events) {
    auto ts = e["ts"].get<std::int64_t>();
    auto msg = e["msg"].get<std::string_view>(); // decoded cache only if escaped
    if (!ts || !msg) return report(ts ? msg.error() : ts.error());
    consume(*ts, *msg);
  }
}
```

5. Object iteration with structured bindings:
```cpp
if (auto flags = (*doc)["flags"].get_object())
  for (auto [key, val] : *flags)
    if (auto on = val.get<bool>()) std::println("{} = {}", key, *on);
```

6. Struct mapping directly from on-demand (no DOM):
```cpp
struct user { std::string name; int age; std::vector<std::string> tags; };
auto reflect_fields(const user&) {
  return std::tuple{reflect::engine::field{"name", &user::name},
    reflect::engine::field{"age", &user::age}, reflect::engine::field{"tags", &user::tags}};
}
auto u = (*doc)["user"].get<user>();
if (!u) return report(u.error());
std::println("{} ({}), {} tags", u->name, u->age, u->tags.size());
```

7. Strict typed parse, path-aware errors, structured binding on aggregate:
```cpp
auto cfg = reflect::json::parse<config>(text,
    {.duplicates = reflect::engine::format::duplicate_keys::reject});
if (!cfg) return report(cfg.error(), cfg.error().path);
auto p = reflect::json::parse<person>(text);
if (!p) return report(p.error());
auto& [name, age, scores] = *p;
// Unknown object keys are ignored by the implemented reflection layer.
```

8. Stringify with options and output buffer reuse:
```cpp
std::string out; out.reserve(4096);
reflect::json::stringify_to(out, user{"Alice", 30, {"c++", "json"}},
                            {.pretty = true, .sort_keys = true});
```

9. DOM parse with arena-backed strings and checked access:
```cpp
auto doc = reflect::json::parse(raw);
if (!doc) return report(doc.error());
auto name = doc->root()["name"].as_string(); // arena view, valid while doc lives
auto age  = reflect::json::get<int>(doc->root(), "age"); // checked result<int>
if (!age) return report(age.error());
```

10. Streaming DOM builder (`reflect::json::builder`):
```cpp
reflect::json::builder b;
b.begin_object().key("name").string("Alice").key("age").integer(30)
 .key("tags").begin_array().string("c++").string("json").end_array()
 .end_object();
auto doc = b.build(); // result<document>
```

## 9. Why this beats the alternatives

Historical design rationale, not a measured performance claim; see
`docs/results.md` and `benchmarks/COMPARISON.md` for current measurements,
including where Reflect leads or trails each library by operation and payload.

- vs simdjson: on-demand `parse(string_view)` validates without requiring
  padding, while padded input is opt-in through `reflect.json.dom`'s
  `padded_string` (`copy`/`take`) and `padded_string_view` (`borrow`) for
  borrowed DOM parses; no `simdjson_result` wrapper at every call: chains yield
  one error-aware `value` and `get<T>()` produces `std::expected<T, error>`;
  `get<string_view>` always works (zero-copy or stable decoded cache);
  restartable lookups avoid single-pass traps; errors carry byte offset,
  line/column, code, JSON Pointer path; reflection is built in.
- vs glaze: lazy schema-less inspection and typed mapping share one API/diagnostic
  model; on-demand skips unread subtrees; typed parse avoids DOM materialization
  on the direct path (with DOM fallback); module-only, shallow templates keep
  compile times low; formats reuse the engine.
- vs nlohmann: no node-per-value heap tree, variant boxing, or per-string allocation
  for unescaped data; no exceptions/error-code fallbacks; `std::expected` with precise
  offsets/paths; eager input validation with lazy value decoding; macro-free
  reflection; streaming iteration with bounded memory; flat arena storage for DOM
  values.

## 10. Implementation priorities (historical)
1. P0: error model, `padded_input`, on-demand core (`document`, `value`, chaining, `get<T>`, views,
   zero-copy + scratch strings, JSON Pointer, sticky errors), `scan` portable/SSE2 path.
2. P1: reflection on-demand reader (`doc.get<T>`, single-pass `parse<T>`), field policies/options,
   maps/arrays/tuples/enums, structured diagnostics; zero-copy DOM parser with object index.
3. P2: DOM streaming builder, checked DOM views/iteration, `stringify` options/`stringify_to`,
   compile-time `string_view` member rejection.
4. P3: AVX2/AVX-512BW/NEON targets behind `with_best_isa` with benchmark gates, `verify()`,
   policy extraction and a second format module to prove extensibility.
5. P4: optional P2996 automatic reflection (GCC), allocator customization
   (deferred; fixed pooled allocator contract documented in
   [allocator-contract.md](allocator-contract.md)), fuzzing, canonical output,
   large-document benchmarks.
