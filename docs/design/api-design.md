# Reflect public API design

Proposed. Scope: on-demand JSON, DOM, reflection, modules, migration. All exports are
C++26 named modules; no project headers, standard library only, errors as values.

## Implementation status (2026-12-23)

This document remains the original design proposal and is kept for history.
The current branch implements a broad slice of it, including waves 3-5 and the
merged remote commits; where this proposal and `docs/api-reference.md` differ,
the API reference and source are authoritative.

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
- Builder: `reflect.json.builder` provides the fluent, exception-free
  `json::builder` (`begin_object`/`begin_array`/`key`/scalar builders/
  `value<T>`/`value(engine::value|document)`/`build`/`str`/`clear` and state
  inspection), plus engine `builder` bottom-up construction and
  `engine::to_document`/`from_document`/`from_value`.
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
- `reflect.json.clean` (not in the original proposal): deterministic
  `minify`, `pretty`, `canonical`, `prune`, `merge`, `fingerprint`, and
  `shape` over validated strict JSON, exported by `reflect.json`; top-level
  convenience wrappers are also exported by `reflect.json.validate`.
- Tests: `api.*`, `clean.*`, `patch.*`, `dom_api.*`, `stability.*`, `final.*`,
  `stream.*`, `validate.*`, `builder.*`, and `io.*` suites exercise the above.

Not implemented in this slice, or intentionally different from the proposal:

- `padded_input`, `borrow`, `verify()`, `at_path` naming (`at`/`at_pointer`
  exist for unchecked lookup), DOM `as_object`/`as_array` result views
  (on-demand exposes `get_array`/`get_object` and `as_array`/`as_object`;
  DOM uses parity helpers and `value` indexing), and a streaming
  `engine::builder::finish()` overload remain proposals. The fluent
  streaming-style builder exists as `reflect::json::builder` with `build()`,
  not as an engine method. `document::source()` and DOM `value::source()` are
  not exposed; on-demand `value::source()` exists. DOM conversion errors
  retain only code/path, not source offsets.
- On-demand validation is eager over the complete input, not root-only/lazy;
  `parse<T>` uses the direct typed reader with fallback to on-demand/DOM paths
  rather than a single schema-only pass. DOM strings remain arena-copied rather
  than zero-copy views into input (on-demand unescaped strings are zero-copy).
  DOM lookup is linear, not an O(1) object index.
- Reflection field policies (`field_policy`, `type_options`, `reflect_options`),
  unknown-field rejection, missing-key defaults, automatic P2996 reflection,
  integral/enum map keys, and reflection inheritance/diamond support remain
  unimplemented. `unknown_field` is reserved but currently unemitted.
  Inheritance/diamond support is tracked as experimental PR #19, unmerged and
  not part of the main API. `std::array`/`pair`/`tuple`/string-keyed
  `map`/`unordered_map` and numeric/named enum conversions are implemented as
  described above.
- `get<std::optional<T>>` treats explicit JSON `null` as `nullopt`, but a
  missing key is still `missing_key` (not `nullopt`) in DOM and on-demand
  checked access.
- `write_options` uses `std::size_t indent` and has no `indent_char`.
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
  `json::builder::value` catches conversion exceptions and latches an error.

## 1. Design rules

- C++26 named modules, no headers, standard library only. One error type
  `reflect::engine::error`; fallible calls return
  `reflect::engine::result<T>` (`std::expected<T, error>`).
- Two first-class JSON doors: `reflect::json::ondemand` (lazy, no materialization)
  and `reflect::json` DOM (`parse`, `document`, `stringify`). `parse<T>` builds on
  the on-demand reader, never on a DOM round trip.
- Format owns syntax/path syntax; engine owns storage, input ownership, errors, ISA
  scanning, reflection, generic traversal. Views stay valid while document (and
  borrowed input) lives; strings are zero-copy when unescaped, scratch-backed when escaped.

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

`padded_input` guarantees 64 readable bytes past `size()` so block scanners load a
full SIMD block without tail masking; for mmap/unpadded memory use `borrow`.

### 3.2 Documents and cursors

```cpp
export namespace reflect::json::ondemand {
using input = reflect::engine::padded_input;

class document {
 public:
  static reflect::engine::result<document> parse(std::string_view bytes);
  static reflect::engine::result<document> parse(input bytes);
  static document borrow(std::span<const char> bytes) noexcept; // bounds-checked path
  value root() const noexcept;
  value operator[](std::string_view key) const noexcept; // root object lookup
  template <std::size_t N> value operator[](const char (&key)[N]) const noexcept;
  value at_path(std::string_view pointer) const noexcept;
  template <class T> reflect::engine::result<T> get() const;
  template <class T> reflect::engine::result<T> get_path(std::string_view pointer) const;
  reflect::engine::result<void> verify() const; // validates all input
  document(document&&) noexcept;                // move-only; owns input + scratch
};

class value {
 public:
  bool failed() const noexcept;                // sticky traversal failure
  reflect::engine::error error() const;        // materializes failure lazily
  reflect::engine::kind type() const noexcept; // peeks first byte
  bool is_null() const noexcept; bool is_bool() const noexcept;
  bool is_number() const noexcept; bool is_string() const noexcept;
  bool is_array() const noexcept; bool is_object() const noexcept;
  value operator[](std::string_view key) const noexcept;             // runtime key
  template <std::size_t N> value operator[](const char (&key)[N]) const noexcept;
  value operator[](std::size_t index) const noexcept;                // array only
  bool contains(std::string_view key) const noexcept;
  reflect::engine::result<object_view> as_object() const;
  reflect::engine::result<array_view> as_array() const;
  template <class T> reflect::engine::result<T> get() const;
  reflect::engine::result<std::string_view> get_string() const; // zero-copy or scratch
  reflect::engine::result<std::string_view> raw_string() const; // escapes intact
  value at_path(std::string_view pointer) const noexcept;
  template <class T> reflect::engine::result<T> get_path(std::string_view pointer) const;
};

struct field { std::string_view key; value val; }; // tuple protocol get<0>/get<1>
// Both views are forward-only; iterator++ skips an unconsumed member/element.
class object_view {
 public:
  class iterator {
   public: field operator*() const; iterator& operator++();
           bool operator==(const iterator&) const = default;
  };
  iterator begin() const; iterator end() const;
  std::size_t count() const; // consumes the view
};
class array_view {
 public:
  class iterator {
   public: value operator*() const; iterator& operator++();
           bool operator==(const iterator&) const = default;
  };
  iterator begin() const; iterator end() const;
  std::size_t count() const; // consumes the view
};

reflect::engine::result<document> parse(std::string_view bytes);
reflect::engine::result<document> parse(input bytes);
}
```

Semantics:

- `value` is an error-aware lazy cursor: a failed step returns a failed `value`,
  later steps propagate the first error, and `get<T>()` materializes `result<T>`.
  Thus `(*doc)["a"]["b"].get<int>()` chains without result wrappers.
- A `value` is restartable: lookups scan from its start and need not invalidate other
  views. Array iteration is forward-only; `operator[](index)`/`at_path` restart, O(n).
- `parse` checks only the root opening token; untouched subtrees are never scanned.
  `verify()` validates everything; `get<T>()` validates the read value plus trailing
  whitespace; `parse<T>` always validates the whole input.
- Missing key -> `missing_key`; wrong kind -> `type_mismatch` at the value offset.
  `get<std::optional<T>>()` maps JSON `null` and `missing_key` to `nullopt`.
- JSON Pointer (RFC 6901): `""` is root, `~0` is `~`, `~1` is `/`, array tokens are
  decimal without leading zeros. Path failures yield `invalid_pointer`/`missing_key`
  and `get_path<T>` sets `error.path`. `borrow` copies nothing, needs no padding, and
  requires `bytes` to outlive the document.

### 3.3 Strings and keys

- Unescaped strings: `get_string()` / `get<std::string_view>()` is an input view,
  O(length), no allocation. Escaped strings decode on demand into a chunked
  per-document scratch arena stable for document lifetime. Views may contain embedded
  NULs from `\u0000`; length is explicit.
- `raw_string()` returns raw bytes between quotes (O(n) quote scan); `get<std::string>()`
  copies. Object keys use the same rules; `operator[](string_view)` compares decoded
  keys with a fast path for unescaped stored keys; reflection matches keys once.

### 3.4 Typed extraction

`get<T>()` (on-demand and DOM) supports bool, range-checked integrals, floats,
`std::string`, `std::string_view`, `std::optional<T>`, `std::vector<T>`,
`std::array<T, N>`, `std::map`/`std::unordered_map` with string/integral/enum keys,
tuple-like types as arrays, enums, and reflectable structs. `string_view` members are
allowed here because the document outlives the view.

## 4. DOM API

Existing signatures remain; implementation becomes zero-copy and gains checked
helpers, views, and a streaming builder.

```cpp
export namespace reflect::engine {
class value {
 public:
  // Existing unchanged: type, is_*, as_bool/as_int64/as_double/as_string, size,
  // empty, contains, operator[](string_view), operator[](size_t), key_at.
  template <class T> result<T> get() const; // checked, reflection-aware
  result<object_view> as_object() const noexcept;
  result<array_view> as_array() const noexcept;
  result<value> find(std::string_view key) const noexcept; // missing_key vs wrong kind
  result<value> find(std::size_t index) const noexcept;
};
struct field_ref { std::string_view key; value val; }; // tuple protocol
class document {
 public: // existing root() and node_count() unchanged; move-only ownership
  std::string_view source() const noexcept; // owned input; empty for built docs
};
class builder {
 public: // existing make_* and finish(std::uint32_t root_index) unchanged
  builder& begin_object(); builder& end_object();
  builder& begin_array();  builder& end_array();
  builder& key(std::string_view key);
  builder& value(std::nullptr_t); builder& value(bool);
  template <std::integral T> builder& value(T);
  template <std::floating_point T> builder& value(T);
  builder& value(std::string_view);
  template <class T> builder& value(const T&); // reflection-backed subtree
  result<document> finish(); // streaming overload; checks balanced nesting
};
}
```

- Parsed DOM owns a `padded_input`: unescaped strings/keys view into it, escaped
  strings use a flat arena; builder docs keep the copying text arena; stable on move.
- The parser reserves vectors from a quick scan and builds a compact open-addressing
  object index for objects with at least 8 members: O(1) `operator[]`/`contains`,
  insertion order preserved; `find`/`get<T>` report typed errors as in on-demand.
- DOM views support `for (auto [key, val] : *v.as_object())` and
  `for (auto& e : *v.as_array())`.

```cpp
export namespace reflect::json {
struct write_options {
  bool pretty = false; unsigned indent = 2; char indent_char = ' ';
  bool sort_keys = false;        // canonical key order on output
  bool escape_non_ascii = false; // \uXXXX output
};
std::string stringify(const engine::document&, const write_options& = {});
std::string stringify(const engine::value&, const write_options& = {});
void stringify_to(std::string& out, const engine::document&, const write_options& = {});
void stringify_to(std::string& out, const engine::value&, const write_options& = {});
}
```

## 5. Reflection and typed API

ADL `reflect_fields(const T&)` stays and works across module boundaries on GCC 16
and Clang 23. Where P2996 `std::meta` is available (GCC with `-freflection`),
aggregates without a descriptor reflect automatically; an explicit descriptor always
wins and is the naming customization mechanism on every compiler.

```cpp
export namespace reflect::engine {
enum class field_policy : std::uint8_t { automatic, required, optional, defaulted, skip };
enum class unknown_keys : std::uint8_t { ignore, reject };
enum class missing_keys : std::uint8_t { error, default_value };
template <class M> struct field {
  std::string_view name; M member;
  field_policy policy = field_policy::automatic; // optional if M is optional, else required
};
template <class E> struct enum_entry { E value; std::string_view name; };
struct type_options {
  unknown_keys unknown = unknown_keys::ignore;
  missing_keys missing = missing_keys::error;
  bool reject_duplicate_keys = false;
};
}
// Optional ADL hooks, discovered like reflect_fields:
// auto reflect_options(const T&) -> reflect::engine::type_options;
// auto reflect_enum(E) -> std::array<reflect::engine::enum_entry<E>, N>;
```

Field rules: required missing -> `missing_field`; optional missing/null -> `nullopt`;
defaulted missing -> default member initializer or value-init; skip is ignored both
ways. Without `reflect_enum`, enums use underlying integers and accept integer/name;
with it, names are emitted/parsed with range checks.

```cpp
export namespace reflect::json {
struct parse_options {
  engine::unknown_keys unknown = engine::unknown_keys::ignore;
  engine::missing_keys missing = engine::missing_keys::error;
  bool reject_duplicate_keys = false; // default: first occurrence wins
  std::size_t max_depth = 512; bool validate_utf8 = true;
};
template <class T> engine::result<T> parse(std::string_view input, const parse_options& = {});
template <class T> engine::result<T> parse(ondemand::input input, const parse_options& = {});
template <class T> std::string stringify(const T& value, const write_options& = {});
template <class T> void stringify_to(std::string& out, const T& value, const write_options& = {});
}
```

- `parse<T>` is one pass over the on-demand reader, no DOM; `doc.get<T>()` and
  `value.get<T>()` share the machinery. Diagnostics carry byte offsets and JSON
  Pointer field paths (`/users/2/age`).
- Containers: vector, array, map/unordered_map (string-like/integral/enum keys),
  tuple, pair, optional; tuple-like -> array, reflectable struct -> object.
- `parse<T>` rejects `std::string_view` members at compile time (returned `T` cannot
  own input); use `std::string` or `value.get<U>()` with a live on-demand document.
- Templates stay shallow: one constrained `read_value<T>`/`write_value<T>`, tag-based
  container branches, concepts `is_reflectable_v<T>`/`is_serializable_v<T>` for clear
  `static_assert` diagnostics.

## 6. Module layout and extensibility

| Module | Exports |
| --- | --- |
| `reflect.engine` | kind, error code/error/result, padded_input, DOM document/value/builder, DOM views |
| `reflect.engine.scan` (new) | ISA-dispatched structural/whitespace/string/UTF-8 scanning |
| `reflect.engine.ondemand` (new) | generic policy concept, `basic_document<P>`, `basic_value<P>`, views |
| `reflect.engine.reflection` | field, field_policy, type_options, enum_entry, to/from_document, reader/writer adapters |
| `reflect.json.lexer`/`.parser`/`.serializer`, `.ondemand` (new) | existing JSON modules plus JSON policy, aliases, parse, JSON Pointer, typed get |
| `reflect.json.reflect`, `reflect.json`, `reflect` | parse<T>, stringify<T>, parse_options, path helpers; JSON and project umbrellas |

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

`reflect.engine.ondemand` owns cursor state, scratch, sticky errors, and typed reader
hooks. A format supplies a policy (first-byte kind, structural stepping, decode,
number lexing, path steps, writer primitives) and exports non-template aliases over
`basic_value<policy>`. Formats call `scan::with_best_isa` to instantiate one generic
algorithm per ISA with no virtual dispatch, so new formats reuse the engine and still
get full ISA coverage without touching engine or JSON modules.

## 7. Migration

| Existing API | Status | Notes |
| --- | --- | --- |
| `engine::error{offset, message}` | Kept | Appended `code`, `line`, `column`, `path` defaults |
| DOM `json::parse(string_view)` | Kept | Zero-copy now; same `result<document>`; lazy mode is `ondemand::parse` |
| `doc->root()`, `root["key"]`, `as_string()` | Kept | Unescaped strings point into owned input; valid while document lives |
| `operator[]` missing key, `as_*` | Kept | Null view / unchecked values; new `find` and `get<T>` return errors |
| `builder::make_*`, `finish(index)` | Kept | Added streaming methods and `result<document> finish()` |
| `stringify(doc/value)`, `json::stringify<T>(v)` | Kept | Added `write_options` and `stringify_to` |
| ADL `reflect_fields` | Kept | `field` gained optional third policy argument |
| `json::parse<T>(text)` | Kept, reimplemented | Single-pass on-demand; adds `path`/`code`; optional `parse_options` |
| `parse<T>` with `string_view` field | Compile-time error | Lifetime bug removed; use `std::string` or `value.get<U>()` |
| `reflect.json` umbrella | Extended | Also exports `reflect.json.ondemand` |
| `engine::document`, `engine::value` | Kept | Same names; added views and `get<T>` |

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
std::string field = "email";
auto email = (*doc)["users"][0][field].get<std::optional<std::string_view>>();
// missing_key and JSON null both give nullopt; type errors stay errors
```

3. JSON Pointer with full diagnostic:
```cpp
auto id = doc->get_path<std::int64_t>("/users/2/id");
if (!id) std::println(stderr, "{}:{} byte {} path {}: {}", id.error().line,
    id.error().column, id.error().offset, id.error().path, id.error().message);
```

4. Streaming a large array without materializing it:
```cpp
if (auto events = (*doc)["events"].as_array()) {
  for (auto e : *events) {
    auto ts = e["ts"].get<std::int64_t>();
    auto msg = e["msg"].get<std::string_view>(); // scratch only if escaped
    if (!ts || !msg) return report(ts ? msg.error() : ts.error());
    consume(*ts, *msg);
  }
}
```

5. Object iteration with structured bindings:
```cpp
if (auto flags = (*doc)["flags"].as_object())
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
    {.unknown = reflect::engine::unknown_keys::reject});
if (!cfg) return report(cfg.error(), cfg.error().path);
auto p = reflect::json::parse<person>(text);
if (!p) return report(p.error());
auto& [name, age, scores] = *p;
```

8. Stringify with options and output buffer reuse:
```cpp
std::string out; out.reserve(4096);
reflect::json::stringify_to(out, user{"Alice", 30, {"c++", "json"}},
                            {.pretty = true, .sort_keys = true});
```

9. DOM parse with zero-copy strings and checked access:
```cpp
auto doc = reflect::json::parse(raw);
if (!doc) return report(doc.error());
auto name = doc->root()["name"].as_string(); // unchanged, zero-copy view
auto age  = doc->root()["age"].get<int>();   // checked result<int>
if (!age) return report(age.error());
```

10. Streaming DOM builder:
```cpp
reflect::engine::builder b;
b.begin_object().key("name").value("Alice").key("age").value(30)
 .key("tags").begin_array().value("c++").value("json").end_array()
 .end_object();
auto doc = b.finish(); // result<document>
```

## 9. Why this beats the alternatives

- vs simdjson: no `padded_string` ceremony (`ondemand::parse(string_view)` pads inside,
  `take` reuses buffers, `borrow` handles mmap); no `simdjson_result` wrapper at every
  call: chains yield one error-aware `value` and `get<T>()` produces
  `std::expected<T, error>`; `get<string_view>` always works (zero-copy or stable
  scratch); restartable lookups avoid single-pass traps; errors carry byte offset,
  line/column, code, JSON Pointer path; reflection is built in.
- vs glaze: lazy schema-less inspection and typed mapping share one API/diagnostic
  model; on-demand skips unread subtrees; typed parse never materializes a DOM;
  module-only, shallow templates keep compile times low; formats reuse the engine.
- vs nlohmann: no node-per-value heap tree, variant boxing, or per-string allocation
  for unescaped data; no exceptions/error-code fallbacks; `std::expected` with precise
  offsets/paths; lazy validation; macro-free reflection; streaming iteration with
  bounded memory; flat object index gives O(1) DOM lookup.

## 10. Implementation priorities
1. P0: error model, `padded_input`, on-demand core (`document`, `value`, chaining, `get<T>`, views,
   zero-copy + scratch strings, JSON Pointer, sticky errors), `scan` portable/SSE2 path.
2. P1: reflection on-demand reader (`doc.get<T>`, single-pass `parse<T>`), field policies/options,
   maps/arrays/tuples/enums, structured diagnostics; zero-copy DOM parser with object index.
3. P2: DOM streaming builder, checked DOM views/iteration, `stringify` options/`stringify_to`,
   compile-time `string_view` member rejection.
4. P3: AVX2/AVX-512BW/NEON targets behind `with_best_isa` with benchmark gates, `verify()`,
   policy extraction and a second format module to prove extensibility.
5. P4: optional P2996 automatic reflection (GCC), allocator customization, fuzzing,
   canonical output, large-document benchmarks.
